#include "bg_lab4/sim_core.h"
#include <assert.h>
#include <stdio.h>
#include <opus/opus.h>
int main(void){
 bg4_sim_queue q={0};int16_t in[BG4_N],out[BG4_N],pcm[BG4_N];unsigned char encoded[400];
 int err=0;OpusEncoder *enc=opus_encoder_create(16000,1,OPUS_APPLICATION_VOIP,&err);assert(enc&&err==OPUS_OK);
 OpusDecoder *dec=opus_decoder_create(16000,1,&err);assert(dec&&err==OPUS_OK);
 opus_encoder_ctl(enc,OPUS_SET_BITRATE(24000));
 unsigned ready=0,nonzero=0;
 for(unsigned i=0;i<500;i++){
  bg4_sim_signal(i,in);int n=opus_encode(enc,in,BG4_N,encoded,sizeof encoded);assert(n>0);
  assert(opus_decode(dec,encoded,n,pcm,BG4_N,0)==BG4_N);
  int r=bg4_sim_delay(&q,pcm,out);assert(r==(i>=BG4_DELAY));ready+=r;
  for(unsigned j=0;j<BG4_N;j++)if(out[j])nonzero++;
 }
 assert(ready==500-BG4_DELAY&&nonzero>1000);
 bg4_sim_flush(&q);assert(!bg4_sim_delay(&q,pcm,out));assert(!bg4_sim_delay(&q,pcm,out));assert(bg4_sim_delay(&q,pcm,out));
 uint64_t next=100000;assert(bg4_skip_late(99999,&next)==0&&next==100000);
 assert(bg4_skip_late(119999,&next)==0&&next==100000);
 assert(bg4_skip_late(120000,&next)==1&&next==120000);
 assert(bg4_skip_late(200001,&next)==4&&next==200000);
 opus_encoder_destroy(enc);opus_decoder_destroy(dec);
 printf("offline simulation: 500 encoded frames, %u returned after delay, %u nonzero samples\n",ready,nonzero);
 return 0;
}
