/* Synthetic audio probe; no microphone, Discord session or saved data. */
#include "bg_lab4/protocol.h"
#include "bg_lab4/sim_call.h"
#include "net_common.h"
#include "console.h"
#include <psp2/audioout.h>
#include <psp2/net/net.h>
#include <psp2/kernel/rng.h>
#include <opus/opus.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#define N 320
#define SLOT 256
typedef struct {char magic[4];uint32_t nonce[2],seq;int16_t pcm[N];} packet;
_Static_assert(sizeof(packet)==656,"wire size");
static int same(const packet *p,const packet *q){return p->nonce[0]==q->nonce[0]&&p->nonce[1]==q->nonce[1];}
void bg4_sim_call(const char *ip,uint64_t deadline){
 int fd=-1,port=-1,net=0,err=0;OpusEncoder *enc=NULL;OpusDecoder *dec=NULL;
 unsigned sent=0,acks=0,received=0,gaps=0,late=0,under=0,outfail=0,codec_fail=0,rtt_max=0;
 uint64_t rtt_sum=0,ts[SLOT]={0},last=0,started=(uint64_t)sceKernelGetSystemTimeWide();uint32_t tags[SLOT]={0},expect=0;
 int have_seq=0;packet tx={0},rx={0};int16_t in[N],pcm48[960],next[N]={0};unsigned char op[400];
 memcpy(tx.magic,"TPC4",4);
 if(sceKernelGetRandomNumber(tx.nonce,sizeof tx.nonce)<0)goto done;
 console_logf("[sim] START; synthetic only");
 if(net_init()!=0)goto done;
 net=1;if(!net_wait_for_connection(10000)||bg4_stopping())goto done;
 fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(fd<0)goto done;
 struct sockaddr_in addr={0};addr.sin_family=AF_INET;addr.sin_port=htons(BG4_SIM_PORT);
 if(inet_pton(AF_INET,ip,&addr.sin_addr)!=1||connect(fd,(struct sockaddr*)&addr,sizeof addr)<0)goto done;
 int one=1;
#if defined(SO_NONBLOCK)
 int nb=setsockopt(fd,SOL_SOCKET,SO_NONBLOCK,&one,sizeof one);
#elif defined(SO_NBIO)
 int nb=setsockopt(fd,SOL_SOCKET,SO_NBIO,&one,sizeof one);
#else
 int nb=setsockopt(fd,SOL_SOCKET,SCE_NET_SO_NBIO,&one,sizeof one);
#endif
 if(nb<0){int fl=fcntl(fd,F_GETFL,0);if(fl>=0)nb=fcntl(fd,F_SETFL,fl|O_NONBLOCK);}
 console_logf("[sim] nonblocking rc=%d",nb);if(nb<0)goto done;
 enc=opus_encoder_create(16000,1,OPUS_APPLICATION_VOIP,&err);if(!enc||err!=OPUS_OK)goto done;
 dec=opus_decoder_create(16000,1,&err);if(!dec||err!=OPUS_OK)goto done;
 opus_encoder_ctl(enc,OPUS_SET_BITRATE(24000));
 port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,960,48000,SCE_AUDIO_OUT_MODE_MONO);
 console_logf("[sim] audio port=%d",port);if(port<0)goto done;
 {int vol[2]={8192,8192};sceAudioOutSetVolume(port,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);}
 while((uint64_t)sceKernelGetSystemTimeWide()<deadline&&!bg4_stopping()){
  uint64_t now=(uint64_t)sceKernelGetSystemTimeWide();
  tx.seq=sent;
  /* Quiet 400 Hz triangular beep, 200 ms each 2 seconds, synthetic only. */
  for(int i=0;i<N;i++){unsigned phase=(unsigned)i%40;in[i]=(sent%100<10)?(int16_t)((phase<20?(int)phase:40-(int)phase)*140-1400):0;}
  int n=opus_encode(enc,in,N,op,sizeof op);
  if(n<=0||opus_decode(dec,op,n,tx.pcm,N,0)!=N){codec_fail++;memset(tx.pcm,0,sizeof tx.pcm);}
  unsigned slot=sent%SLOT;ts[slot]=now;tags[slot]=sent;
  if(send(fd,&tx,sizeof tx,0)==sizeof tx)sent++;else{ts[slot]=0;sceKernelDelayThread(1000);}
  int have=0;
  for(int i=0;i<32;i++){
   int got=recv(fd,&rx,sizeof rx,0);if(got<0)break;
   if(got<16||!same(&tx,&rx))continue;
   if(got==16&&!memcmp(rx.magic,"TPA4",4)){
    unsigned k=rx.seq%SLOT;
    if(tags[k]==rx.seq&&ts[k]){
     unsigned ms=(unsigned)(((uint64_t)sceKernelGetSystemTimeWide()-ts[k])/1000);
     rtt_sum+=ms;if(ms>rtt_max)rtt_max=ms;acks++;ts[k]=0;
    }
   }else if(got==sizeof rx&&!memcmp(rx.magic,"TPR4",4)){
    if(have_seq&&rx.seq<expect){late++;continue;}
    if(have_seq&&rx.seq>expect)gaps+=rx.seq-expect;
    expect=rx.seq+1;have_seq=1;received++;
    if(have)late++;
    memcpy(next,rx.pcm,sizeof next);have=1;
   }
  }
  if(!have){memset(next,0,sizeof next);under++;}
  for(int i=0;i<N;i++)pcm48[3*i]=pcm48[3*i+1]=pcm48[3*i+2]=next[i];
  if(sceAudioOutOutput(port,pcm48)<0){outfail++;sceKernelDelayThread(20000);}
  now=(uint64_t)sceKernelGetSystemTimeWide();
  if(now-last>=1000000ULL){
   last=now;if(!bg4_write(BG4_ACTIVE,&now,sizeof now))break;
   console_logf("[sim] elapsed_ms=%u tx=%u ack=%u rx=%u gap=%u late=%u under=%u outfail=%u opusfail=%u udp_rtt_avg_ms=%u udp_rtt_max_ms=%u",
    (unsigned)((now-started)/1000),sent,acks,received,gaps,late,under,outfail,codec_fail,acks?(unsigned)(rtt_sum/acks):0,rtt_max);
  }
 }
done:
 if(port>=0)sceAudioOutReleasePort(port);
 if(fd>=0)close(fd);
 if(enc)opus_encoder_destroy(enc);
 if(dec)opus_decoder_destroy(dec);
 if(net)net_finish();
 console_logf("[sim] END tx=%u ack=%u rx=%u gaps=%u outfail=%u opusfail=%u",sent,acks,received,gaps,outfail,codec_fail);
}
