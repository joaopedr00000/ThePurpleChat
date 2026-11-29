#include "voice/voice.h"
#include "voice/voice_audio.h"
#include "media/sounds.h"
#include "model/store.h"
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>
static char cid[24],incoming[24];static int mute=1,deaf,volume[5]={100,100,100,100,100},test,ptt;static unsigned long long started;
static const char *peers[]={"900000000000000001","900000000000000002","900000000000000003","900000000000000004","900000000000000005"};
static unsigned long long ms(void){return sceKernelGetProcessTimeWide()/1000ull;}
static int idx(const char *id){for(int i=0;i<5;i++)if(!strcmp(peers[i],id))return i;return 0;}
static int private_call;
static int join(const char *c,int priv){snprintf(cid,sizeof cid,"%s",c);incoming[0]=0;sounds_ring(0);mute=1;deaf=0;private_call=priv;started=ms();sounds_play(priv?SOUND_RINGBACK:SOUND_JOIN);return 0;}
int voice_join(const char*g,const char*c,const char*t,const char*ca){return join(c,0);}
int voice_join_private(const char*c,const char*t,const char*ca){return join(c,1);}
int voice_accept(const char*c,const char*t,const char*ca){char tmp[24];snprintf(tmp,sizeof tmp,"%s",c);return join(tmp,0);}
void voice_leave(void){cid[0]=0;incoming[0]=0;sounds_ring(0);mute=1;deaf=0;sounds_play(SOUND_LEAVE);}
int voice_active(void){return cid[0]!=0;}
int voice_outgoing_waiting(void){return voice_active()&&private_call&&ms()-started<2400;}
int voice_connected(void){return voice_active()&&!voice_outgoing_waiting();}
int voice_media_ready(void){return voice_connected();}
const char *voice_channel_id(void){return cid;}
const char *voice_status(void){return voice_outgoing_waiting()?"Ringing (demo)":voice_connected()?"Connected (simulated)":"Offline";}
int voice_peers(const char*c,voice_peer*out,int max){
 if(!c||!c[0])return 0;int n=0,active=voice_active()&&!strcmp(c,cid);if(!active&&!strcmp(c,"900000000000002007"))active=1;if(!active)return 0;
 int self=idx(store_me_id());for(int i=0;i<4&&n<max;i++){int p=i;if(p==self&&!voice_active())continue;
 memset(&out[n],0,sizeof out[n]);snprintf(out[n].id,24,"%s",peers[p]);snprintf(out[n].channel,24,"%s",c);out[n].muted=p==self?mute:p==3;out[n].deafened=p==self?deaf:0;n++;if(private_call&&n==2)break;}return n;
}
int voice_peer_speaking(const char*id){int i=idx(id);return voice_connected()&&i!=idx(store_me_id())&&i==1+(int)(ms()/1500%2);}
int voice_peer_volume(const char*id){return volume[idx(id)];}
void voice_peer_set_volume(const char*id,int gain){volume[idx(id)]=gain;}
int voice_ssrc_volume(unsigned ssrc){return 100;}
int voice_ping_ms(void){return voice_connected()?42:0;}
void voice_peer_update(const char*i,const char*c,int s,int v,int m,int d){}
void voice_incoming_update(const char*c,int r){snprintf(incoming,sizeof incoming,"%s",r&&c?c:"");sounds_ring(incoming[0]!=0);}
void voice_call_ring_update(const char*c,int r,int e){voice_incoming_update(c,r&&!e);}
int voice_incoming(char*c){if(incoming[0]){snprintf(c,24,"%s",incoming);return 1;}return 0;}
void voice_set_muted(int m){mute=!!m;sounds_play(mute?SOUND_MUTE:SOUND_UNMUTE);}
void voice_set_deafened(int d){deaf=!!d;if(deaf)mute=1;}
int voice_deafened(void){return deaf;}
void voice_on_state(const char*c,const char*s,const char*u){}
void voice_on_server(const char*t,const char*e,const char*s,const char*g,const char*c){}
int voice_audio_selftest(void){return 0;}
int voice_audio_start(int f,unsigned s,const unsigned char k[32],const char*m,void(*cb)(int)){return -1;}
void voice_audio_stop(void){mute=1;}
void voice_audio_set_muted(int m){mute=!!m;}
int voice_audio_muted(void){return mute;}
void voice_audio_ptt_set(int h){ptt=h;}
int voice_audio_ptt_blocked(void){return 0;}
void voice_audio_set_deafened(int d){voice_set_deafened(d);}
int voice_audio_deafened(void){return deaf;}
int voice_audio_mic_available(void){return 1;}
unsigned voice_audio_received(void){return voice_connected()?42:0;}
int voice_audio_local_speaking(void){return voice_connected()&&!mute&&ptt;}
int voice_audio_remote_speaking(unsigned s){return 0;}
void voice_audio_cue(int enter){sounds_play(enter?SOUND_JOIN:SOUND_LEAVE);}
int voice_mic_test_start(void){test=1;return 0;}
void voice_mic_test_stop(void){test=0;}
int voice_mic_test_active(void){return test;}
int voice_mic_test_level(void){return test?20+(int)(ms()/100%70):0;}
#if VOICE_DAVE_ENABLE
void voice_audio_set_dave(const voice_dave_hooks*h){}
#endif
