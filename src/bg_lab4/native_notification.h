/* Approved existing Discord message sample, no synthetic fallback. */
#ifndef TPC_NATIVE_NOTIFICATION_H
#define TPC_NATIVE_NOTIFICATION_H
#include "bg_lab4/protocol.h"
#include <psp2/audioout.h>
#define PROBE_GRAIN 960
#define PROBE_BYTES (PROBE_GRAIN*2)
static inline SceUID probe_open_sample(void){
 SceUID f=sceIoOpen("app0:data/sounds/message.pcm",SCE_O_RDONLY,0);
 if(f<0)f=sceIoOpen("ux0:app/TPCBG0011/data/sounds/message.pcm",SCE_O_RDONLY,0);
 return f;
}
static inline int probe_set_volume(int port){
 int vol[2]={SCE_AUDIO_VOLUME_0DB,SCE_AUDIO_VOLUME_0DB};
 return sceAudioOutSetVolume(port,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);
}
static inline int probe_read_frame(SceUID fd,int16_t *pcm,unsigned *peak){
 memset(pcm,0,PROBE_BYTES);
 int n=sceIoRead(fd,pcm,PROBE_BYTES);
 if(n<0||n%2)return -1;
 for(int i=0;i<n/2;i++){int v=pcm[i];unsigned a=(unsigned)(v<0?-v:v);if(a>*peak)*peak=a;}
 return n;
}
#endif
