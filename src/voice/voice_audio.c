#include "voice/voice_audio.h"
#include "voice/voice.h"
#include "media/sounds.h"
#include "model/settings.h"
#include "voice/voice_crypto.h"
#if VOICE_DAVE_ENABLE
#include "voice/dave_frame.h"
#endif
#include "console.h"
#include "net_common.h"

#include <string.h>
#include <stdint.h>
#include <sys/socket.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <psp2/net/net.h>

#include <opus/opus.h>
#if VD_HAVE_AEC
#include <speex/speex_echo.h>
#endif
#include <psp2/audioout.h>
#include <psp2/audioin.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>

// Voice audio pipeline (Vita-only: Opus + sceAudio + threads). Transport crypto
// and RTP framing live in voice_crypto.c.

int voice_audio_selftest(void) { return voice_crypto_selftest(); }

// RX thread: drains the non-blocking UDP socket (net_lock held only per recv),
// decrypts + Opus-decodes per SSRC, mixes into 20ms mono frames for sceAudioOut.

#define VA_FRAME_SAMPLES 960  // 20ms @ 48kHz, per channel
#define VA_MAX_SPEAKERS  8
#define VA_JITTER_SLOTS 16
#define VA_OPUS_MAX 1275
#define VA_DECODE_MAX 5760
#ifdef TPC_BG_LAB4
#define VA_PREFILL 3
#define VA_RX_PROFILE SCE_AUDIO_OUT_PORT_TYPE_VOICE
#define VA_RX_AFFINITY 0
#define VA_TX_AFFINITY 0
#define VA_COMPLEXITY 2
#else
#define VA_PREFILL 5
#define VA_RX_PROFILE SCE_AUDIO_OUT_PORT_TYPE_MAIN
#define VA_RX_AFFINITY SCE_KERNEL_CPU_MASK_USER_2
#define VA_TX_AFFINITY SCE_KERNEL_CPU_MASK_USER_1
#define VA_COMPLEXITY 3
#endif
#define VA_RX_RATE 48000
#define VA_MIC_FRAME 320

static volatile int  s_run;
#if VD_HAVE_AEC
// One RX producer, one TX consumer. Never block the audio output thread.
#define AEC_SLOTS 8
static int16_t aec_ref[AEC_SLOTS][VA_MIC_FRAME];
static unsigned aec_read,aec_write;
static void aec_feed(const int16_t *mix){
    if(!__atomic_load_n(&g_settings.echo_cancel,__ATOMIC_RELAXED))return;
    unsigned w=__atomic_load_n(&aec_write,__ATOMIC_RELAXED),r=__atomic_load_n(&aec_read,__ATOMIC_ACQUIRE);
    if(w-r>=AEC_SLOTS)return;
    for(int i=0;i<VA_MIC_FRAME;i++)aec_ref[w%AEC_SLOTS][i]=(mix[3*i]+(int)mix[3*i+1]+mix[3*i+2])/3;
    __atomic_store_n(&aec_write,w+1,__ATOMIC_RELEASE);
}
static void aec_discard(void){__atomic_store_n(&aec_read,__atomic_load_n(&aec_write,__ATOMIC_ACQUIRE),__ATOMIC_RELEASE);}
static void aec_process(SpeexEchoState *aec,int16_t *mic){
    int16_t ref[VA_MIC_FRAME]={0},clean[VA_MIC_FRAME];
    unsigned r=__atomic_load_n(&aec_read,__ATOMIC_RELAXED),w=__atomic_load_n(&aec_write,__ATOMIC_ACQUIRE);
    if(w-r>AEC_SLOTS-2){r=w-2;__atomic_store_n(&aec_read,r,__ATOMIC_RELEASE);}
    if(r!=w){memcpy(ref,aec_ref[r%AEC_SLOTS],sizeof ref);__atomic_store_n(&aec_read,r+1,__ATOMIC_RELEASE);}
    // Speex's capture/playback API accounts for two frames of output buffering.
    speex_echo_playback(aec,ref);speex_echo_capture(aec,mic,clean);memcpy(mic,clean,sizeof clean);
}
#endif
static int16_t gain_sample(int sample,int gain){int v=sample*gain/100;return (int16_t)(v>32767?32767:v< -32768?-32768:v);}
// Soft-knee limiter for boosted output; keep normal volume unchanged.
static int16_t output_sample(int sample,int gain){int v=sample*gain/100;if(gain>100){int sign=v<0?-1:1;int a=v*sign;if(a>24000){int excess=a-24000;a=24000+excess*8767/(excess+8767);}v=a*sign;}return gain_sample(v,100);}
static int           s_udp = -1;  // borrowed from voice.c
static int           s_aport = -1;  // sceAudioOut port
static int           s_mode_id;
static unsigned char s_key[32];
static unsigned      s_ssrc;  // our own ssrc (ignore our loopback)
static void        (*s_on_speaking)(int);
static SceUID        s_rx_thread = -1;
static unsigned s_played,s_decoded;
unsigned voice_audio_received(void){return __atomic_load_n(&s_decoded,__ATOMIC_RELAXED);}

typedef struct {uint16_t seq,len;uint32_t ts;unsigned char data[VA_OPUS_MAX];} va_packet;
typedef struct {
    unsigned ssrc;OpusDecoder *dec;
    va_packet q[VA_JITTER_SLOTS];
    unsigned count;uint16_t next;uint32_t next_ts;int started,wait,missing;
    int pcm_pos,pcm_n;int16_t pcm[VA_DECODE_MAX];
} va_speaker;
static va_speaker s_spk[VA_MAX_SPEAKERS];
static unsigned s_activity_ssrc[VA_MAX_SPEAKERS],s_activity_until[VA_MAX_SPEAKERS],s_local_until;
static unsigned audio_ms(void){return (unsigned)(sceKernelGetProcessTimeWide()/1000ULL);}
static void activity_mark(unsigned *until){__atomic_store_n(until,audio_ms()+260,__ATOMIC_RELEASE);}
static int activity_live(unsigned *until){unsigned t=__atomic_load_n(until,__ATOMIC_ACQUIRE);return t&&(int32_t)(t-audio_ms())>0;}
int voice_audio_local_speaking(void){return !voice_audio_muted()&&activity_live(&s_local_until);}
int voice_audio_remote_speaking(unsigned ssrc){if(!ssrc)return 0;for(int i=0;i<VA_MAX_SPEAKERS;i++)if(__atomic_load_n(&s_activity_ssrc[i],__ATOMIC_ACQUIRE)==ssrc)return activity_live(&s_activity_until[i]);return 0;}
static void activity_clear(void){__atomic_store_n(&s_local_until,0,__ATOMIC_RELEASE);for(int i=0;i<VA_MAX_SPEAKERS;i++){__atomic_store_n(&s_activity_until[i],0,__ATOMIC_RELEASE);__atomic_store_n(&s_activity_ssrc[i],0,__ATOMIC_RELEASE);}}


#if VOICE_DAVE_ENABLE
// DAVE inner-layer key resolvers (from voice.c) + derived-key caches, so the hooks
// are called only on a generation change.
static const voice_dave_hooks *s_dave_hooks;

void voice_audio_set_dave(const voice_dave_hooks *h) { s_dave_hooks = h; }

// Our TX media key at the current generation.
static uint32_t s_tx_nonce;  // monotonic 32-bit truncated sync nonce
static int      s_tx_key_gen = -1;
static int      s_tx_key_ok;
static unsigned s_tx_key_revision;
static uint8_t  s_tx_key[16];

// Per-remote-SSRC RX media-key cache (ssrc==0 => unused slot).
static struct { unsigned ssrc; int gen; unsigned revision; uint8_t key[16]; int ok; } s_rxkey[VA_MAX_SPEAKERS];

static int rxkey_get(unsigned ssrc, uint8_t gen, uint8_t out[16])
{
    if (!s_dave_hooks || !s_dave_hooks->sender_key || !s_dave_hooks->revision) return 0;
    unsigned revision=s_dave_hooks->revision();if(!revision)return 0;
    int slot = -1;
    for (int i = 0; i < VA_MAX_SPEAKERS; i++)
        if (s_rxkey[i].ssrc == ssrc) { slot = i; break; }
    if (slot < 0)
        for (int i = 0; i < VA_MAX_SPEAKERS; i++)
            if (s_rxkey[i].ssrc == 0) {
                slot = i; s_rxkey[i].ssrc = ssrc; s_rxkey[i].gen = -1; s_rxkey[i].ok = 0; break;
            }
    if (slot < 0) return 0;  // cache full
    if(!s_rxkey[slot].ok||s_rxkey[slot].gen!=(int)gen||s_rxkey[slot].revision!=revision){
        s_rxkey[slot].ok=s_dave_hooks->sender_key(ssrc,gen,s_rxkey[slot].key);
        s_rxkey[slot].gen=gen;s_rxkey[slot].revision=revision;
    }
    if(!s_rxkey[slot].ok||s_dave_hooks->revision()!=revision)return 0;
    memcpy(out, s_rxkey[slot].key, 16);
    return 1;
}
#endif  // VOICE_DAVE_ENABLE

static va_speaker *speaker_for(unsigned ssrc){
    for(int i=0;i<VA_MAX_SPEAKERS;i++)if(s_spk[i].dec&&s_spk[i].ssrc==ssrc)return &s_spk[i];
    for(int i=0;i<VA_MAX_SPEAKERS;i++)if(!s_spk[i].dec){
        int err=0;OpusDecoder *d=opus_decoder_create(VA_RX_RATE,1,&err);if(!d)return NULL;
        s_spk[i].dec=d;s_spk[i].ssrc=ssrc;
        __atomic_store_n(&s_activity_ssrc[i],ssrc,__ATOMIC_RELEASE);
        return &s_spk[i];
    }
    return NULL;
}
static int jitter_put(va_speaker *sp,uint16_t seq,uint32_t ts,const unsigned char *data,int len){
    if(len<=0||len>VA_OPUS_MAX)return -1;
    if(sp->started&&(int16_t)(seq-sp->next)<0)return -2;
    if(sp->started&&(int16_t)(seq-sp->next)>=VA_JITTER_SLOTS*2){
        sp->count=0;sp->started=0;sp->wait=0;sp->missing=0;sp->pcm_n=sp->pcm_pos=0;opus_decoder_ctl(sp->dec,OPUS_RESET_STATE);
    }
    unsigned i=0;while(i<sp->count&&(int16_t)(sp->q[i].seq-seq)<0)i++;
    if(i<sp->count&&sp->q[i].seq==seq)return -2;
    if(sp->count==VA_JITTER_SLOTS){if(i==sp->count)return -3;sp->count--;}
    memmove(sp->q+i+1,sp->q+i,(sp->count-i)*sizeof sp->q[0]);
    sp->q[i].seq=seq;sp->q[i].ts=ts;sp->q[i].len=(uint16_t)len;memcpy(sp->q[i].data,data,len);sp->count++;return 0;
}
static void jitter_pop(va_speaker *sp){if(sp->count){sp->count--;memmove(sp->q,sp->q+1,sp->count*sizeof sp->q[0]);}}
static int playout(va_speaker *sp,int16_t *out,unsigned *plc,unsigned *bad,unsigned *decoded){
    int filled=0,real=0;
    if(!sp->started){
        if(!sp->count){sp->wait=0;return 0;}
        if(sp->count<VA_PREFILL&&++sp->wait<VA_PREFILL)return 0;
        sp->started=1;sp->next=sp->q[0].seq;sp->next_ts=sp->q[0].ts;sp->missing=0;sp->wait=0;
    }
    while(filled<VA_FRAME_SAMPLES){
        if(sp->pcm_pos<sp->pcm_n){
            int take=sp->pcm_n-sp->pcm_pos;if(take>VA_FRAME_SAMPLES-filled)take=VA_FRAME_SAMPLES-filled;
            memcpy(out+filled,sp->pcm+sp->pcm_pos,(size_t)take*sizeof(int16_t));
            sp->pcm_pos+=take;filled+=take;real=1;continue;
        }
        sp->pcm_n=sp->pcm_pos=0;
        while(sp->count&&(int16_t)(sp->q[0].seq-sp->next)<0)jitter_pop(sp);
        int got=0;
        if(sp->count&&sp->q[0].seq==sp->next){
            // A discontinuity after silence is not a packet loss. Restart decoder history.
            if((int32_t)(sp->q[0].ts-sp->next_ts)>VA_FRAME_SAMPLES*3)opus_decoder_ctl(sp->dec,OPUS_RESET_STATE);
            uint32_t ts=sp->q[0].ts;
            got=opus_decode(sp->dec,sp->q[0].data,sp->q[0].len,sp->pcm,VA_DECODE_MAX,0);
            jitter_pop(sp);sp->next++;sp->missing=0;
            if(got>0){sp->next_ts=ts+(uint32_t)got;(*decoded)++;}
            else{(*bad)++;sp->next_ts=ts+VA_FRAME_SAMPLES;}
        }else{
            if(++sp->missing>3){
                sp->started=0;sp->wait=0;sp->missing=0;opus_decoder_ctl(sp->dec,OPUS_RESET_STATE);break;
            }
            // Use in-band FEC when the next packet is present, otherwise PLC.
            if(sp->count&&sp->q[0].seq==(uint16_t)(sp->next+1))
                got=opus_decode(sp->dec,sp->q[0].data,sp->q[0].len,sp->pcm,VA_FRAME_SAMPLES,1);
            else got=opus_decode(sp->dec,NULL,0,sp->pcm,VA_FRAME_SAMPLES,0);
            sp->next++;sp->next_ts+=VA_FRAME_SAMPLES;(*plc)++;
        }
        if(got<=0)break;sp->pcm_n=got;
    }
    if(filled<VA_FRAME_SAMPLES)memset(out+filled,0,(VA_FRAME_SAMPLES-filled)*sizeof(int16_t));
    return real;
}

static int rx_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    static uint8_t pkt[1600], plain[1600];
    static int16_t frame[VA_FRAME_SAMPLES];
    static int16_t buffers[2][VA_FRAME_SAMPLES] __attribute__((aligned(64)));
    static int32_t sum[VA_FRAME_SAMPLES];
    unsigned buf_index=0,log_start=audio_ms(),output_start=audio_ms(),output_frames=0;

    unsigned short_packets=0,other_packets=0,rtp_voice=0,self_packets=0;
    unsigned packets=0,outer=0,no_key=0,inner=0,decoded=0,outfail=0,ticks=0,late=0,plc=0,bad=0,overflow=0,work_max=0,over_budget=0;
    unsigned next=audio_ms(),max_gap=0,max_out=0,last=0,skipped=0,resync=0;
    while (s_run) {
#ifdef TPC_BG_LAB4
        unsigned now_tick=audio_ms();int32_t until=(int32_t)(next-now_tick);
        if(until>0){sceKernelDelayThread((unsigned)until*1000);continue;}
        unsigned missed=(now_tick-next)/20;next+=(missed+1)*20;skipped+=missed;
        if(last&&now_tick-last>max_gap)max_gap=now_tick-last;last=now_tick;
        if(missed>=3){for(int k=0;k<VA_MAX_SPEAKERS;k++)if(s_spk[k].dec){va_speaker *sp=&s_spk[k];sp->count=0;sp->started=sp->wait=sp->missing=sp->pcm_n=sp->pcm_pos=0;opus_decoder_ctl(sp->dec,OPUS_RESET_STATE);}resync++;}
#endif
        int16_t *mix=buffers[buf_index++&1];memset(mix,0,VA_FRAME_SAMPLES*sizeof *mix);memset(sum,0,sizeof sum);
        unsigned drain_start=audio_ms();
        for (int guard = 0; guard < 64 && s_run; guard++) {
            // Bound network/crypto work per 20 ms playout tick.
            if(guard>=8 && audio_ms()-drain_start>=6)break;  // drain this tick's packets
            // Dedicated UDP socket; do not queue real-time audio behind HTTPS.
            int n = (int)recv(s_udp,pkt,sizeof pkt,0);
            if (n <= 0) break;
            packets++;
            if (n < 12) {short_packets++;continue;}
            int ptype = pkt[1] & 0x7F;
            if ((pkt[0]>>6)!=2||ptype != 120) {other_packets++;if(other_packets<=8)console_logf("[voice-rx] nonvoice UDP len=%d version=%u type=%u",n,(unsigned)(pkt[0]>>6),(unsigned)pkt[1]);continue;}
            rtp_voice++;  // Discord Opus; never feed video/RTCP to decoder
            unsigned ssrc = ((unsigned)pkt[8] << 24) | ((unsigned)pkt[9] << 16) |
                            ((unsigned)pkt[10] << 8) | pkt[11];
            if (ssrc == s_ssrc) {self_packets++;continue;}  // our own loopback
            int plen = voice_packet_open(s_mode_id, s_key, pkt, (size_t)n, plain, sizeof plain);
            if (plen < 0) {outer++;continue;}  // auth fail / malformed
            const uint8_t *opus = plain; int olen = plen;
            if (pkt[0] & 0x10) {  // extension body is encrypted
                size_t hl = voice_rtp_header_len(pkt, (size_t)n);
                if (hl >= 4) {
                    int words = ((int)pkt[hl - 2] << 8) | pkt[hl - 1];
                    int skip = words * 4;
                    if(skip>olen){bad++;continue;}opus+=skip;olen-=skip;
                }
            }
            if(pkt[0]&0x20){if(olen<=0)continue;unsigned pad=opus[olen-1];if(!pad||pad>(unsigned)olen){bad++;continue;}olen-=pad;}
            if (olen <= 0) continue;
#if VOICE_DAVE_ENABLE
            // Inner E2EE: if this is a DAVE frame (0xFAFA trailer) with keys,
            // unwrap authenticated Opus; non-DAVE payloads are rejected.
            static uint8_t dave_plain[1600];
            if (s_dave_hooks && s_dave_hooks->sender_key) {
                uint32_t fnonce;
                if (dave_frame_peek_nonce(opus, (size_t)olen, &fnonce) == 0) {
                    uint8_t key[16];
                    if (!rxkey_get(ssrc, (uint8_t)(fnonce >> 24), key))
                        {no_key++;continue;}  // no key for sender/gen: drop
                    int dl = dave_frame_decrypt(key, opus, (size_t)olen,
                                                dave_plain, sizeof dave_plain, NULL);
                    if (dl <= 0) {inner++;continue;}  // E2EE auth fail: drop
                    opus = dave_plain; olen = dl;
                } else {inner++;continue;} // refuse plaintext in experimental E2EE mode
            } else continue;
#endif
            va_speaker *sp=speaker_for(ssrc);if(!sp)continue;
            uint16_t seq=((uint16_t)pkt[2]<<8)|pkt[3];uint32_t ts=((uint32_t)pkt[4]<<24)|((uint32_t)pkt[5]<<16)|((uint32_t)pkt[6]<<8)|pkt[7];
            int qr=jitter_put(sp,seq,ts,opus,olen);if(qr==-2)late++;else if(qr==-3)overflow++;else if(qr<0)bad++;
        }
        int active=0;for(int k=0;k<VA_MAX_SPEAKERS;k++)if(s_spk[k].dec){
#ifdef TPC_BG_LAB4
            va_speaker *sp=&s_spk[k];if(sp->count>6){while(sp->count>VA_PREFILL)jitter_pop(sp);sp->started=sp->wait=sp->missing=sp->pcm_n=sp->pcm_pos=0;opus_decoder_ctl(sp->dec,OPUS_RESET_STATE);resync++;}
#endif

            memset(frame,0,sizeof frame);if(!playout(&s_spk[k],frame,&plc,&bad,&decoded))continue;
            int peer_gain=voice_ssrc_volume(s_spk[k].ssrc);
            int64_t energy=0;for(int j=0;j<VA_FRAME_SAMPLES;j++){int v=frame[j];energy+=(int64_t)v*v;if(peer_gain)sum[j]+=gain_sample(v,peer_gain);}
            if(energy/VA_FRAME_SAMPLES>90000)activity_mark(&s_activity_until[k]);if(peer_gain)active++;
        }
        __atomic_store_n(&s_decoded,decoded,__ATOMIC_RELAXED);
        int gain=__atomic_load_n(&g_settings.output_gain,__ATOMIC_RELAXED);
        int divisor=active>1?active:1;
        if(voice_audio_deafened())memset(mix,0,VA_FRAME_SAMPLES*sizeof *mix);
        else for(int i=0;i<VA_FRAME_SAMPLES;i++)mix[i]=output_sample(sum[i]/divisor+mix[i],gain);
#if VD_HAVE_AEC
        if(s_aport>=0)aec_feed(mix);
#endif
        unsigned work=audio_ms()-drain_start;if(work>work_max)work_max=work;if(work>=20)over_budget++;
        if(s_aport>=0){if(sceAudioOutOutput(s_aport,mix)<0){outfail++;sceKernelDelayThread(20000);}else{s_played++;output_frames+=VA_FRAME_SAMPLES;}}
        else sceKernelDelayThread(20 * 1000);
        unsigned now=audio_ms();
#ifdef TPC_BG_LAB4
        unsigned output_ms=now-drain_start-work;if(output_ms>max_out)max_out=output_ms;
        if(now-log_start>=5000)console_logf("[bg-rx] max_gap_ms=%u output_wait_max_ms=%u skipped=%u resync=%u",max_gap,max_out,skipped,resync);
#endif
        if(now-log_start>=5000){unsigned elapsed=now-output_start;console_logf("[voice-rx] mono PCM frames=%u elapsed_ms=%u effective_hz=%u",output_frames,elapsed,elapsed?(unsigned)((uint64_t)output_frames*1000/elapsed):0);console_logf("[voice-rx] work_max_ms=%u over_20ms=%u",work_max,over_budget);work_max=over_budget=0;log_start=now;output_start=now;output_frames=0;}
        if((ticks+1)%250==0)console_logf("[voice-rx] packet_types short=%u other=%u voice_rtp=%u self=%u",short_packets,other_packets,rtp_voice,self_packets);
        if(++ticks%250==0)console_logf("[voice-rx] UDP=%u outer_fail=%u no_key=%u inner_fail=%u opus=%u out_fail=%u late=%u plc=%u bad=%u overflow=%u",packets,outer,no_key,inner,decoded,outfail,late,plc,bad,overflow);
    }
    console_logf("[voice-rx] final packet_types short=%u other=%u voice_rtp=%u self=%u",short_packets,other_packets,rtp_voice,self_packets);
    console_logf("[voice-rx] final UDP=%u outer_fail=%u no_key=%u inner_fail=%u opus=%u out_fail=%u late=%u plc=%u bad=%u overflow=%u",packets,outer,no_key,inner,decoded,outfail,late,plc,bad,overflow);
    return 0;
}

// TX: native 16kHz mono capture, 20ms Opus VOIP frames; RTP clock stays 48kHz.

#define VA_MIC_GRAIN   256  // sceAudioIn VOICE grain @ 16kHz (16ms)
#define VA_VAD_MS2     700000  // mean-square energy gate
#define VA_VAD_HANG    25  // quiet frames before we stop (~500ms)

static SceUID       s_tx_thread = -1;
static int          s_mic = -1;
static OpusEncoder *s_enc;
static int s_deafened;
void voice_audio_set_deafened(int deafened){__atomic_store_n(&s_deafened,!!deafened,__ATOMIC_RELEASE);}
int voice_audio_deafened(void){return __atomic_load_n(&s_deafened,__ATOMIC_ACQUIRE);}
static int s_ptt_held;
void voice_audio_ptt_set(int held){__atomic_store_n(&s_ptt_held,!!held,__ATOMIC_RELEASE);}
int voice_audio_ptt_blocked(void){return __atomic_load_n(&g_settings.push_to_talk,__ATOMIC_RELAXED)&&!__atomic_load_n(&s_ptt_held,__ATOMIC_ACQUIRE);}
static int s_muted = 1;  // explicit unmute required; default to privacy
void voice_audio_set_muted(int muted) { __atomic_store_n(&s_muted, !!muted, __ATOMIC_RELAXED); }
int voice_audio_muted(void) { return __atomic_load_n(&s_muted, __ATOMIC_RELAXED); }
static int bg_mic_allowed=1;
void voice_audio_bg_mic_allowed(int allowed){bg_mic_allowed=!!allowed;}
int voice_audio_mic_available(void){return s_run&&s_mic>=0&&s_enc&&s_tx_thread>=0;}

static int tx_send(const uint8_t *payload, int len, uint16_t *seq, uint32_t *ts, uint32_t *ctr)
{
    uint8_t hdr[12], pkt[1400];
#if VOICE_DAVE_ENABLE
    // Fail closed: never send speech before a DAVE media key is ready.
    uint8_t wrapped[1400];
    if (!s_dave_hooks || !s_dave_hooks->my_key || !s_dave_hooks->revision) return -1;
    unsigned revision=s_dave_hooks->revision();if(!revision)return -1;
    uint8_t gen=(uint8_t)(s_tx_nonce>>24);
    if(!s_tx_key_ok||s_tx_key_gen!=(int)gen||s_tx_key_revision!=revision){s_tx_key_ok=s_dave_hooks->my_key(gen,s_tx_key);s_tx_key_gen=gen;s_tx_key_revision=revision;}
    if(!s_tx_key_ok||s_tx_nonce==UINT32_MAX||s_dave_hooks->revision()!=revision)return -1;
    int wl = dave_frame_encrypt(s_tx_key, s_tx_nonce, payload, (size_t)len, wrapped, sizeof wrapped);
    if (wl <= 0) return -1;
    payload = wrapped; len = wl; s_tx_nonce++;
#endif
    voice_rtp_build(hdr, *seq, *ts, s_ssrc);
    int pn = voice_packet_seal(s_mode_id, s_key, hdr, 12, *ctr, payload, (size_t)len, pkt, sizeof pkt);
    if(pn<=0)return -1;
    int sent=(int)send(s_udp,pkt,(size_t)pn,0);
    // Never reuse an AEAD counter, including after a failed UDP send.
    *seq=(uint16_t)(*seq+1);(*ctr)++;
    return sent==pn?0:-2;
}

static int tx_worker(SceSize sz,void *p){
    (void)sz;(void)p;
    int16_t in16[VA_MIC_GRAIN],acc[VA_MIC_FRAME*3];int accn=0;
    uint8_t opus[1024];uint16_t seq=0;uint32_t ts=0,ctr=1;
    int speaking=0,quiet=0,prev_in=0,prev_hp=0,was_muted=1;
    int noise_floor=100,atten=256;
#if VD_HAVE_AEC
    SpeexEchoState *aec=NULL;int aec_failed=0;
#endif
    unsigned sent=0,errors=0,clips=0,captured=0,send_fail=0,key_wait=0;unsigned last_log=audio_ms();
    while(s_run){
        if(s_mic<0||!s_enc){sceKernelDelayThread(20000);continue;}
        if(voice_audio_muted()||voice_audio_ptt_blocked()
#ifdef TPC_SHELL_VOICE
           ||sceAudioInGetStatus(SCE_AUDIO_IN_GETSTATUS_MUTE)!=0
#endif
        ){
#if VD_HAVE_AEC
            aec_discard();if(!was_muted&&aec)speex_echo_state_reset(aec);
#endif
            if(!was_muted){if(speaking&&s_on_speaking)s_on_speaking(0);speaking=quiet=accn=0;prev_in=prev_hp=0;opus_encoder_ctl(s_enc,OPUS_RESET_STATE);was_muted=1;}
            __atomic_store_n(&s_local_until,0,__ATOMIC_RELEASE);ts+=768;sceKernelDelayThread(16000);continue;
        }
        was_muted=0;
        if(sceAudioInInput(s_mic,in16)<0){errors++;sceKernelDelayThread(16000);ts+=768;continue;}
        int gain=__atomic_load_n(&g_settings.mic_gain,__ATOMIC_RELAXED);
        for(int i=0;i<VA_MIC_GRAIN;i++){
            int raw=in16[i],hp=raw-prev_in+(prev_hp*31)/32;prev_in=raw;prev_hp=hp;
            int v=hp*gain/100;if(v>30000||v< -30000)clips++;
            if(v>24000)v=24000+(v-24000)/4;else if(v< -24000)v= -24000+(v+24000)/4;
            acc[accn++]=gain_sample(v,100);
        }
        while(accn>=VA_MIC_FRAME&&s_run){
#if VD_HAVE_AEC
            if(__atomic_load_n(&g_settings.echo_cancel,__ATOMIC_RELAXED)){
                if(!aec&&!aec_failed){aec=speex_echo_state_init(VA_MIC_FRAME,VA_MIC_FRAME*5);if(aec){int rate=16000;speex_echo_ctl(aec,SPEEX_ECHO_SET_SAMPLING_RATE,&rate);aec_discard();}else{aec_failed=1;console_logf("[voice] AEC allocation failed");}}
                if(aec)aec_process(aec,acc);
            }else{if(aec){speex_echo_state_destroy(aec);aec=NULL;}aec_failed=0;aec_discard();}
#endif
            int64_t energy=0;for(int i=0;i<VA_MIC_FRAME;i++){int v=acc[i];energy+=(int64_t)v*v;}
            int ms=(int)(energy/VA_MIC_FRAME);int sensitivity=__atomic_load_n(&g_settings.mic_sensitivity,__ATOMIC_RELAXED);if(sensitivity<0)sensitivity=0;if(sensitivity>100)sensitivity=100;
            int threshold=20+(100-sensitivity)*2;int active=ms>threshold*threshold;captured++;
            // Optional fixed-point adaptive soft gate, no FFT/model or extra buffers.
            if(__atomic_load_n(&g_settings.noise_reduction,__ATOMIC_RELAXED)){
                if(!active||ms<noise_floor*2)noise_floor=(noise_floor*31+ms)/32;
                if(noise_floor<100)noise_floor=100;if(noise_floor>250000)noise_floor=250000;
                int target=(ms<noise_floor*3&&!active)?80:256;
                for(int i=0;i<VA_MIC_FRAME;i++){atten+=(target-atten)/16;if(atten!=target&&(target-atten)<16&&(target-atten)>-16)atten=target;acc[i]=(int16_t)(acc[i]*atten/256);}
            }else atten=256;
            if(active){activity_mark(&s_local_until);quiet=0;if(!speaking){speaking=1;if(s_on_speaking)s_on_speaking(1);}}
            else if(speaking&&++quiet>=25){speaking=0;if(s_on_speaking)s_on_speaking(0);}
            // Do not discard quiet speech before the Opus encoder. Mute still
            // prevents all capture transmission, and DAVE still fails closed.
            if(!voice_audio_muted()&&!voice_audio_ptt_blocked()){
                int n=opus_encode(s_enc,acc,VA_MIC_FRAME,opus,sizeof opus);
                if(n>0){int rc=tx_send(opus,n,&seq,&ts,&ctr);if(rc==0)sent++;else if(rc==-2)send_fail++;else key_wait++;}else errors++;
            }
            ts+=VA_FRAME_SAMPLES;
            memmove(acc,acc+VA_MIC_FRAME,(accn-VA_MIC_FRAME)*sizeof acc[0]);accn-=VA_MIC_FRAME;
        }
        unsigned now=audio_ms();if(now-last_log>=5000){console_logf("[voice-tx] captured=%u sent=%u errors=%u clipped=%u udp_fail=%u media_not_ready=%u",captured,sent,errors,clips,send_fail,key_wait);last_log=now;}
    }
    #if VD_HAVE_AEC
    if(aec)speex_echo_state_destroy(aec);
    #endif
    __atomic_store_n(&s_local_until,0,__ATOMIC_RELEASE);if(speaking&&s_on_speaking)s_on_speaking(0);
    return 0;
}

int voice_audio_start(int udp_fd, unsigned ssrc, const unsigned char secret_key[32],
                      const char *mode, void (*on_speaking)(int on))
{
    if (udp_fd < 0) return -1;
    s_udp = udp_fd;
    s_ssrc = ssrc;
    memcpy(s_key, secret_key, 32);
    s_mode_id = voice_crypto_mode_id(mode);
    s_on_speaking = on_speaking;
    memset(s_spk,0,sizeof s_spk);activity_clear();
#if VOICE_DAVE_ENABLE
    memset(s_rxkey, 0, sizeof s_rxkey);
    s_tx_nonce = 0; s_tx_key_gen = -1; s_tx_key_ok = 0;s_tx_key_revision=0;
#endif

    // Non-blocking so RX recv never holds net_lock across a wait.
    // Vita sockets use SO_NBIO rather than the POSIX file-descriptor fcntl.
    int one=1;
#if defined(SO_NONBLOCK)
    int nb=setsockopt(s_udp,SOL_SOCKET,SO_NONBLOCK,&one,sizeof one);
#elif defined(SO_NBIO)
    int nb=setsockopt(s_udp,SOL_SOCKET,SO_NBIO,&one,sizeof one);
#else
    int nb=setsockopt(s_udp,SOL_SOCKET,SCE_NET_SO_NBIO,&one,sizeof one);
#endif
    if(nb<0){int fl=fcntl(s_udp,F_GETFL,0);if(fl>=0)nb=fcntl(s_udp,F_SETFL,fl|O_NONBLOCK);}
    console_logf("[voice] UDP nonblocking result=%d",nb);
    if(nb<0){console_logf("[voice] UDP setup failed before audio port");return -1;}

    s_aport=sceAudioOutOpenPort(VA_RX_PROFILE,VA_FRAME_SAMPLES,VA_RX_RATE,SCE_AUDIO_OUT_MODE_MONO);
    if (s_aport < 0) {console_logf("[voice] audio out open failed 0x%08x", (unsigned)s_aport);return -1;}
    int actual_len=sceAudioOutGetConfig(s_aport,SCE_AUDIO_OUT_CONFIG_TYPE_LEN),actual_rate=sceAudioOutGetConfig(s_aport,SCE_AUDIO_OUT_CONFIG_TYPE_FREQ),actual_mode=sceAudioOutGetConfig(s_aport,SCE_AUDIO_OUT_CONFIG_TYPE_MODE);
    console_logf("[voice-rx] PCM config len=%d rate=%d mode=%d (expected 960/48000/mono)",actual_len,actual_rate,actual_mode);
    if(actual_len!=VA_FRAME_SAMPLES||actual_rate!=VA_RX_RATE||actual_mode!=SCE_AUDIO_OUT_MODE_MONO){console_logf("[voice-rx] mismatched hardware format");sceAudioOutReleasePort(s_aport);s_aport=-1;return -1;}
    int vol[2]={SCE_AUDIO_VOLUME_0DB,SCE_AUDIO_VOLUME_0DB};
    int vr=sceAudioOutSetVolume(s_aport,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);
    console_logf("[voice] output volume result=%d",vr);s_played=0;__atomic_store_n(&s_decoded,0,__ATOMIC_RELAXED);voice_audio_set_muted(1);

    #if VD_HAVE_AEC
    aec_read=aec_write=0;
    #endif
    s_run = 1;
    s_rx_thread = sceKernelCreateThread("cl_voice_rx", rx_worker, 0x40, 0x10000, 0,
                                        VA_RX_AFFINITY, NULL);
    if (s_rx_thread < 0) { voice_audio_stop(); return -1; }
    if(sceKernelStartThread(s_rx_thread,0,NULL)<0){sceKernelDeleteThread(s_rx_thread);s_rx_thread=-1;voice_audio_stop();return -1;}

    // TX: Opus encoder (mono 48k) + mic (VOICE port, 16kHz mono).
    if(!bg_mic_allowed){console_logf("[bg-real] receive only; microphone not opened");return 0;}
    int eerr = 0;
    s_enc = opus_encoder_create(16000,1,OPUS_APPLICATION_VOIP,&eerr);
    if (s_enc) {
        opus_encoder_ctl(s_enc, OPUS_SET_BITRATE(24000));
        opus_encoder_ctl(s_enc, OPUS_SET_INBAND_FEC(1));
        opus_encoder_ctl(s_enc, OPUS_SET_PACKET_LOSS_PERC(10));
        opus_encoder_ctl(s_enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
        opus_encoder_ctl(s_enc, OPUS_SET_COMPLEXITY(VA_COMPLEXITY));
        opus_encoder_ctl(s_enc, OPUS_SET_DTX(1));
    } else console_logf("[voice] opus encoder create failed %d", eerr);
    int route_rc=settings_apply_mic_source();
    console_logf("[voice-tx] mic source=%d route_rc=%d",g_settings.mic_source,route_rc);
    s_mic = sceAudioInOpenPort(SCE_AUDIO_IN_PORT_TYPE_VOICE, VA_MIC_GRAIN, 16000,
                               SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO);
    if (s_mic < 0) console_logf("[voice] mic open failed 0x%08x", (unsigned)s_mic);
    s_tx_thread = sceKernelCreateThread("cl_voice_tx",tx_worker,0x40,0x10000,0,VA_TX_AFFINITY,NULL);
    if (s_tx_thread >= 0 && sceKernelStartThread(s_tx_thread,0,NULL)<0){sceKernelDeleteThread(s_tx_thread);s_tx_thread=-1;}
    console_logf("[voice] audio start out=%d mic=%d encoder=%d tx=%d",s_aport,s_mic,s_enc!=NULL,s_tx_thread>=0);

    console_dbgf("[voice] audio started (mode=%d out=%d mic=%d)", s_mode_id, s_aport, s_mic);
    return 0;
}

void voice_audio_stop(void)
{
    voice_audio_set_muted(1);
    s_run = 0;activity_clear();voice_audio_ptt_set(0);
    if (s_tx_thread >= 0) {
        sceKernelWaitThreadEnd(s_tx_thread, NULL, NULL);
        sceKernelDeleteThread(s_tx_thread);
        s_tx_thread = -1;
    }
    if (s_rx_thread >= 0) {
        sceKernelWaitThreadEnd(s_rx_thread, NULL, NULL);
        sceKernelDeleteThread(s_rx_thread);
        s_rx_thread = -1;
    }
    if (s_mic >= 0) { sceAudioInReleasePort(s_mic); s_mic = -1; }
    if (s_enc) { opus_encoder_destroy(s_enc); s_enc = NULL; }
    for (int i = 0; i < VA_MAX_SPEAKERS; i++)
        if (s_spk[i].dec) { opus_decoder_destroy(s_spk[i].dec); s_spk[i].dec = NULL; }
    if (s_aport >= 0) {
        sceAudioOutReleasePort(s_aport);s_aport=-1;s_played=0;
    }
    s_udp = -1;
}

void voice_audio_cue(int enter){sounds_play(enter?SOUND_JOIN:SOUND_LEAVE);}

static volatile int s_test_run,s_test_level;
static SceUID s_test_thread=-1;
int voice_mic_test_active(void){return __atomic_load_n(&s_test_run,__ATOMIC_ACQUIRE);}
int voice_mic_test_level(void){return __atomic_load_n(&s_test_level,__ATOMIC_RELAXED);}
static int mic_test_worker(SceSize sz,void *arg){
    (void)sz;(void)arg;
    settings_apply_mic_source();
    int mic=sceAudioInOpenPort(SCE_AUDIO_IN_PORT_TYPE_VOICE,256,16000,SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO),out=-1;
    if(mic>=0)out=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,768,48000,SCE_AUDIO_OUT_MODE_STEREO);
    if(mic>=0&&out>=0){
        int vol[2]={SCE_AUDIO_VOLUME_0DB,SCE_AUDIO_VOLUME_0DB};
        sceAudioOutSetVolume(out,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);
        int16_t in[256],pcm[1536];
        while(voice_mic_test_active()){
            if(sceAudioInInput(mic,in)<0)break;
            int peak=0,ig=__atomic_load_n(&g_settings.mic_gain,__ATOMIC_RELAXED),og=__atomic_load_n(&g_settings.output_gain,__ATOMIC_RELAXED);
            for(int i=0;i<256;i++){int v=gain_sample(in[i],ig),a=v<0?-v:v;if(a>peak)peak=a;
                int16_t sample=output_sample(v,og);for(int j=0;j<6;j++)pcm[i*6+j]=sample;}
            __atomic_store_n(&s_test_level,peak*100/32768,__ATOMIC_RELAXED);
            if(sceAudioOutOutput(out,pcm)<0)break;
        }
    }else console_logf("[mic-test] open failed mic=%d out=%d",mic,out);
    if(out>=0)sceAudioOutReleasePort(out);if(mic>=0)sceAudioInReleasePort(mic);
    __atomic_store_n(&s_test_level,0,__ATOMIC_RELAXED);__atomic_store_n(&s_test_run,0,__ATOMIC_RELEASE);return 0;
}
void voice_mic_test_stop(void){
    __atomic_store_n(&s_test_run,0,__ATOMIC_RELEASE);
    if(s_test_thread>=0){sceKernelWaitThreadEnd(s_test_thread,NULL,NULL);sceKernelDeleteThread(s_test_thread);s_test_thread=-1;}
}
int voice_mic_test_start(void){
    if(s_run)return -1;voice_mic_test_stop();
    s_test_thread=sceKernelCreateThread("cl_mic_test",mic_test_worker,0x40,0x10000,0,SCE_KERNEL_CPU_MASK_USER_2,NULL);
    if(s_test_thread<0)return -1;__atomic_store_n(&s_test_run,1,__ATOMIC_RELEASE);
    if(sceKernelStartThread(s_test_thread,0,NULL)<0){__atomic_store_n(&s_test_run,0,__ATOMIC_RELEASE);sceKernelDeleteThread(s_test_thread);s_test_thread=-1;return -1;}return 0;
}
