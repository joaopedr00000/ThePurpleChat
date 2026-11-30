/* Offline call simulator. No sockets, account, server or files containing PCM.
 * Pre-encoded synthetic remote participant; actual receive-side Opus decode,
 * a 40 ms simulated queue and optional real mic encode/discard. No network.
 */
#include "bg_lab4/protocol.h"
#include "bg_lab4/sim_call.h"
#include "bg_lab4/sim_core.h"
#include "console.h"
#include <psp2/audioout.h>
#include <psp2/audioin.h>
#include <opus/opus.h>
#include <stdint.h>

static unsigned mic_run, mic_frames, mic_errors, mic_peak;
static int mic_worker(SceSize args,void *arg){
 (void)args;(void)arg;
 int rc=0;
 OpusEncoder *enc=opus_encoder_create(16000,1,OPUS_APPLICATION_VOIP,&rc);
 if(!enc||rc!=OPUS_OK){__atomic_add_fetch(&mic_errors,1,__ATOMIC_RELAXED);if(enc)opus_encoder_destroy(enc);return -1;}
 opus_encoder_ctl(enc,OPUS_SET_BITRATE(24000));
 opus_encoder_ctl(enc,OPUS_SET_COMPLEXITY(2));
 opus_encoder_ctl(enc,OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
 int port=sceAudioInOpenPort(SCE_AUDIO_IN_PORT_TYPE_VOICE,256,16000,SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO);
 console_logf("[offline] mic port=%d",port);
 if(port<0){__atomic_add_fetch(&mic_errors,1,__ATOMIC_RELAXED);opus_encoder_destroy(enc);return -1;}
 int16_t grain[256], frame[BG4_N];unsigned pos=0;
 unsigned char encoded[400];
 while(__atomic_load_n(&mic_run,__ATOMIC_ACQUIRE)){
  if(sceAudioInInput(port,grain)<0){__atomic_add_fetch(&mic_errors,1,__ATOMIC_RELAXED);sceKernelDelayThread(16000);continue;}
  unsigned peak=0;
  for(unsigned i=0;i<256;i++){
   int v=grain[i];unsigned absval=(unsigned)(v<0?-v:v);if(absval>peak)peak=absval;
   frame[pos++]=grain[i];
   if(pos==BG4_N){
    int n=opus_encode(enc,frame,BG4_N,encoded,sizeof encoded);
    if(n>0)__atomic_add_fetch(&mic_frames,1,__ATOMIC_RELAXED);
    else __atomic_add_fetch(&mic_errors,1,__ATOMIC_RELAXED);
    pos=0;
   }
  }
  __atomic_store_n(&mic_peak,peak,__ATOMIC_RELAXED);
 }
 sceAudioInReleasePort(port);opus_encoder_destroy(enc);
 console_logf("[offline] mic released");
 return 0;
}
/* Audio-thread counters; separate monitor handles filesystem I/O. */
typedef struct {
 unsigned frames,rx,late,missed,outfail,codec_fail,max_gap,max_decode,max_output,max_overdue,flushes;
 unsigned gap_hist[102];
} latency_stats;
static latency_stats stat;
static unsigned monitor_run,stop_requested;
static uint64_t sim_started;
#define LOAD(x) __atomic_load_n(&(x),__ATOMIC_RELAXED)
#define ADD(x,n) __atomic_add_fetch(&(x),(n),__ATOMIC_RELAXED)
static void max_stat(unsigned *p,unsigned v){if(v>__atomic_load_n(p,__ATOMIC_RELAXED))__atomic_store_n(p,v,__ATOMIC_RELAXED);}
static unsigned percentile(unsigned pct){
 unsigned total=0,sum=0,counts[102];
 for(unsigned i=0;i<102;i++){counts[i]=LOAD(stat.gap_hist[i]);total+=counts[i];}
 if(!total)return 0;
 unsigned target=(total*pct+99)/100;
 for(unsigned i=0;i<102;i++){sum+=counts[i];if(sum>=target)return i;}
 return 101;
}
static void report_stats(void){
 console_logf("[latency] ms=%u tx=%u rx=%u late=%u missed_slots=%u flushes=%u gap_p95_ms=%u gap_p99_ms=%u max_gap_ms=%u max_decode_ms=%u max_output_ms=%u max_overdue_ms=%u outfail=%u opusfail=%u mic_frames=%u mic_errors=%u mic_peak=%u",
 (unsigned)(((uint64_t)sceKernelGetSystemTimeWide()-sim_started)/1000ULL),
 LOAD(stat.frames),LOAD(stat.rx),LOAD(stat.late),LOAD(stat.missed),LOAD(stat.flushes),
 percentile(95),percentile(99),LOAD(stat.max_gap),LOAD(stat.max_decode),LOAD(stat.max_output),LOAD(stat.max_overdue),LOAD(stat.outfail),LOAD(stat.codec_fail),LOAD(mic_frames),LOAD(mic_errors),LOAD(mic_peak));
}
static int monitor_worker(SceSize args,void *arg){
 (void)args;(void)arg;uint64_t last=0;
 while(__atomic_load_n(&monitor_run,__ATOMIC_ACQUIRE)){
  if(bg4_stopping()){__atomic_store_n(&stop_requested,1,__ATOMIC_RELEASE);break;}
  uint64_t now=(uint64_t)sceKernelGetSystemTimeWide();
  if(now-last>=2000000ULL){
   last=now;
   if(!bg4_write(BG4_ACTIVE,&now,sizeof now)){__atomic_store_n(&stop_requested,1,__ATOMIC_RELEASE);break;}
   report_stats();
  }
  sceKernelDelayThread(100000);
 }
 return 0;
}
typedef struct{int len;unsigned char bytes[400];} remote_packet;
static remote_packet bank[BG4_BANK];
static int prepare_remote(void){
 int err=0;OpusEncoder *enc=opus_encoder_create(16000,1,OPUS_APPLICATION_VOIP,&err);
 if(!enc||err!=OPUS_OK){if(enc)opus_encoder_destroy(enc);return 0;}
 opus_encoder_ctl(enc,OPUS_SET_BITRATE(24000));
 opus_encoder_ctl(enc,OPUS_SET_COMPLEXITY(2));
 opus_encoder_ctl(enc,OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
 int16_t in[BG4_N];
 for(unsigned i=0;i<BG4_BANK;i++){
  bg4_sim_signal(i,in);
  bank[i].len=opus_encode(enc,in,BG4_N,bank[i].bytes,sizeof bank[i].bytes);
  if(bank[i].len<=0){opus_encoder_destroy(enc);return 0;}
 }
 opus_encoder_destroy(enc);return 1;
}
void bg4_sim_call(int test_mic,uint64_t deadline,int profile){
 int port=-1,err=0;SceUID mic=-1,monitor=-1;
 OpusDecoder *dec=NULL;bg4_sim_queue q={0};
 uint64_t next=0,last=0;unsigned seq=0;
 int16_t decoded[BG4_N],play[BG4_N],pcm48[960];
 memset(&stat,0,sizeof stat);
 sim_started=(uint64_t)sceKernelGetSystemTimeWide();
 console_logf("[latency] START mic_test=%d profile=%d frame_ms=20 buffer_ms=40 mic_complexity=2",test_mic,profile);
 if(!prepare_remote()){console_logf("[latency] remote bank failed");goto done;}
 dec=opus_decoder_create(16000,1,&err);
 if(!dec||err!=OPUS_OK){console_logf("[latency] decoder rc=%d",err);goto done;}
 port=sceAudioOutOpenPort(profile,960,48000,SCE_AUDIO_OUT_MODE_MONO);
 console_logf("[latency] audio port=%d",port);
 if(port<0)goto done;
 {int vol[2]={8192,8192};sceAudioOutSetVolume(port,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);}
 __atomic_store_n(&monitor_run,1,__ATOMIC_RELEASE);
 monitor=sceKernelCreateThread("bg4_monitor",monitor_worker,0x70,0x10000,0,0,NULL);
 if(monitor<0){console_logf("[latency] monitor create rc=%d",monitor);goto done;}
 if(sceKernelStartThread(monitor,0,NULL)<0){sceKernelDeleteThread(monitor);monitor=-1;goto done;}
 if(test_mic){
  __atomic_store_n(&mic_run,1,__ATOMIC_RELEASE);
  mic=sceKernelCreateThread("bg4_mic_probe",mic_worker,0x40,0x10000,0,0,NULL);
  if(mic<0){console_logf("[latency] mic thread create rc=%d",mic);ADD(mic_errors,1);}
  else if(sceKernelStartThread(mic,0,NULL)<0){sceKernelDeleteThread(mic);mic=-1;ADD(mic_errors,1);}
 }
 next=(uint64_t)sceKernelGetSystemTimeWide();
 while(!__atomic_load_n(&stop_requested,__ATOMIC_ACQUIRE)){
  uint64_t now=(uint64_t)sceKernelGetSystemTimeWide();
  if(now>=deadline)break;
  if(now<next){sceKernelDelayThread((SceUInt)(next-now));continue;}
  unsigned skipped=bg4_skip_late(now,&next);
  if(skipped){
   ADD(stat.missed,skipped);seq+=skipped;
   bg4_sim_flush(&q);ADD(stat.flushes,1);
   opus_decoder_ctl(dec,OPUS_RESET_STATE);
  }
  max_stat(&stat.max_overdue,(unsigned)((now-next)/1000ULL));
  if(last){
   unsigned gap=(unsigned)((now-last)/1000ULL);
   ADD(stat.gap_hist[gap>100?101:gap],1);max_stat(&stat.max_gap,gap);
   if(gap>40)ADD(stat.late,1);
  }
  last=now;
  remote_packet *rp=&bank[seq%BG4_BANK];
  if(opus_decode(dec,rp->bytes,rp->len,decoded,BG4_N,0)!=BG4_N){ADD(stat.codec_fail,1);memset(decoded,0,sizeof decoded);}
  if(bg4_sim_delay(&q,decoded,play))ADD(stat.rx,1);
  for(unsigned i=0;i<BG4_N;i++)pcm48[3*i]=pcm48[3*i+1]=pcm48[3*i+2]=play[i];
  uint64_t before_out=(uint64_t)sceKernelGetSystemTimeWide();
  max_stat(&stat.max_decode,(unsigned)((before_out-now)/1000ULL));
  int rc=sceAudioOutOutput(port,pcm48);
  max_stat(&stat.max_output,(unsigned)(((uint64_t)sceKernelGetSystemTimeWide()-before_out)/1000ULL));
  if(rc<0){ADD(stat.outfail,1);sceKernelDelayThread(20000);}
  ADD(stat.frames,1);seq++;next+=BG4_PERIOD_US;
 }
done:
 __atomic_store_n(&monitor_run,0,__ATOMIC_RELEASE);
 __atomic_store_n(&mic_run,0,__ATOMIC_RELEASE);
 if(monitor>=0){SceUInt timeout=2000000;int rc=sceKernelWaitThreadEnd(monitor,NULL,&timeout);if(rc>=0)sceKernelDeleteThread(monitor);else console_logf("[latency] monitor stop timeout=%d",rc);}
 if(mic>=0){SceUInt timeout=1000000;int rc=sceKernelWaitThreadEnd(mic,NULL,&timeout);if(rc>=0)sceKernelDeleteThread(mic);else console_logf("[latency] mic stop timeout=%d",rc);}
 if(port>=0)sceAudioOutReleasePort(port);
 if(dec)opus_decoder_destroy(dec);
 report_stats();
 console_logf("[latency] END tx=%u rx=%u late=%u missed_slots=%u outfail=%u opusfail=%u mic_frames=%u mic_errors=%u",
 LOAD(stat.frames),LOAD(stat.rx),LOAD(stat.late),LOAD(stat.missed),LOAD(stat.outfail),LOAD(stat.codec_fail),LOAD(mic_frames),LOAD(mic_errors));
}
