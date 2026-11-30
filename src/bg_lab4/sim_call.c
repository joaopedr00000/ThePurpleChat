/* Offline call simulator. No sockets, account, server or files containing PCM.
 * Synthetic virtual participant and Opus workload, with a fixed local 60 ms
 * queue. Optional mic probe encodes/discards samples, never plays or sends them.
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
void bg4_sim_call(int test_mic,uint64_t deadline,int profile){
 int port=-1,err=0;SceUID mic=-1;
 OpusEncoder *enc=NULL;OpusDecoder *dec=NULL;bg4_sim_queue q={0};
 unsigned frames=0,rx=0,codec_fail=0,outfail=0,missed=0,max_gap=0,max_work=0;
 uint64_t start=(uint64_t)sceKernelGetSystemTimeWide(),last=start,report=0;
 int16_t in[BG4_N],decoded[BG4_N],play[BG4_N],pcm48[960];unsigned char op[400];
 console_logf("[offline] START mic_test=%d profile=%d",test_mic,profile);
 enc=opus_encoder_create(16000,1,OPUS_APPLICATION_VOIP,&err);
 if(!enc||err!=OPUS_OK){console_logf("[offline] encoder rc=%d",err);goto done;}
 dec=opus_decoder_create(16000,1,&err);
 if(!dec||err!=OPUS_OK){console_logf("[offline] decoder rc=%d",err);goto done;}
 opus_encoder_ctl(enc,OPUS_SET_BITRATE(24000));
 port=sceAudioOutOpenPort(profile,960,48000,SCE_AUDIO_OUT_MODE_MONO);
 console_logf("[offline] audio port=%d",port);
 if(port<0)goto done;
 {int vol[2]={8192,8192};sceAudioOutSetVolume(port,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);}
 if(test_mic){
  __atomic_store_n(&mic_run,1,__ATOMIC_RELEASE);
  mic=sceKernelCreateThread("bg4_mic_probe",mic_worker,0x40,0x10000,0,0,NULL);
  if(mic<0){console_logf("[offline] mic thread create rc=%d",mic);__atomic_add_fetch(&mic_errors,1,__ATOMIC_RELAXED);}
  else if(sceKernelStartThread(mic,0,NULL)<0){sceKernelDeleteThread(mic);mic=-1;__atomic_add_fetch(&mic_errors,1,__ATOMIC_RELAXED);}
 }
 while((uint64_t)sceKernelGetSystemTimeWide()<deadline&&!bg4_stopping()){
  uint64_t now=(uint64_t)sceKernelGetSystemTimeWide();
  unsigned gap=(unsigned)((now-last)/1000);last=now;
  if(frames){if(gap>max_gap)max_gap=gap;if(gap>40)missed++;}
  bg4_sim_signal(frames,in);
  int n=opus_encode(enc,in,BG4_N,op,sizeof op);
  if(n<=0||opus_decode(dec,op,n,decoded,BG4_N,0)!=BG4_N){codec_fail++;memset(decoded,0,sizeof decoded);}
  if(bg4_sim_delay(&q,decoded,play))rx++;
  for(unsigned i=0;i<BG4_N;i++)pcm48[3*i]=pcm48[3*i+1]=pcm48[3*i+2]=play[i];
  unsigned work=(unsigned)(((uint64_t)sceKernelGetSystemTimeWide()-now)/1000);
  if(work>max_work)max_work=work;
  int output_rc=sceAudioOutOutput(port,pcm48);
  if(output_rc<0){if(outfail==0||outfail%50==0)console_logf("[offline] output error=%d",output_rc);outfail++;sceKernelDelayThread(20000);}
  frames++;
  now=(uint64_t)sceKernelGetSystemTimeWide();
  if(now-report>=1000000ULL){
   report=now;if(!bg4_write(BG4_ACTIVE,&now,sizeof now))break;
   console_logf("[offline] ms=%u tx=%u rx=%u late=%u max_gap_ms=%u max_codec_ms=%u outfail=%u opusfail=%u mic_frames=%u mic_errors=%u mic_peak=%u",
    (unsigned)((now-start)/1000),frames,rx,missed,max_gap,max_work,outfail,codec_fail,
    __atomic_load_n(&mic_frames,__ATOMIC_RELAXED),__atomic_load_n(&mic_errors,__ATOMIC_RELAXED),__atomic_load_n(&mic_peak,__ATOMIC_RELAXED));
  }
  /* Even if a firmware returns early from audio output, do not busy-loop. */
  uint64_t spent=(uint64_t)sceKernelGetSystemTimeWide()-last;
  if(spent<20000ULL)sceKernelDelayThread((SceUInt)(20000ULL-spent));
 }
done:
 __atomic_store_n(&mic_run,0,__ATOMIC_RELEASE);
 if(mic>=0){SceUInt timeout=1000000;int rc=sceKernelWaitThreadEnd(mic,NULL,&timeout);if(rc>=0)sceKernelDeleteThread(mic);else console_logf("[offline] mic thread stop timeout=%d; process exit will reclaim",rc);}
 if(port>=0)sceAudioOutReleasePort(port);
 if(enc)opus_encoder_destroy(enc);
 if(dec)opus_decoder_destroy(dec);
 console_logf("[offline] END tx=%u rx=%u late=%u outfail=%u opusfail=%u mic_frames=%u mic_errors=%u",
 frames,rx,missed,outfail,codec_fail,__atomic_load_n(&mic_frames,__ATOMIC_RELAXED),__atomic_load_n(&mic_errors,__ATOMIC_RELAXED));
}
