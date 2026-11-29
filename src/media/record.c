#include "media/record.h"
#include "model/settings.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include <vita2d.h>
#include <psp2/audioin.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/kernel/threadmgr.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define RATE 16000
#define GRAIN 256
#define MAX_SAMPLES (RATE*60)
typedef struct {unsigned char *wav;int samples,stop,done,error;} rec;
static void le(unsigned char *p,unsigned v,int n){for(int i=0;i<n;i++)p[i]=(v>>(8*i))&255;}
static int capture(SceSize n,void *arg){
 (void)n;rec *r=*(rec**)arg;settings_apply_mic_source();
 int port=sceAudioInOpenPort(SCE_AUDIO_IN_PORT_TYPE_VOICE,GRAIN,RATE,SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO);
 int count=0;if(port<0){r->error=port;goto done;}
 while(!__atomic_load_n(&r->stop,__ATOMIC_ACQUIRE)&&count+GRAIN<=MAX_SAMPLES){
  int16_t samples[GRAIN];int rc=sceAudioInInput(port,samples);if(rc<0){r->error=rc;break;}
  memcpy(r->wav+44+count*2,samples,sizeof samples);count+=GRAIN;__atomic_store_n(&r->samples,count,__ATOMIC_RELEASE);
 }
 sceAudioInReleasePort(port);
done:__atomic_store_n(&r->done,1,__ATOMIC_RELEASE);return 0;
}
int record_voice_attachment(unsigned char **out,int *len){
 *out=NULL;*len=0;rec r={0};r.wav=malloc(44+MAX_SAMPLES*2);if(!r.wav)return 0;
 rec *ptr=&r;SceUID t=sceKernelCreateThread("vd_record",capture,0x40,0x10000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
 if(t<0||sceKernelStartThread(t,sizeof ptr,&ptr)<0){if(t>=0)sceKernelDeleteThread(t);free(r.wav);return 0;}
 int accept=0,cancel=0,prev_touch=1;SceCtrlData pad={0};sceCtrlPeekBufferPositive(0,&pad,1);unsigned prev=pad.buttons;
 while(!cancel&&!accept){
  int done=__atomic_load_n(&r.done,__ATOMIC_ACQUIRE),samples=__atomic_load_n(&r.samples,__ATOMIC_ACQUIRE);
  SceCtrlData cur={0};sceCtrlPeekBufferPositive(0,&cur,1);unsigned p=cur.buttons&~prev;prev=cur.buttons;
  SceTouchData td={0};int touch=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&td,1)>=0&&td.reportNum>0;
  if(touch&&!prev_touch){int x=td.report[0].x*960/1920,y=td.report[0].y*544/1088;if(y>=330&&y<398){if(x<480)p|=SCE_CTRL_CIRCLE;else p|=SCE_CTRL_CROSS;}}prev_touch=touch;
  if(p&SCE_CTRL_CIRCLE)cancel=1;
  if(p&SCE_CTRL_CROSS){if(!done)__atomic_store_n(&r.stop,1,__ATOMIC_RELEASE);else if(samples>0&&!r.error)accept=1;else cancel=1;}
  vita2d_start_drawing();vita2d_clear_screen();ui_rect(0,0,960,544,COL_CHAT);
  const char *title=done?(r.error?TR("Microphone unavailable","Microfone indisponível"):TR("Send recording?","Enviar gravação?")):TR("Recording audio","Gravando áudio");
  ui_text_bold(480-ui_text_bold_w(FS_TITLE,title)/2,126,FS_TITLE,COL_TEXT_BRIGHT,title);
  char dur[48];snprintf(dur,sizeof dur,"%02d:%02d / 01:00",samples/RATE/60,samples/RATE%60);ui_text(480-ui_text_w(FS_HEADER,dur)/2,206,FS_HEADER,COL_TEXT_BRIGHT,dur);
  ui_rounded_rect(180,256,600,12,6,COL_ELEVATED);if(samples)ui_rounded_rect(180,256,600*samples/MAX_SAMPLES,12,6,COL_RED);
  ui_rounded_rect(190,330,280,68,10,COL_ELEVATED);ui_text_bold(220,350,FS_BODY,COL_TEXT_BRIGHT,TR("Cancel","Cancelar"));
  ui_rounded_rect(490,330,280,68,10,done?COL_GREEN:COL_RED);ui_text_bold(520,350,FS_BODY,COL_WHITE,done?TR("Send","Enviar"):TR("Stop","Parar"));
  vita2d_end_drawing();vita2d_swap_buffers();
 }
 __atomic_store_n(&r.stop,1,__ATOMIC_RELEASE);sceKernelWaitThreadEnd(t,NULL,NULL);sceKernelDeleteThread(t);
 if(!accept||r.error||!r.samples){free(r.wav);return 0;}
 unsigned bytes=r.samples*2;memcpy(r.wav,"RIFF",4);le(r.wav+4,36+bytes,4);memcpy(r.wav+8,"WAVEfmt ",8);le(r.wav+16,16,4);le(r.wav+20,1,2);le(r.wav+22,1,2);le(r.wav+24,RATE,4);le(r.wav+28,RATE*2,4);le(r.wav+32,2,2);le(r.wav+34,16,2);memcpy(r.wav+36,"data",4);le(r.wav+40,bytes,4);
 *out=r.wav;*len=44+bytes;return 1;
}
