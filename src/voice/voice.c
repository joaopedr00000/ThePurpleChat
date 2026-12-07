#include "api/discord.h"
#include "voice/voice.h"
#include "bg_lab4/native_memory.h"
#include "voice/voice_audio.h"
#include "media/sounds.h"
#include "model/store.h"
#include "model/settings.h"
#include "voice/dave.h"
#include "gateway/gateway.h"
#include "tls/ws_client.h"
#include "net_common.h"
#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/time.h>

#include <jansson.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>

// DAVE E2EE is gated by VOICE_DAVE_ENABLE (defined in voice_audio.h). With the
// gate off the client advertises max_dave_protocol_version 0 and creates no MLS session.

enum {
    DAVE_OP_PREPARE_TRANSITION     = 21,  // GW->C JSON  {protocol_version,transition_id}
    DAVE_OP_EXECUTE_TRANSITION     = 22,  // GW->C JSON  {transition_id}
    DAVE_OP_READY_FOR_TRANSITION   = 23,  // C->GW JSON  {transition_id}
    DAVE_OP_PREPARE_EPOCH          = 24,  // GW->C JSON  {protocol_version,epoch}
    DAVE_OP_EXTERNAL_SENDER        = 25,  // GW->C BIN   TLS ExternalSender
    DAVE_OP_KEY_PACKAGE            = 26,  // C->GW BIN   TLS KeyPackage
    DAVE_OP_PROPOSALS              = 27,  // GW->C BIN   TLS proposals -> we commit
    DAVE_OP_COMMIT_WELCOME         = 28,  // C->GW BIN   MLS Commit(+Welcome)
    DAVE_OP_ANNOUNCE_COMMIT        = 29,  // GW->C BIN   winning MLS Commit
    DAVE_OP_WELCOME                = 30,  // GW->C BIN   targeted MLS Welcome
    DAVE_OP_INVALID_COMMIT_WELCOME = 31,  // C->GW JSON  {transition_id}
};

static volatile int s_active;  // join requested, not yet left
static volatile int s_connected;  // session description received
static volatile int s_run;
static const char  *s_status = "Idle";

static char s_guild[24], s_chan[24], s_token[128], s_cacert[256];

// Server assignment from the main gateway (VOICE_SERVER_UPDATE + STATE_UPDATE).
static volatile int s_have_server,s_have_state,s_media_ready;
static unsigned s_key_revision=1;
static unsigned s_call_started_ms;
static unsigned s_call_clock_set;
static int s_ring_private;
static int s_mute_before_deaf=1;
static char s_vtoken[256], s_endpoint[128], s_session[64], s_user[24];

static unsigned      s_ssrc;
static unsigned char s_secret[32];
static int           s_have_secret;
static char          s_mode[48];
static int           s_udp = -1;
static char          s_local_ip[64];
static int           s_local_port;

static SceUID s_thread = -1;
static int s_ping_ms=-1;
static voice_peer_audio s_peer_gain[VOICE_PEER_AUDIO_MAX];
int voice_ping_ms(void){return __atomic_load_n(&s_ping_ms,__ATOMIC_RELAXED);}
int voice_peer_volume(const char *id){store_lock();int g=peer_audio_volume(s_peer_gain,id);store_unlock();return g;}
int voice_peer_is_muted(const char *id){store_lock();int r=peer_audio_muted(s_peer_gain,id);store_unlock();return r;}
void voice_peer_set_volume(const char *id,int gain){store_lock();peer_audio_set_volume(s_peer_gain,id,gain);store_unlock();}
int voice_peer_toggle_mute(const char *id){store_lock();int r=peer_audio_toggle(s_peer_gain,id);store_unlock();return r;}
unsigned voice_peer_audio_snapshot(voice_peer_audio *out,unsigned cap){store_lock();unsigned n=peer_audio_snapshot(s_peer_gain,out,cap);store_unlock();return n;}
int voice_peer_audio_restore(const voice_peer_audio *in,unsigned count){store_lock();int r=peer_audio_restore(s_peer_gain,in,count);store_unlock();return r;}
static voice_peer s_peers[128];
static struct {char channel[24],message[24];uint64_t tick;} s_call_origins[32];
static unsigned s_origin_next;
static void voice_transport_peer(const char *id,int present){
 if(!id||!id[0])return;
 store_lock();int slot=-1,empty=-1;for(int k=0;k<128;k++){if(!strcmp(s_peers[k].id,id)){slot=k;break;}if(empty<0&&!s_peers[k].id[0])empty=k;}
 if(present){if(slot<0)slot=empty;if(slot>=0){voice_peer *p=&s_peers[slot];if(strcmp(p->channel,s_chan)){memset(p,0,sizeof *p);snprintf(p->id,sizeof p->id,"%s",id);snprintf(p->channel,sizeof p->channel,"%s",s_chan);}}}
 else if(slot>=0&&!strcmp(s_peers[slot].channel,s_chan))memset(&s_peers[slot],0,sizeof s_peers[slot]);
 store_unlock();
}
void voice_call_origin(const char *cid,const char *mid,int ended){
 if(!cid||!cid[0])return;uint64_t tick=0;
 if(!ended){if(!mid||strlen(mid)<15||strlen(mid)>22)return;char *end;unsigned long long id=strtoull(mid,&end,10);if(*end||!id)return;SceRtcTick epoch={0},now={0};if(!settings_utc_tick("2015-01-01T00:00:00.000Z",&epoch)||sceRtcGetCurrentTick(&now)<0)return;tick=epoch.tick+(id>>22)*1000ULL;if(tick>now.tick||now.tick-tick>30ULL*86400*1000000)return;}
 store_lock();int slot=-1;for(int k=0;k<32;k++)if(!strcmp(s_call_origins[k].channel,cid)){slot=k;break;}
 if(ended){if(slot>=0&&(!mid||!strcmp(mid,s_call_origins[slot].message)))memset(&s_call_origins[slot],0,sizeof s_call_origins[slot]);}
 else{if(slot<0)slot=s_origin_next++%32;snprintf(s_call_origins[slot].channel,24,"%s",cid);snprintf(s_call_origins[slot].message,24,"%s",mid);s_call_origins[slot].tick=tick;}
 store_unlock();
}
static uint64_t call_origin_tick(void){uint64_t t=0;store_lock();for(int k=0;k<32;k++)if(!strcmp(s_call_origins[k].channel,s_chan)){t=s_call_origins[k].tick;break;}store_unlock();return t;}
int voice_clock_global(void){return voice_active()&&call_origin_tick()!=0;}
static char s_incoming[24];
static int s_outgoing_wait,s_outgoing_ringing_seen;
int voice_outgoing_waiting(void){store_lock();int waiting=s_outgoing_wait;store_unlock();return waiting&&voice_active();}
// Caller holds store_lock.
static void ringback_stop_locked(void){s_outgoing_wait=0;s_outgoing_ringing_seen=0;sounds_ringback(0);}
void voice_call_ring_update(const char *channel,int ringing,int ended){if(!channel)return;store_lock();if(s_outgoing_wait&&!strcmp(channel,s_chan)){if(ended||(!ringing&&s_outgoing_ringing_seen))ringback_stop_locked();else if(ringing)s_outgoing_ringing_seen=1;}store_unlock();}
void voice_incoming_update(const char *channel,int ringing){
    if(!channel)return;
    store_lock();
    if(ringing)snprintf(s_incoming,sizeof s_incoming,"%s",channel);
    else if(!strcmp(s_incoming,channel))s_incoming[0]=0;
    sounds_ring(s_incoming[0]&&!(s_active&&s_run));
    store_unlock();
}
int voice_incoming(char *channel){store_lock();snprintf(channel,24,"%s",s_incoming);store_unlock();return channel[0]!=0;}
void voice_peer_update(const char *id,const char *channel,int streaming,int video,int muted,int deafened){
    if(!id||!id[0])return;store_lock();int slot=-1;
    if(s_outgoing_wait&&channel&&!strcmp(channel,s_chan)&&strcmp(id,store_me_id()))ringback_stop_locked();
    for(int i=0;i<128;i++){if(!strcmp(s_peers[i].id,id)){slot=i;break;}if(slot<0&&!s_peers[i].id[0])slot=i;}
    if(slot>=0){voice_peer *p=&s_peers[slot];if(!channel||!channel[0])memset(p,0,sizeof *p);else{snprintf(p->id,sizeof p->id,"%s",id);snprintf(p->channel,sizeof p->channel,"%s",channel);p->streaming=streaming;p->video=video;p->muted=!!muted||!!deafened;p->deafened=!!deafened;}}store_unlock();
}
int voice_peers(const char *channel,voice_peer *out,int max){int n=0;store_lock();for(int i=0;i<128&&n<max;i++)if(s_peers[i].id[0]&&!strcmp(s_peers[i].channel,channel))out[n++]=s_peers[i];store_unlock();return n;}
static ws_client *s_vws;  // voice-gateway ws (op5 Speaking from the TX thread)

#if VOICE_DAVE_ENABLE
static dave_session *s_dave;
static int           s_dave_ver;  // negotiated DAVE protocol version (0 = off)
static int           s_dave_pending_tid;  // transition id awaiting op22 execute (-1 = none)

// Serializes MLS state access between the worker and audio threads.
static SceUID s_dave_mtx = -1;
static void dave_lock(void)   { if (s_dave_mtx >= 0) sceKernelLockMutex(s_dave_mtx, 1, NULL); }
static void dave_unlock(void) { if (s_dave_mtx >= 0) sceKernelUnlockMutex(s_dave_mtx, 1); }

static uint64_t str_to_u64(const char *s)
{
    return s ? (uint64_t)strtoull(s, NULL, 10) : 0;
}

// ssrc <-> user_id map, learned from incoming op5 Speaking events.
#define VOICE_SSRC_MAP_N 16
static struct { unsigned ssrc; char uid[24]; } s_ssrc_map[VOICE_SSRC_MAP_N];
static unsigned dave_key_revision(void){return __atomic_load_n(&s_media_ready,__ATOMIC_ACQUIRE)?__atomic_load_n(&s_key_revision,__ATOMIC_ACQUIRE):0;}
static void dave_media_pause(void){__atomic_store_n(&s_media_ready,0,__ATOMIC_RELEASE);__atomic_add_fetch(&s_key_revision,1,__ATOMIC_ACQ_REL);}
static void dave_media_resume(void){if(s_dave&&dave_established(s_dave)&&s_dave_ver>=1&&s_dave_ver<=DAVE_PROTOCOL_VERSION){__atomic_store_n(&s_media_ready,1,__ATOMIC_RELEASE);console_logf("[dave] authenticated media keys established");}else dave_media_pause();}

static void dave_note_speaker(json_t *d)
{
    if (!d) return;
    unsigned ssrc = (unsigned)json_integer_value(json_object_get(d, "ssrc"));
    const char *uid = json_string_value(json_object_get(d, "user_id"));
    if (!ssrc || !uid) return;
    for (int i = 0; i < VOICE_SSRC_MAP_N; i++)
        if(s_ssrc_map[i].ssrc==ssrc){if(strcmp(s_ssrc_map[i].uid,uid)){snprintf(s_ssrc_map[i].uid,24,"%s",uid);__atomic_add_fetch(&s_key_revision,1,__ATOMIC_ACQ_REL);}return;}
    for (int i = 0; i < VOICE_SSRC_MAP_N; i++)
        if (!s_ssrc_map[i].ssrc) { s_ssrc_map[i].ssrc = ssrc; snprintf(s_ssrc_map[i].uid, 24, "%s", uid); return; }
}

static const char *dave_uid_for_ssrc(unsigned ssrc)
{
    for (int i = 0; i < VOICE_SSRC_MAP_N; i++)
        if (s_ssrc_map[i].ssrc == ssrc) return s_ssrc_map[i].uid;
    return NULL;
}
#endif  // VOICE_DAVE_ENABLE

int voice_ssrc_volume(unsigned ssrc){
#if VOICE_DAVE_ENABLE
    char uid[24]="";dave_lock();const char *p=dave_uid_for_ssrc(ssrc);if(p)snprintf(uid,sizeof uid,"%s",p);dave_unlock();store_lock();int gain=peer_audio_effective(s_peer_gain,uid);store_unlock();return gain;
#else
    (void)ssrc;return 100;
#endif
}

int voice_peer_speaking(const char *id){
    if(!id||!id[0]||!s_active||!s_connected)return 0;
    if(!strcmp(id,s_user))return voice_audio_local_speaking();
#if VOICE_DAVE_ENABLE
    unsigned ssrc=0;dave_lock();for(int i=0;i<VOICE_SSRC_MAP_N;i++)if(!strcmp(s_ssrc_map[i].uid,id)){ssrc=s_ssrc_map[i].ssrc;break;}dave_unlock();
    return voice_audio_remote_speaking(ssrc);
#else
    return 0;
#endif
}

static int64_t now_ms(void)
{
    SceRtcTick t; sceRtcGetCurrentTick(&t);
    return (int64_t)(t.tick / 1000);
}

int         voice_active(void)     { return s_active&&s_run; }
static unsigned voice_clock_ms(void){return (unsigned)(sceKernelGetSystemTimeWide()/1000ULL);}
int voice_clock_started(void){return voice_active()&&__atomic_load_n(&s_call_clock_set,__ATOMIC_ACQUIRE);}
unsigned voice_elapsed_seconds(void){if(!voice_clock_started())return 0;uint64_t t=call_origin_tick();SceRtcTick now={0};if(t&&sceRtcGetCurrentTick(&now)>=0&&now.tick>=t)return (unsigned)((now.tick-t)/1000000ULL);return (voice_clock_ms()-__atomic_load_n(&s_call_started_ms,__ATOMIC_RELAXED))/1000u;}
/* Only the first successful transport starts the clock and entry sound.
 * MLS rekeys, an empty roster and automatic reconnects do not reset it. */
static void voice_start_clock(void){
    if(__atomic_load_n(&s_call_clock_set,__ATOMIC_ACQUIRE))return;
    __atomic_store_n(&s_call_started_ms,voice_clock_ms(),__ATOMIC_RELAXED);
    __atomic_store_n(&s_call_clock_set,1,__ATOMIC_RELEASE);
    sounds_ring(0);sounds_play(SOUND_JOIN);
    console_logf("[voice] call clock started at transport ready");
}
int voice_session_running(void){return s_active&&s_run;}
int         voice_connected(void)  { return s_connected; }
int voice_media_ready(void){return __atomic_load_n(&s_media_ready,__ATOMIC_ACQUIRE)&&s_connected&&voice_active();}
int voice_e2ee_state(void){
    if(!voice_active())return 0;
#if VOICE_DAVE_ENABLE
    return voice_media_ready()?2:1;
#else
    return 3;
#endif
}
int voice_deafened(void){return voice_audio_deafened();}
void voice_set_muted(int muted){
    if(!muted&&(voice_deafened()||!voice_media_ready()))return;
    int changed=voice_audio_muted()!=!!muted;
    voice_audio_set_muted(muted);
    gateway_voice_set_flags(muted,voice_deafened());
    if(changed&&s_connected)sounds_play(muted?SOUND_MUTE:SOUND_UNMUTE);
    console_logf("[voice] mute=%d",muted);
}
void voice_set_deafened(int deafened){
    deafened=!!deafened;
    if(!s_active||voice_deafened()==deafened)return;
    if(deafened){
        s_mute_before_deaf=voice_audio_muted();
        voice_audio_set_muted(1);voice_audio_set_deafened(1);
    }else{
        voice_audio_set_deafened(0);
        voice_audio_set_muted(s_mute_before_deaf||!voice_media_ready()||!voice_audio_mic_available());
    }
    gateway_voice_set_flags(voice_audio_muted(),deafened);
    if(s_connected)sounds_play(deafened?SOUND_MUTE:SOUND_UNMUTE);
    console_logf("[voice] deaf=%d mute=%d",deafened,voice_audio_muted());
}
const char *voice_guild_id(void){return s_active?s_guild:"";}
const char *voice_channel_id(void) { return s_active ? s_chan : ""; }
const char *voice_status(void)     { return s_status; }

static int vws_send(ws_client *ws, json_t *obj)
{
    char *txt = json_dumps(obj, JSON_COMPACT);
    if (!txt) return -1;
    net_lock();
    int r = ws_send_text(ws, txt, -1);
    net_unlock();
    free(txt);
    return r;
}

static int vws_read(ws_client *ws, char **buf, size_t *cap, int timeout_ms, int *is_binary)
{
    int64_t start = now_ms();
    for (;;) {
        if (!s_run) return -1;
        net_lock();
        int r = ws_recv_ex(ws, buf, cap, is_binary);
        net_unlock();
        if (r > 0) return r;
        if (r < 0) return -1;
        if (now_ms() - start > timeout_ms) return 0;
        sceKernelDelayThread(15 * 1000);
    }
}

// Called from the audio TX thread.
static void voice_send_speaking(int on)
{
    if (!s_vws) return;
    json_t *d = json_pack("{s:i, s:i, s:I}", "speaking", on ? 1 : 0,
                          "delay", 0, "ssrc", (json_int_t)s_ssrc);
    json_t *p = json_pack("{s:i, s:o}", "op", 5, "d", d);
    vws_send(s_vws, p);
    json_decref(p);
}

// Binary framing: GW->C [seq:u16 BE][opcode:u8][payload]; C->GW [opcode:u8][payload].
#if VOICE_DAVE_ENABLE

static void dave_send_binary(ws_client *ws, int op, const uint8_t *payload, size_t len)
{
    uint8_t *frame = malloc(len + 1);
    if (!frame) return;
    frame[0] = (uint8_t)op;
    if (len) memcpy(frame + 1, payload, len);
    net_lock();
    int r = ws_send_binary(ws, frame, (int)(len + 1));
    net_unlock();
    free(frame);
    console_logf("[dave] -> op%d (%u bytes) result=%d",op,(unsigned)len,r);
}

// Returns 1 if consumed, 0 to pass the message to the normal handlers.
static int dave_handle_json(ws_client *ws, int op, json_t *d)
{
    switch (op) {
    case DAVE_OP_PREPARE_TRANSITION: {
        int pv  = (int)json_integer_value(json_object_get(d, "protocol_version"));
        int tid = (int)json_integer_value(json_object_get(d, "transition_id"));
        if (!json_is_integer(json_object_get(d, "protocol_version")) ||
            !json_is_integer(json_object_get(d, "transition_id")) ||
            pv < 1 || pv > DAVE_PROTOCOL_VERSION || tid < 0 || tid > 65535) {
            dave_media_pause(); s_status = "Invalid DAVE transition"; return -1;
        }
        dave_media_pause();
        console_logf("[dave] prepare_transition v=%d tid=%d", pv, tid);
        if (tid != 0) {
            // announce ready; the epoch/version switches on op22
            json_t *rd = json_pack("{s:i}", "transition_id", tid);
            json_t *p  = json_pack("{s:i, s:o}", "op", DAVE_OP_READY_FOR_TRANSITION, "d", rd);
            vws_send(ws, p); json_decref(p);
            s_dave_pending_tid = tid;
        } else {
            s_dave_ver = pv;  // tid 0: immediate reinit, no execute step
            /* Media remains paused until authenticated keys are ready. */
        }
        return 1;
    }
    case DAVE_OP_EXECUTE_TRANSITION: {
        int tid = (int)json_integer_value(json_object_get(d, "transition_id"));
        console_logf("[dave] execute_transition tid=%d", tid);
        if(s_dave_pending_tid==tid&&s_dave&&dave_established(s_dave)){s_dave_pending_tid=-1;dave_media_resume();console_logf("[dave] media ready");}
        return 1;
    }
    case DAVE_OP_PREPARE_EPOCH: {
        int       pv    = (int)json_integer_value(json_object_get(d, "protocol_version"));
        json_int_t epoch = json_integer_value(json_object_get(d, "epoch"));
        if (!json_is_integer(json_object_get(d, "protocol_version")) ||
            !json_is_integer(json_object_get(d, "epoch")) ||
            pv < 1 || pv > DAVE_PROTOCOL_VERSION || epoch < 1) {
            dave_media_pause(); s_status = "Invalid DAVE epoch"; return -1;
        }
        if(epoch==1)dave_media_pause();
        console_logf("[dave] prepare_epoch v=%d epoch=%lld", pv, (long long)epoch);
        s_dave_ver = pv;
        if (s_dave && pv >= 1 && epoch==1) {
            // epoch 1: we are the first member, create the group locally
            dave_prepare_epoch(s_dave, (uint64_t)epoch);
            uint8_t kp[8192]; size_t kl = 0;
            if (dave_make_key_package(s_dave, kp, &kl, sizeof(kp)) == 0)
                dave_send_binary(ws, DAVE_OP_KEY_PACKAGE, kp, kl);
            else
                console_logf("[dave] key_package build failed");
        }
        return 1;
    }
    default:
        return 0;
    }
}

static void dave_handle_binary(ws_client *ws, const uint8_t *msg, size_t n)
{
    if (n < 3) return;
    int          op = msg[2];
    const uint8_t *pl=msg+3;size_t pn=n-3;
    console_logf("[dave] <- op%d (%u bytes)", op, (unsigned)pn);
    if (!s_dave) return;
    switch (op) {
    case DAVE_OP_EXTERNAL_SENDER:
        if (dave_on_external_sender(s_dave, pl, pn) != 0)
            console_logf("[dave] external_sender install failed");
        else console_logf("[dave] external sender installed");
        break;
    case DAVE_OP_PROPOSALS: {
        // op28 payload is [Commit][Welcome] concatenated
        uint8_t *cbuf = malloc(32768), *wbuf = malloc(32768);
        size_t cl = 0, wl = 0;
        if (cbuf && wbuf &&
            dave_on_proposals(s_dave, pl, pn, NULL, 0, cbuf, &cl, 32768, wbuf, &wl, 32768) == 0) {
            uint8_t *both = cl ? malloc(cl + wl) : NULL;
            if (both) {
                memcpy(both, cbuf, cl);
                memcpy(both + cl, wbuf, wl);
                dave_send_binary(ws, DAVE_OP_COMMIT_WELCOME, both, cl + wl);
                free(both);
            }
        } else {
            console_logf("[dave] proposals->commit failed");
        }
        free(cbuf); free(wbuf);
        break;
    }
    case DAVE_OP_ANNOUNCE_COMMIT:
    case DAVE_OP_WELCOME:{
        if(pn<2){console_logf("[dave] missing transition id");break;}
        unsigned tid=((unsigned)pl[0]<<8)|pl[1];
        dave_media_pause();
        int rc=op==DAVE_OP_WELCOME?dave_on_welcome(s_dave,pl+2,pn-2,NULL,0):dave_on_commit(s_dave,pl+2,pn-2);
        console_logf("[dave] transition %u apply=%d",tid,rc);
        if(rc==0&&dave_established(s_dave)){
            if(tid==0){s_dave_pending_tid=-1;dave_media_resume();console_logf("[dave] initial media keys ready");}
            else{s_dave_pending_tid=(int)tid;json_t *r=json_pack("{s:i,s:{s:i}}","op",DAVE_OP_READY_FOR_TRANSITION,"d","transition_id",tid);vws_send(ws,r);json_decref(r);}
        }else{
            json_t *r=json_pack("{s:i,s:{s:i}}","op",DAVE_OP_INVALID_COMMIT_WELCOME,"d","transition_id",tid);vws_send(ws,r);json_decref(r);
            s_status="DAVE transition failed";
            dave_reset(s_dave);uint8_t kp[8192];size_t kl=0;
            if(dave_make_key_package(s_dave,kp,&kl,sizeof kp)==0){dave_prepare_epoch(s_dave,1);dave_send_binary(ws,DAVE_OP_KEY_PACKAGE,kp,kl);}
            console_logf("[dave] requested MLS recovery tid=%u",tid);
        }
        break;}

    default:
        console_logf("[dave] unhandled binary op%d", op);
        break;
    }
}

// Audio-thread key resolvers; return 0 until an epoch is established.
static int dave_my_key(uint8_t gen, uint8_t key[16])
{
    int r = 0;
    dave_lock();
    if (s_media_ready&&s_dave&&dave_established(s_dave))
        r = (dave_sender_key(s_dave, s_user, gen, key) == 0);
    dave_unlock();
    return r;
}

static int dave_peer_key(unsigned ssrc, uint8_t gen, uint8_t key[16])
{
    int r = 0;
    dave_lock();
    if (s_media_ready&&s_dave&&dave_established(s_dave)) {
        const char *uid = dave_uid_for_ssrc(ssrc);
        if (uid) r = (dave_sender_key(s_dave, uid, gen, key) == 0);
    }
    dave_unlock();
    return r;
}

static const voice_dave_hooks s_dave_audio_hooks = { dave_my_key, dave_peer_key, dave_key_revision };
#endif

static int udp_discover(const char *ip, int port, unsigned ssrc)
{
    s_udp = socket(AF_INET, SOCK_DGRAM, 0);
    if (s_udp < 0) return -1;
    struct sockaddr_in dst; memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET; dst.sin_port = htons((unsigned short)port);
    dst.sin_addr.s_addr = inet_addr(ip);
    if (connect(s_udp, (struct sockaddr *)&dst, sizeof(dst)) < 0) return -1;

    struct timeval tv = { 2, 0 };
    setsockopt(s_udp, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    unsigned char pkt[74]; memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x00; pkt[1] = 0x01;  // type: request
    pkt[2] = 0x00; pkt[3] = 70;  // length
    pkt[4] = (ssrc >> 24) & 0xFF; pkt[5] = (ssrc >> 16) & 0xFF;
    pkt[6] = (ssrc >> 8) & 0xFF;  pkt[7] = ssrc & 0xFF;

    unsigned char resp[74];
    int got=-1,valid=0;
    /* The dedicated voice socket needs no global HTTPS lock. Retry bounded
       discovery on packet loss; never accept a different SSRC or malformed reply. */
    for(int attempt=1;attempt<=3&&s_run;attempt++){
        int sent=(int)send(s_udp,pkt,sizeof pkt,0);
        if(sent!=(int)sizeof pkt){console_logf("[voice] discovery send attempt=%d result=%d",attempt,sent);continue;}
        got=(int)recv(s_udp,resp,sizeof resp,0);
        if(got==74&&resp[0]==0&&resp[1]==2&&resp[2]==0&&resp[3]==70&&
           !memcmp(resp+4,pkt+4,4)&&memchr(resp+8,0,64)&&
           (resp[72]||resp[73])&&inet_addr((const char*)resp+8)!=INADDR_NONE){
            valid=1;console_logf("[voice] discovery success attempt=%d",attempt);break;
        }
        console_logf("[voice] discovery attempt=%d reply_bytes=%d",attempt,got);
    }
    if(!valid){console_logf("[voice] discovery exhausted");return -1;}

    // address is a NUL-terminated string at offset 8; port is BE16 at offset 72
    resp[71] = '\0';
    snprintf(s_local_ip, sizeof(s_local_ip), "%.63s", (const char *)resp + 8);
    s_local_port = (resp[72] << 8) | resp[73];
    console_dbgf("[voice] discovered %s:%d", s_local_ip, s_local_port);
    return 0;
}

static const char *choose_mode(json_t *modes)
{
    const char *prefer[] = { "aead_xchacha20_poly1305_rtpsize",
                             "aead_aes256_gcm_rtpsize", NULL };
    for (int p = 0; prefer[p]; p++) {
        size_t n = json_array_size(modes);
        for (size_t i = 0; i < n; i++) {
            const char *m = json_string_value(json_array_get(modes, i));
            if (m && strcmp(m, prefer[p]) == 0) return prefer[p];
        }
    }
    const char *first = json_string_value(json_array_get(modes, 0));
    return first ? first : "aead_xchacha20_poly1305_rtpsize";
}


static void send_identify(ws_client *ws)
{
    // advertise our E2EE capability (0 when the gate is off)
    int dave_ver = VOICE_DAVE_ENABLE ? DAVE_PROTOCOL_VERSION : 0;
    json_t *d = json_pack("{s:s, s:s, s:s, s:s, s:i}",
                          "server_id",s_guild[0]?s_guild:s_chan,"user_id",s_user,
                          "session_id", s_session, "token", s_vtoken,
                          "max_dave_protocol_version", dave_ver);
    json_t *p = json_pack("{s:i, s:o}", "op", 0, "d", d);
    vws_send(ws, p);
    json_decref(p);
    console_dbgf("[voice] IDENTIFY sent (guild=%s dave=%d)", s_guild, dave_ver);
}

static void send_select_protocol(ws_client *ws, const char *mode)
{
    snprintf(s_mode, sizeof(s_mode), "%s", mode);
    json_t *data = json_pack("{s:s, s:i, s:s}",
                             "address", s_local_ip, "port", s_local_port, "mode", mode);
    json_t *d = json_pack("{s:s, s:o}", "protocol", "udp", "data", data);
    json_t *p = json_pack("{s:i, s:o}", "op", 1, "d", d);
    vws_send(ws, p);
    json_decref(p);
    console_dbgf("[voice] SELECT PROTOCOL mode=%s", mode);
}

static int worker(SceSize argsz, void *argp)
{
    (void)argsz; (void)argp;
    int had_call=0,retries=0,recover=0;
retry:
    recover=0;
    // wait for the main gateway to deliver the voice server assignment
    int64_t start = now_ms();
    while(s_run&&(!__atomic_load_n(&s_have_server,__ATOMIC_ACQUIRE)||!__atomic_load_n(&s_have_state,__ATOMIC_ACQUIRE))){
        if (now_ms() - start > 10000) { console_logf("[voice] assignment timeout: state=%d server=%d",s_have_state,s_have_server);s_status="Voice assignment timeout";recover=had_call; goto done; }
        sceKernelDelayThread(30 * 1000);
    }
    if (!s_run) goto done;
    console_logf("[voice] state and server received");
    if(s_ring_private){int r=discord_ring_call(s_chan,s_token,s_cacert);console_logf("[voice] private ring HTTP=%d",r);s_ring_private=0;store_lock();if(r>=200&&r<300&&s_outgoing_wait&&s_run)sounds_ringback(1);else ringback_stop_locked();store_unlock();}

    // build a wss URL from the endpoint (may arrive as bare host[:port])
    char url[192];
    const char *ep=s_endpoint;if(!strncmp(ep,"wss://",6))ep+=6;
    snprintf(url,sizeof url,"wss://%s%s?v=8",ep,strchr(ep,'/')?"":"/");
    s_status = "Connecting";
    console_dbgf("[voice] connecting %s", url);

    net_lock();
    ws_client *ws = ws_open(url, s_cacert, "https://discord.com", NULL);
    net_unlock();
    if (!ws) { s_status = "Voice failed"; recover=had_call;console_logf("[voice] ws connect failed"); goto done; }
    s_vws = ws;

#if VOICE_DAVE_ENABLE
    // create the MLS session; group id = the numeric voice channel id
    s_dave = NULL; s_dave_ver = 0; s_dave_pending_tid = -1;
    memset(s_ssrc_map, 0, sizeof s_ssrc_map);
    s_dave_mtx = sceKernelCreateMutex("cl_dave", 0, 0, NULL);
    native_memory("before DAVE session");
    s_dave = dave_session_create(s_user, str_to_u64(s_chan));
    native_memory("after DAVE session");
    if (!s_dave) console_logf("[dave] session create failed -- E2EE disabled this call");
#endif

    send_identify(ws);

    char *buf = NULL; size_t cap = 0;
    int hb=0, seq_ack=-1, awaiting_ack=0; int64_t last_hb=now_ms(), heartbeat_t=0;
    int audio_started = 0; unsigned char audio_key[32] = {0};

    int64_t handshake_start=now_ms(),media_wait_start=0;
    int close_code=0;
    while (s_run) {
        if(!net_is_connected()){recover=1;s_status="Wi-Fi lost";break;}
        if(!s_connected&&now_ms()-handshake_start>30000){console_logf("[voice] transport handshake timeout");s_status="Voice handshake timeout";recover=had_call;break;}
        /* Only continuous loss of authenticated media can time out. A normal
         * MLS transition late in a call must not reuse the initial deadline. */
        if(s_connected&&!s_media_ready){
            if(!media_wait_start)media_wait_start=now_ms();
            if(now_ms()-media_wait_start>45000){console_logf("[voice] encryption timeout continuous_ms=%u",(unsigned)(now_ms()-media_wait_start));s_status="Voice encryption timeout";break;}
        }else if(s_media_ready&&s_connected){
            media_wait_start=0;
        }
        int is_bin = 0;
        int n = vws_read(ws, &buf, &cap, 500, &is_bin);
        if (n < 0) { close_code=ws_last_close_code(ws); if(!net_is_connected()||close_code==0||close_code==1006||close_code==4015)recover=1; if(s_run)console_logf("[voice] ws closed code=%d pre_connect=%d media_ready=%d",close_code,!s_connected,s_media_ready); break; }
        if (n > 0 && is_bin) {  // binary frame (DAVE only)
            if(n>=3)seq_ack=((unsigned char)buf[0]<<8)|(unsigned char)buf[1];
#if VOICE_DAVE_ENABLE
            dave_lock();
            dave_handle_binary(ws, (const uint8_t *)buf, (size_t)n);
            dave_unlock();
#endif
            // DAVE off: ignore binary frames
        } else if (n > 0) {
            json_error_t e; json_t *root = json_loads(buf, 0, &e);
            if (root) {
                int op = (int)json_integer_value(json_object_get(root, "op"));
                json_t *d = json_object_get(root, "d");
                json_t *seq=json_object_get(root,"seq");if(json_is_integer(seq))seq_ack=(int)json_integer_value(seq);
                int dave_consumed = 0;
#if VOICE_DAVE_ENABLE
                if (op >= DAVE_OP_PREPARE_TRANSITION) {
                    dave_lock();
                    dave_consumed = dave_handle_json(ws, op, d);
                    dave_unlock();
                }
#endif
                if (dave_consumed < 0) { json_decref(root); break; }
                if (dave_consumed) {
                    // consumed by the DAVE state machine
                } else if (op == 8) {  // Hello
                    hb = (int)json_number_value(json_object_get(d, "heartbeat_interval"));
                    if (hb < 1000) hb = 13750;
                    last_hb = now_ms()-hb;awaiting_ack=0;
                    console_logf("[voice] HELLO hb=%d", hb);
                } else if (op == 2) {  // Ready
                    s_ssrc = (unsigned)json_integer_value(json_object_get(d, "ssrc"));
                    const char *ip = json_string_value(json_object_get(d, "ip"));
                    int port = (int)json_integer_value(json_object_get(d, "port"));
                    json_t *modes = json_object_get(d, "modes");
                    console_dbgf("[voice] READY ssrc=%u %s:%d", s_ssrc, ip ? ip : "?", port);
                    if (ip && udp_discover(ip, port, s_ssrc) == 0)
                        send_select_protocol(ws, choose_mode(modes));
                    else { console_logf("[voice] discovery failed"); s_status="UDP discovery failed"; recover=1; json_decref(root); break; }
                } else if (op == 4) {  // Session Description
                    const char *mode = json_string_value(json_object_get(d, "mode"));
                    json_t *key = json_object_get(d, "secret_key");
                    s_have_secret=0;
                    if (json_is_array(key)&&json_array_size(key)==32) {
                        size_t kn = json_array_size(key);
                        s_have_secret = 1;
                        for (size_t i = 0; i < kn && i < sizeof(s_secret); i++) {
                            json_t *v = json_array_get(key, i);
                            json_int_t byte = json_integer_value(v);
                            if (!json_is_integer(v) || byte < 0 || byte > 255) { s_have_secret = 0; break; }
                            s_secret[i] = (unsigned char)byte;
                        }
                    }
                    if (mode) snprintf(s_mode, sizeof(s_mode), "%s", mode);
#if VOICE_DAVE_ENABLE
                    json_t *dpv = json_object_get(d, "dave_protocol_version");
                    if (dpv) { s_dave_ver = (int)json_integer_value(dpv);
                               console_logf("[voice] negotiated dave_protocol_version=%d", s_dave_ver); }
                    if (!json_is_integer(dpv) || s_dave_ver < 1 || s_dave_ver > DAVE_PROTOCOL_VERSION || !s_dave || !s_have_secret) {
                        dave_media_pause(); s_status = "Voice encryption unavailable"; json_decref(root); break;
                    }
                    // Initial Select Protocol ACK requires a fresh MLS key package.
                    if(s_dave_ver>0&&s_dave){
                        uint8_t kp[8192];size_t kl=0;
                        dave_lock();
                        native_memory("before DAVE key package");
                        int kr=dave_make_key_package(s_dave,kp,&kl,sizeof kp);
                        dave_unlock();
                        native_memory("after DAVE key package");
                        if(kr==0){dave_send_binary(ws,DAVE_OP_KEY_PACKAGE,kp,kl);console_logf("[dave] initial key package sent");}
                        else console_logf("[dave] initial key package failed");
                    }
#endif
                    s_connected = 0; s_status = "Starting audio";
                    console_dbgf("[voice] SESSION DESCRIPTION mode=%s key=%d bytes -> CONNECTED",
                                 s_mode, s_have_secret ? 32 : 0);
                    // start audio only when the secret_key changes
                    if (s_have_secret && s_udp >= 0 &&
                        (!audio_started || memcmp(audio_key, s_secret, 32) != 0)) {
                        if (audio_started) voice_audio_stop();
#if VOICE_DAVE_ENABLE
                        // register the E2EE key resolvers before the audio threads start
                        voice_audio_set_dave(&s_dave_audio_hooks);
#endif
                        native_memory("before Opus audio");
                        int ar=voice_audio_start(s_udp,s_ssrc,s_secret,s_mode,voice_send_speaking);
                        native_memory("after Opus audio");
                        if(ar==0){memcpy(audio_key,s_secret,32);audio_started=1;}
                        else{audio_started=0;s_status="Audio init failed";console_logf("[voice] audio start failed");}
                    }
                    if(audio_started){s_connected=1;s_status="Transport ready";if(!had_call){had_call=1;voice_start_clock();}
                    }
                } else if (op == 11) {
                    json_t *roster=json_object_get(d,"user_ids");size_t ri;json_t *rv;json_array_foreach(roster,ri,rv)voice_transport_peer(json_string_value(rv),1);
#if VOICE_DAVE_ENABLE
                    json_t *ids=json_object_get(d,"user_ids");size_t i;json_t *id;
                    dave_lock();
                    if(json_is_array(ids)){json_array_foreach(ids,i,id){const char *uid=json_string_value(id);if(uid)dave_recognize_user(s_dave,uid,1);}}
                    dave_unlock();console_logf("[voice] clients connect count=%u",(unsigned)json_array_size(ids));
#endif
                } else if (op == 13) {
                    voice_transport_peer(json_string_value(json_object_get(d,"user_id")),0);
#if VOICE_DAVE_ENABLE
                    const char *uid=json_string_value(json_object_get(d,"user_id"));
                    dave_lock();
                    if(uid){dave_recognize_user(s_dave,uid,0);for(int i=0;i<VOICE_SSRC_MAP_N;i++)if(!strcmp(s_ssrc_map[i].uid,uid)){memset(&s_ssrc_map[i],0,sizeof s_ssrc_map[i]);__atomic_add_fetch(&s_key_revision,1,__ATOMIC_ACQ_REL);}}
                    dave_unlock();console_logf("[voice] client disconnect");
#endif
                } else if (op == 5) {  // incoming Speaking: ssrc<->user_id
                    voice_transport_peer(json_string_value(json_object_get(d,"user_id")),1);
#if VOICE_DAVE_ENABLE
                    dave_lock();dave_note_speaker(d);dave_unlock();
#endif
                } else if (op == 6) {  // Heartbeat ACK (v8)
                    json_t *t=json_object_get(d,"t");if(json_is_integer(t)&&json_integer_value(t)==heartbeat_t){awaiting_ack=0;int64_t elapsed=now_ms()-heartbeat_t;if(elapsed>=0&&elapsed<60000)__atomic_store_n(&s_ping_ms,(int)elapsed,__ATOMIC_RELAXED);console_logf("[voice] heartbeat ACK seq=%d",seq_ack);}
                }
                json_decref(root);
            }
        }
        if (hb > 0 && now_ms() - last_hb >= hb) {
            if(awaiting_ack){recover=1;console_logf("[voice] heartbeat ACK timeout seq=%d",seq_ack);s_status="Voice heartbeat timeout";break;}
            heartbeat_t=now_ms();
            json_t *p=json_pack("{s:i,s:{s:I,s:i}}","op",3,"d","t",(json_int_t)heartbeat_t,"seq_ack",seq_ack);
            if(!p||vws_send(ws,p)!=0){recover=1;if(p)json_decref(p);s_status="Voice heartbeat send failed";break;}
            json_decref(p);awaiting_ack=1;last_hb=heartbeat_t;
            console_logf("[voice] heartbeat sent seq=%d",seq_ack);
        }
    }

#if VOICE_DAVE_ENABLE
    dave_media_pause();
#endif
    voice_audio_stop();
    s_vws = NULL;
#if VOICE_DAVE_ENABLE
    voice_audio_set_dave(NULL);
    dave_session_free(s_dave); s_dave = NULL;
#endif
    free(buf);
    net_lock();
    ws_close(ws);
    net_unlock();

done:
#if VOICE_DAVE_ENABLE
    dave_media_pause();
#endif
    voice_audio_stop();
    s_vws = NULL;
#if VOICE_DAVE_ENABLE
    voice_audio_set_dave(NULL);
    if (s_dave_mtx >= 0) { sceKernelDeleteMutex(s_dave_mtx); s_dave_mtx = -1; }
    dave_session_free(s_dave); s_dave = NULL;
#endif
    if (s_udp >= 0) { close(s_udp); s_udp = -1; }
    s_connected=0;s_media_ready=0;__atomic_store_n(&s_ping_ms,-1,__ATOMIC_RELAXED);
    store_lock();ringback_stop_locked();store_unlock();
    if(s_run&&s_active&&(recover||!net_is_connected())&&retries<3){
        retries++;console_logf("[voice] reconnect attempt=%d",retries);s_status="Reconnecting (muted)";voice_audio_set_muted(1);s_mute_before_deaf=1;
        int64_t backoff=now_ms()+(1000LL<<(retries-1));while(s_run&&now_ms()<backoff)sceKernelDelayThread(100000);
        int64_t deadline=now_ms()+60000;while(s_run&&now_ms()<deadline&&(!net_is_connected()||strcmp(gateway_status(),"Connected")))sceKernelDelayThread(250000);
        if(s_run&&net_is_connected()&&!strcmp(gateway_status(),"Connected")){s_have_server=s_have_state=s_have_secret=s_media_ready=0;s_ring_private=0;gateway_voice_update(s_guild,s_chan);goto retry;}
    }
    if(had_call)sounds_play(SOUND_LEAVE);
    if(s_active&&s_run){
        console_logf("[voice] final disconnect transport_seen=%d retries=%d",had_call,retries);
        if(!strcmp(s_status,"Connecting")||!strcmp(s_status,"Transport ready")||!strcmp(s_status,"Starting audio"))s_status="Disconnected";
        gateway_voice_update(s_guild, "");s_run=0;
    }
    return 0;
}


void voice_on_server(const char *token, const char *endpoint,
                     const char *session_id, const char *guild_id,
                     const char *channel_id)
{
    if (!s_active) return;
    if(s_guild[0]){if(!guild_id||strcmp(guild_id,s_guild))return;}
    else{if((guild_id&&guild_id[0])||(channel_id&&channel_id[0]&&strcmp(channel_id,s_chan)))return;}
    if(!token||!token[0]||!endpoint||!endpoint[0])return;
    snprintf(s_vtoken, sizeof(s_vtoken), "%s", token ? token : "");
    snprintf(s_endpoint, sizeof(s_endpoint), "%s", endpoint ? endpoint : "");
    (void)session_id;
    __atomic_store_n(&s_have_server,1,__ATOMIC_RELEASE);
    console_dbgf("[voice] server assigned: %s", s_endpoint);
}

void voice_on_state(const char *channel_id,const char *session_id,const char *user_id){
    if(!s_active||!channel_id||strcmp(channel_id,s_chan)||!session_id||!session_id[0])return;
    snprintf(s_session,sizeof s_session,"%s",session_id);snprintf(s_user,sizeof s_user,"%s",user_id?user_id:"");
    __atomic_store_n(&s_have_state,1,__ATOMIC_RELEASE);
}
static int voice_join_impl(const char *guild_id,const char *channel_id,const char *token,const char *cacert_path,int ring)
{
    if (!guild_id || !channel_id || !channel_id[0]) return -1;
    if (!VOICE_JOIN_ENABLE) {
        console_logf("[voice] join refused: voice disabled (DAVE E2EE required)");
        return -1;
    }
    if (s_active) voice_leave();
    voice_mic_test_stop();

    // run the crypto self-tests once, on first join
    static int s_crypto_checked;
    if (!s_crypto_checked) {
        s_crypto_checked = 1;
        int err = voice_audio_selftest();
#if VOICE_DAVE_ENABLE
        native_memory("before DAVE selftest");
        err |= dave_selftest();
        native_memory("after DAVE selftest");
#endif
        if (err) { s_crypto_checked = 0; console_logf("[voice] selftest failed: %d", err); return -1; }
    }

    snprintf(s_guild, sizeof(s_guild), "%s", guild_id);
    snprintf(s_chan, sizeof(s_chan), "%s", channel_id);
    snprintf(s_token, sizeof(s_token), "%s", token ? token : "");
    snprintf(s_cacert, sizeof(s_cacert), "%s", cacert_path ? cacert_path : "");
    s_have_server=s_have_state=s_media_ready=0;s_have_secret=0;s_connected=0;s_ring_private=ring;
    voice_audio_set_muted(1);voice_audio_set_deafened(0);s_mute_before_deaf=1;
    __atomic_store_n(&s_ping_ms,-1,__ATOMIC_RELAXED);store_lock();memset(s_peer_gain,0,sizeof s_peer_gain);store_unlock();
    __atomic_store_n(&s_call_clock_set,0,__ATOMIC_RELEASE);
    s_active = 1; s_run = 1; s_status = "Requesting";
    sounds_ring(0);
    store_lock();ringback_stop_locked();s_outgoing_wait=!!ring;
    if(s_outgoing_wait)for(int i=0;i<128;i++)if(s_peers[i].id[0]&&!strcmp(s_peers[i].channel,s_chan)&&strcmp(s_peers[i].id,store_me_id())){ringback_stop_locked();break;}
    store_unlock();

    // ask the main gateway to move us into the voice channel (op4)
    gateway_voice_update(guild_id, channel_id);

    s_thread = sceKernelCreateThread("cl_voice", worker, 0x50, 0x40000, 0, 
#ifdef TPC_BG_LAB4
      0,
#else
      SCE_KERNEL_CPU_MASK_USER_2,
#endif
      NULL);
    if (s_thread < 0) { gateway_voice_update(guild_id, ""); s_active = 0; s_run = 0; s_status = "Idle"; return -1; }
    if (sceKernelStartThread(s_thread, 0, NULL) < 0) {
        sceKernelDeleteThread(s_thread); s_thread = -1;
        gateway_voice_update(guild_id, ""); s_active = s_run = 0; s_status = "Start failed"; return -1;
    }
    console_dbgf("[voice] join #%s", channel_id);
    return 0;
}

int voice_join(const char *guild_id,const char *channel_id,const char *token,const char *ca){return voice_join_impl(guild_id,channel_id,token,ca,0);}
int voice_join_private(const char *channel_id,const char *token,const char *ca){return voice_join_impl("",channel_id,token,ca,1);}

int voice_accept(const char *channel,const char *token,const char *ca){int rc=voice_join_impl("",channel,token,ca,0);if(rc==0)voice_incoming_update(channel,0);return rc;}

void voice_leave(void)
{
    if (!s_active) return;
    console_dbgf("[voice] leaving");
    // tell the gateway to leave the voice channel (op4, empty channel)
    gateway_voice_update(s_guild, "");
    s_run = 0;
    store_lock();ringback_stop_locked();store_unlock();
    if (s_thread >= 0) {
        sceKernelWaitThreadEnd(s_thread, NULL, NULL);
        sceKernelDeleteThread(s_thread);
        s_thread = -1;
    }
    s_active=0;s_connected=0;s_have_server=s_have_state=s_media_ready=0;
    voice_audio_set_deafened(0);s_mute_before_deaf=1;
    s_chan[0] = '\0';
    s_status = "Idle";
}
