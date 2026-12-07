/* SPDX-License-Identifier: MIT -- real voice-only background service, experimental. */
#include "bg_lab4/protocol.h"
#include "bg_lab4/native_memory.h"
#include "model/settings.h"
#include "model/store.h"
#include "auth/tokenstore.h"
#include "api/discord.h"
#include "gateway/gateway.h"
#include "voice/voice.h"
#include "voice/voice_audio.h"
#include "net_common.h"
#include "tls/ca_bundle.h"
#include "console.h"
#include <psp2/appmgr.h>
#include <psp2/kernel/processmgr.h>
#include <mbedtls/platform_util.h>
#include <stdio.h>
#ifdef TPC_NATIVE_LAB
#include "bg_lab4/native_notification.h"
#endif
#ifdef TPC_NATIVE_LAB
#define BG_HEAP_KIB 7168u
static unsigned probe_frames,probe_errors,probe_mode,probe_peak,probe_replays,probe_reopen;
static int probe_adopt=-1,probe_rest=-1;
static void native_heartbeat(uint64_t now){
 SceAppMgrBudgetInfo b={0};b.size=sizeof b;int rc=sceAppMgrGetBudgetInfo(&b);
 char line[320];int n=snprintf(line,sizeof line,"time_us=%llu rc=%d total_kib=%u free_kib=%u mode=%u frames=%u errors=%u peak=%u replays=%u adopt=%d rest=%d reopen=%u e2ee=%d decoded=%u\n",(unsigned long long)now,rc,b.total_user_rw_mem/1024,b.free_user_rw/1024,__atomic_load_n(&probe_mode,__ATOMIC_RELAXED),__atomic_load_n(&probe_frames,__ATOMIC_RELAXED),__atomic_load_n(&probe_errors,__ATOMIC_RELAXED),__atomic_load_n(&probe_peak,__ATOMIC_RELAXED),__atomic_load_n(&probe_replays,__ATOMIC_RELAXED),__atomic_load_n(&probe_adopt,__ATOMIC_RELAXED),__atomic_load_n(&probe_rest,__ATOMIC_RELAXED),__atomic_load_n(&probe_reopen,__ATOMIC_RELAXED),voice_e2ee_state(),voice_audio_received());
 if(n>0&&n<(int)sizeof line){
  /* Match the working session logger's permissions. Persist a snapshot by
   * the same TRUNC path used by the active marker, even if append fails. */
  int latest=bg4_write(BG4_DIR "/heartbeat-last.txt",line,n);
  SceUID f=sceIoOpen(BG4_DIR "/heartbeat.txt",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
  int wr=-1,sync=-1,cl=-1;
  if(f>=0){wr=sceIoWrite(f,line,n);if(wr==n)sync=sceIoSyncByFd(f,0);cl=sceIoClose(f);}
  if(f<0||wr!=n||sync<0||cl<0||!latest)console_logf("[native] heartbeat io open=%08x write=%08x sync=%08x close=%08x snapshot=%d",(unsigned)f,(unsigned)wr,(unsigned)sync,(unsigned)cl,latest);
  /* Always retain the silent lifecycle trace in the working session log. */
  if(__atomic_load_n(&probe_mode,__ATOMIC_RELAXED)==BG4_LIFE_PROBE)console_logf("[native-life] time_us=%llu total_kib=%u free_kib=%u budget_rc=%d",(unsigned long long)now,b.total_user_rw_mem/1024,b.free_user_rw/1024,rc);
 }
}
#else
#define BG_HEAP_KIB 16384u
#endif
unsigned int _newlib_heap_size_user=BG_HEAP_KIB*1024;
static unsigned monitor_run;
static int monitor_worker(SceSize args,void *arg){
 (void)args;(void)arg;uint64_t power_next=0;
#ifdef TPC_NATIVE_LAB
 uint64_t hb_next=0;
#endif
 while(__atomic_load_n(&monitor_run,__ATOMIC_ACQUIRE)){
  uint64_t now=(uint64_t)sceKernelGetSystemTimeWide();
  if(bg4_stopping())voice_audio_set_muted(1);
  #ifndef TPC_SHELL_VOICE
  else if(voice_active()&&now>=power_next){int pr=sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);if(pr<0&&power_next==0)console_logf("[bg4] power tick rc=%d",pr);power_next=now+10000000ULL;}
  #else
  (void)power_next;
  #endif
  bg4_write(BG4_ACTIVE,&now,sizeof now);
#ifdef TPC_NATIVE_LAB
  if(now>=hb_next){native_heartbeat(now);hb_next=now+1000000ULL;}
#endif
  console_pump();
  sceKernelDelayThread(500000);
 }
 return 0;
}
#ifdef TPC_NATIVE_LAB
#define BG4_MAX_US 300000000ULL
static int16_t probe_pcm[2][PROBE_GRAIN] __attribute__((aligned(64)));
static int offline_probe(uint64_t deadline,unsigned mode){
 int type=mode==BG4_MAIN_PROBE?SCE_AUDIO_OUT_PORT_TYPE_MAIN:mode==BG4_BGM_PROBE?SCE_AUDIO_OUT_PORT_TYPE_BGM:SCE_AUDIO_OUT_PORT_TYPE_VOICE;
 SceUID fd=probe_open_sample();
 console_logf("[native-probe] message.pcm open=%08x mode=%u",(unsigned)fd,mode);
 if(fd<0)return 0;
 int port=sceAudioOutOpenPort(type,PROBE_GRAIN,48000,SCE_AUDIO_OUT_MODE_MONO);
 console_logf("[native-probe] route=%d open=%08x",type,(unsigned)port);
 if(port<0){sceIoClose(fd);return 0;}
 int vol=probe_set_volume(port);
 int len=sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_LEN),rate=sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_FREQ),format=sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_MODE);
 console_logf("[native-probe] volume_rc=%08x len=%d rate=%d mode=%d adopt=%d",(unsigned)vol,len,rate,format,sceAudioOutGetAdopt(type));
 unsigned frames=0,errors=0,peak=0,replays=0,bank=0;uint64_t next_log=0,next_play=0,reopen_at=sceKernelGetSystemTimeWide()+20000000ULL;int ready=0,reopened=0;
 if(vol<0||len!=PROBE_GRAIN||rate!=48000||format!=SCE_AUDIO_OUT_MODE_MONO)goto done;
 while(!bg4_stopping()&&sceKernelGetSystemTimeWide()<deadline){
  uint64_t now=sceKernelGetSystemTimeWide();
  if(!reopened&&now>=reopen_at){
   reopened=1;__atomic_store_n(&probe_reopen,1,__ATOMIC_RELAXED);
   console_logf("[native-probe] timed reopen before route=%d adopt=%d rest=%d frames=%u",type,sceAudioOutGetAdopt(type),sceAudioOutGetRestSample(port),frames);
   int released=sceAudioOutReleasePort(port);console_logf("[native-probe] timed release rc=%08x",(unsigned)released);if(released<0){errors++;break;}port=-1;
   port=sceAudioOutOpenPort(type,PROBE_GRAIN,48000,SCE_AUDIO_OUT_MODE_MONO);
   console_logf("[native-probe] timed reopen rc=%08x",(unsigned)port);if(port<0){errors++;break;}
   if(probe_set_volume(port)<0||sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_LEN)!=PROBE_GRAIN||sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_FREQ)!=48000||sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_MODE)!=SCE_AUDIO_OUT_MODE_MONO){errors++;break;}
   if(fd>=0)sceIoClose(fd);fd=probe_open_sample();if(fd<0){errors++;break;}next_play=0;
   console_logf("[native-probe] timed reopen adopt=%d",sceAudioOutGetAdopt(type));__atomic_store_n(&probe_reopen,2,__ATOMIC_RELAXED);
  }
  int16_t *pcm=probe_pcm[bank++&1];memset(pcm,0,PROBE_BYTES);
  if(now>=next_play){
   if(fd<0){fd=probe_open_sample();if(fd<0){errors++;break;}}
   int n=probe_read_frame(fd,pcm,&peak);
   if(n<0){errors++;break;}
   if(n==0){sceIoClose(fd);fd=-1;replays++;next_play=now+1500000ULL;}
  }
  int rc=sceAudioOutOutput(port,pcm);
  if(rc<0){errors++;console_logf("[native-probe] output failed rc=%08x",(unsigned)rc);break;}
  frames++;
  __atomic_store_n(&probe_frames,frames,__ATOMIC_RELAXED);__atomic_store_n(&probe_errors,errors,__ATOMIC_RELAXED);__atomic_store_n(&probe_peak,peak,__ATOMIC_RELAXED);__atomic_store_n(&probe_replays,replays,__ATOMIC_RELAXED);
  /* Acknowledgement only after nonzero PCM was submitted. */
  if(!ready&&peak){const unsigned char mark=1;ready=bg4_write(BG4_READY,&mark,1);}
  if(now>=next_log){__atomic_store_n(&probe_adopt,sceAudioOutGetAdopt(type),__ATOMIC_RELAXED);__atomic_store_n(&probe_rest,sceAudioOutGetRestSample(port),__ATOMIC_RELAXED);SceAppMgrBudgetInfo b={0};b.size=sizeof b;int br=sceAppMgrGetBudgetInfo(&b);console_logf("[native-probe] route=%d frames=%u errors=%u peak=%u replays=%u adopt=%d budget_rc=%d free_kib=%u",type,frames,errors,peak,replays,sceAudioOutGetAdopt(type),br,b.free_user_rw/1024);next_log=now+1000000ULL;}
 }
done:
 if(fd>=0)sceIoClose(fd);if(port>=0)sceAudioOutReleasePort(port);
 console_logf("[native-probe] END route=%d frames=%u errors=%u peak=%u replays=%u",type,frames,errors,peak,replays);return ready&&errors==0;
}
#endif
#ifndef BG4_MAX_US
#define BG4_MAX_US 3600000000ULL
#endif
static int wait_gateway(uint64_t deadline){
 while((uint64_t)sceKernelGetSystemTimeWide()<deadline&&!bg4_stopping()&&!gateway_auth_failed()){
  if(!strcmp(gateway_status(),"Connected"))return 1;
  sceKernelDelayThread(100000);
 }return 0;
}
int main(void){
 bg4_request req={0};char token[128]={0},ca[256]={0};int net=0,gw=0,joined=0,ever_ready=0;SceUID monitor=-1;
 uint64_t start=sceKernelGetSystemTimeWide(),deadline=start+BG4_MAX_US;
 sceIoMkdir(BG4_DIR,0777);const char entry[]="TPC integrated voice service entered\n";bg4_write(BG4_ENTRY_LOG,entry,sizeof entry-1);console_init(NULL);
 SceAppMgrBudgetInfo budget={0};budget.size=sizeof budget;int brc=sceAppMgrGetBudgetInfo(&budget);
 console_logf("[bg-real] START budget_rc=%d total_kib=%u free_kib=%u heap_kib=%u",brc,budget.total_user_rw_mem/1024,budget.free_user_rw/1024,BG_HEAP_KIB);
 if(!bg4_read(BG4_REQUEST,&req,sizeof req)){console_logf("[bg4] no request");goto end;}
 if(sceIoRemove(BG4_REQUEST)<0||req.magic!=BG4_MAGIC||(req.mic>2&&req.mic!=BG4_MAIN_PROBE&&req.mic!=BG4_BGM_PROBE&&req.mic!=BG4_LIFE_PROBE)||req.ptt>1||req.deaf>1||start<req.issued||start-req.issued>30000000ULL||(req.mic<BG4_SIM_MODE&&(!bg4_id(req.guild,1)||!bg4_id(req.channel,0)||!bg4_id(req.account,0)))||bg4_stopping()){console_logf("[bg4] invalid or expired request");goto end;}
 if(!bg4_write(BG4_ACTIVE,&start,sizeof start))goto end;
 const unsigned char mark=1;
#ifdef TPC_NATIVE_LAB
 sceIoRemove(BG4_DIR "/heartbeat.txt");sceIoRemove(BG4_DIR "/heartbeat-last.txt");__atomic_store_n(&probe_mode,req.mic,__ATOMIC_RELAXED);
 if(brc<0||budget.total_user_rw_mem>16u*1024*1024){console_logf("[native] budget not verified or exceeds 16 MiB; aborting");goto end;}
#endif
 __atomic_store_n(&monitor_run,1,__ATOMIC_RELEASE);
 monitor=sceKernelCreateThread("bg_real_monitor",monitor_worker,0x70,0x10000,0,0,NULL);
 if(monitor<0)goto end;
 if(sceKernelStartThread(monitor,0,NULL)<0){sceKernelDeleteThread(monitor);monitor=-1;goto end;}
 #ifdef TPC_NATIVE_LAB
 if(req.mic==BG4_LIFE_PROBE){
   console_logf("[native-life] no audio, network or mic; lifecycle control");ever_ready=bg4_write(BG4_READY,&mark,1);
   while(ever_ready&&!bg4_stopping()&&sceKernelGetSystemTimeWide()<deadline)sceKernelDelayThread(250000);
   goto end;
 }
 if(req.mic>=BG4_SIM_MODE){ever_ready=offline_probe(deadline,req.mic);goto end;}
 #else
 if(req.mic>1)goto end;
 #endif
 bg4_write(BG4_READY,&mark,1);
 native_memory("before vault");
 settings_load();
 #ifdef TPC_SHELL_VOICE
 extern int tpc_bg_take_auth(uint64_t issued,char *out);
 if(!tpc_bg_take_auth(req.issued,token)){console_logf("[bg4] RAM authorization unavailable");goto end;}
 #else
 if(tokenstore_protection()!=TOKENSTORE_AUTOMATIC||!tokenstore_open(NULL,false)||!tokenstore_load(token,sizeof token)){console_logf("[bg4] legacy service requires automatic vault");goto end;}
 tokenstore_lock();
 #endif
 native_memory("after vault");
 g_settings.push_to_talk=!!req.ptt;voice_audio_ptt_set(0);
 int use_mic=req.mic&&!req.ptt&&!req.deaf;
 voice_audio_bg_mic_allowed(use_mic);
 console_logf("[bg-real] session accepted; mic=%d ptt=%u deaf=%u",use_mic,req.ptt,req.deaf);
 store_init();if(!store_bg_initialized()){console_logf("[bg4] store allocation failed");goto end;}
 native_memory("after store");
 net_app_path(ca,sizeof ca,"data/cacert.pem");ca_bundle_init(ca);
 if(!ca_bundle_get()||net_init()!=0){console_logf("[bg4] network/CA init failed");goto end;}net=1;
 native_memory("after network and CA");
 if(!net_wait_for_connection(10000)||bg4_stopping())goto end;
 discord_user me={0};int rc=discord_get_me(token,ca,&me);
 console_logf("[bg4] identity HTTP=%d",rc);if(rc!=200||strcmp(me.id,req.account)){console_logf("[bg-real] identity mismatch or failure");goto end;}
 store_lock();store_set_me(me.username,me.global_name,me.id,me.avatar);store_unlock();
 if(gateway_start(token,ca)!=0)goto end;
 gw=1;
 native_memory("gateway thread started");
 if(!wait_gateway((uint64_t)sceKernelGetSystemTimeWide()+30000000ULL)){console_logf("[bg-real] gateway timeout");goto end;}
 native_memory("gateway connected");
 if(bg4_stopping())goto end;
 if(voice_join(req.guild,req.channel,token,ca)!=0){console_logf("[bg4] voice join refused");goto end;}joined=1;
 if(req.deaf)voice_set_deafened(1);
 if(!voice_peer_audio_restore(req.peers,req.peer_count)){console_logf("[bg4] invalid peer audio preferences");goto end;}
 mbedtls_platform_zeroize(token,sizeof token);
 int was_ready=0;uint64_t last=0,join_deadline=(uint64_t)sceKernelGetSystemTimeWide()+35000000ULL;
 while((uint64_t)sceKernelGetSystemTimeWide()<deadline&&!bg4_stopping()&&voice_session_running()&&!gateway_auth_failed()){
  uint64_t now=sceKernelGetSystemTimeWide();int ready=voice_media_ready();
  if(!ever_ready&&now>=join_deadline){console_logf("[bg-real] media handshake timeout");break;}
  if(ready&&!was_ready){
   native_memory("encrypted media ready");
   console_logf("[bg-real] media ready mic_requested=%d",req.mic);
   if(!ever_ready){
    if(use_mic&&!voice_audio_mic_available()){console_logf("[bg-real] microphone unavailable; continuing muted");use_mic=0;}
    if(bg4_stopping())break;
    if(use_mic)voice_set_muted(0);
    ever_ready=1;bg4_write(BG4_MEDIA,&mark,1);
   }
  }else if(!ready&&was_ready){sceIoRemove(BG4_MEDIA);voice_set_muted(1);console_logf("[bg-real] media disconnected; staying muted");}
  if(ready&&!was_ready&&ever_ready&&!bg4_exists(BG4_MEDIA))bg4_write(BG4_MEDIA,&mark,1);
  was_ready=ready;
  if(now-last>=1000000ULL){
   last=now;
   #ifdef TPC_NATIVE_LAB
   SceAppMgrBudgetInfo b={0};b.size=sizeof b;int br=sceAppMgrGetBudgetInfo(&b);console_logf("[native] budget_rc=%d total_kib=%u free_kib=%u e2ee=%d",br,b.total_user_rw_mem/1024,b.free_user_rw/1024,voice_e2ee_state());
   #endif
   console_logf("[bg4] tick elapsed_ms=%u ready=%d mic=%d decoded=%u ping_ms=%d",(unsigned)((now-start)/1000ULL),ready,!voice_audio_muted(),voice_audio_received(),voice_ping_ms());
  }
  sceKernelDelayThread(100000);
 }
end:
 if(!ever_ready){unsigned char fail=1;bg4_write(BG4_FAILED,&fail,1);}
 if(joined){voice_set_muted(1);voice_leave();sceKernelDelayThread(500000);}
 if(gw)gateway_stop();
 if(net)net_finish();
 __atomic_store_n(&monitor_run,0,__ATOMIC_RELEASE);
 if(monitor>=0){SceUInt timeout=2000000;if(sceKernelWaitThreadEnd(monitor,NULL,&timeout)>=0)sceKernelDeleteThread(monitor);}

 tokenstore_lock();mbedtls_platform_zeroize(token,sizeof token);
 sceIoRemove(BG4_ACTIVE);sceIoRemove(BG4_REQUEST);sceIoRemove(BG4_READY);sceIoRemove(BG4_MEDIA);
 console_logf("[bg4] END elapsed_ms=%u",(unsigned)((sceKernelGetSystemTimeWide()-start)/1000ULL));
 console_pump();
#ifdef TPC_SHELL_VOICE
 return 0; /* NEVER destroy SceShell */
#else
 sceKernelDelayThread(2500000);console_pump();return sceAppMgrDestroyAppByAppId(-2);
#endif
}
