/* Independent native lifecycle/audio control. No call, crypto, UI or network. */
#include "bg_lab4/native_notification.h"
#include <psp2/appmgr.h>
#include <psp2/kernel/processmgr.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

unsigned int _newlib_heap_size_user=256*1024;
static uint64_t start;
static unsigned running,frames,errors,peak,replays;
static int route=-1,adopt=-1,rest=-1;
static char session_path[128];
static void record(const char *fmt,...){
 char body[256],line[320];va_list a;va_start(a,fmt);vsnprintf(body,sizeof body,fmt,a);va_end(a);
 int n=snprintf(line,sizeof line,"elapsed_ms=%llu %s\n",(unsigned long long)((sceKernelGetSystemTimeWide()-start)/1000),body);
 if(n<=0||n>=sizeof line)return;
 SceUID f=sceIoOpen(session_path,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
 if(f>=0){sceIoWrite(f,line,n);sceIoSyncByFd(f,0);sceIoClose(f);}
 bg4_write(BG4_DIR "/heartbeat-last.txt",line,n);
}
static int monitor(SceSize args,void *arg){
 (void)args;(void)arg;
 while(__atomic_load_n(&running,__ATOMIC_ACQUIRE)){
  uint64_t now=sceKernelGetSystemTimeWide();
  SceAppMgrBudgetInfo b={0};b.size=sizeof b;int rc=sceAppMgrGetBudgetInfo(&b);
  bg4_write(BG4_ACTIVE,&now,sizeof now);
  record("heartbeat budget_rc=%08x app_mode=%d total_kib=%u free_kib=%u route=%d adopt=%d rest=%d frames=%u errors=%u peak=%u replays=%u",rc,b.app_mode,b.total_user_rw_mem/1024,b.free_user_rw/1024,__atomic_load_n(&route,__ATOMIC_RELAXED),__atomic_load_n(&adopt,__ATOMIC_RELAXED),__atomic_load_n(&rest,__ATOMIC_RELAXED),__atomic_load_n(&frames,__ATOMIC_RELAXED),__atomic_load_n(&errors,__ATOMIC_RELAXED),__atomic_load_n(&peak,__ATOMIC_RELAXED),__atomic_load_n(&replays,__ATOMIC_RELAXED));
  sceKernelDelayThread(1000000);
 }
 return 0;
}
static int16_t pcm[2][PROBE_GRAIN] __attribute__((aligned(64)));
int main(void){
 start=sceKernelGetSystemTimeWide();
 sceIoMkdir(BG4_DIR,0777);
 snprintf(session_path,sizeof session_path,BG4_DIR "/session-%016llx.txt",(unsigned long long)start);
 bg4_request r={0};int ok=0,port=-1;SceUID sample=-1,th=-1;
 SceAppMgrBudgetInfo b={0};b.size=sizeof b;int rc=sceAppMgrGetBudgetInfo(&b);
 record("START minimal requested_kib=%u heap_kib=256 budget_rc=%08x app_mode=%d total_kib=%u free_kib=%u",TPC_NATIVE_MIN_BUDGET_KIB,rc,b.app_mode,b.total_user_rw_mem/1024,b.free_user_rw/1024);
 if(!bg4_read(BG4_REQUEST,&r,sizeof r)||sceIoRemove(BG4_REQUEST)<0||r.magic!=BG4_MAGIC||start<r.issued||start-r.issued>30000000ULL||bg4_stopping()||(r.mic!=BG4_SIM_MODE&&r.mic!=BG4_MAIN_PROBE&&r.mic!=BG4_BGM_PROBE&&r.mic!=BG4_LIFE_PROBE)){record("invalid request");goto done;}
 if(rc<0||b.total_user_rw_mem/1024>TPC_NATIVE_MIN_BUDGET_KIB){record("budget not verified or exceeds requested cap");goto done;}
 if(r.mic!=BG4_LIFE_PROBE){
  int t=r.mic==BG4_MAIN_PROBE?SCE_AUDIO_OUT_PORT_TYPE_MAIN:r.mic==BG4_BGM_PROBE?SCE_AUDIO_OUT_PORT_TYPE_BGM:SCE_AUDIO_OUT_PORT_TYPE_VOICE;
  sample=probe_open_sample();if(sample<0){record("sample open failed %08x",sample);goto done;}
  port=sceAudioOutOpenPort(t,PROBE_GRAIN,48000,SCE_AUDIO_OUT_MODE_MONO);
  record("audio open route=%d rc=%08x",t,port);if(port<0)goto done;
  rc=probe_set_volume(port);if(rc<0){record("volume failed %08x",rc);goto done;}
  __atomic_store_n(&route,t,__ATOMIC_RELAXED);
 }
 __atomic_store_n(&running,1,__ATOMIC_RELEASE);
 th=sceKernelCreateThread("minimal_heartbeat",monitor,0x70,0x8000,0,0,NULL);
 if(th<0){record("monitor create failed %08x",th);goto done;}
 rc=sceKernelStartThread(th,0,NULL);if(rc<0){sceKernelDeleteThread(th);th=-1;record("monitor start failed %08x",rc);goto done;}
 unsigned bank=0,p=0,nframes=0,plays=0;uint64_t next_play=0,next_status=0;
 unsigned char mark=1;
 if(port<0){ok=bg4_write(BG4_READY,&mark,1);record("silent ready=%d",ok);if(!ok)goto done;}
 while(!bg4_stopping()&&sceKernelGetSystemTimeWide()-start<180000000ULL){
  if(port<0){sceKernelDelayThread(100000);continue;}
  uint64_t now=sceKernelGetSystemTimeWide();
  int16_t *buf=pcm[bank++&1];memset(buf,0,PROBE_BYTES);
  if(now>=next_play){
   if(sample<0)sample=probe_open_sample();
   if(sample<0){__atomic_add_fetch(&errors,1,__ATOMIC_RELAXED);break;}
   int n=probe_read_frame(sample,buf,&p);
   if(n<0){__atomic_add_fetch(&errors,1,__ATOMIC_RELAXED);break;}
   if(!n){sceIoClose(sample);sample=-1;next_play=now+1500000ULL;__atomic_store_n(&replays,++plays,__ATOMIC_RELAXED);}
  }
  rc=sceAudioOutOutput(port,buf);
  if(rc<0){__atomic_add_fetch(&errors,1,__ATOMIC_RELAXED);break;}
  __atomic_store_n(&frames,++nframes,__ATOMIC_RELAXED);__atomic_store_n(&peak,p,__ATOMIC_RELAXED);
  if(now>=next_status){__atomic_store_n(&adopt,sceAudioOutGetAdopt(route),__ATOMIC_RELAXED);__atomic_store_n(&rest,sceAudioOutGetRestSample(port),__ATOMIC_RELAXED);next_status=now+500000ULL;}
  if(!ok&&p){ok=bg4_write(BG4_READY,&mark,1);if(!ok)break;}
 }
done:
 __atomic_store_n(&running,0,__ATOMIC_RELEASE);
 if(th>=0){SceUInt timeout=2000000;if(sceKernelWaitThreadEnd(th,NULL,&timeout)>=0)sceKernelDeleteThread(th);}
 if(sample>=0)sceIoClose(sample);if(port>=0)sceAudioOutReleasePort(port);
 record("END ready=%d frames=%u errors=%u stop=%d",ok,frames,errors,bg4_stopping());
 if(!ok){unsigned char fail=1;bg4_write(BG4_FAILED,&fail,1);}
 sceIoRemove(BG4_ACTIVE);sceIoRemove(BG4_READY);
 sceKernelDelayThread(1000000);
 return sceAppMgrDestroyAppByAppId(-2);
}
