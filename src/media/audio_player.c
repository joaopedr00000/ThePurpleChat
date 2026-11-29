#include "media/audio_player.h"
#include "tls/https_get.h"
#include "net_common.h"
#include "console.h"
#include "model/settings.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include "voice/voice.h"
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/threadmgr.h>
#include <opus/opus.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define MAX_AUDIO_BYTES (8*1024*1024)
#define GRAIN 960
#define RATE 48000
#define MAX_FRAMES (RATE*60*30)
#define GET(v) __atomic_load_n(&(v),__ATOMIC_ACQUIRE)
#define SET(v,x) __atomic_store_n(&(v),(x),__ATOMIC_RELEASE)
static struct {
    char url[600],name[96],ca[256];
    int busy,stop,paused,status,pos,total,seek,volume,http,net_rc,port_rc;
} p;
static int visible;
enum { LOADING=1, PLAYING, FINISHED, BAD_FORMAT, NET_ERROR, PORT_ERROR };
static unsigned u16(const unsigned char *b){return b[0]|(unsigned)b[1]<<8;}
static unsigned u32(const unsigned char *b){return u16(b)|(unsigned)u16(b+2)<<16;}
static uint64_t u64(const unsigned char *b){return u32(b)|(uint64_t)u32(b+4)<<32;}
typedef struct {const unsigned char *data;unsigned frames,rate,ch;} wav_info;
static int wav_parse(const unsigned char *b,unsigned n,wav_info *w){
    if(n<12||memcmp(b,"RIFF",4)||memcmp(b+8,"WAVE",4))return 0;
    unsigned fmt=0,bits=0,align=0,bytes=0;
    memset(w,0,sizeof *w);
    for(unsigned at=12;at+8<=n;){
        unsigned z=u32(b+at+4),off=at+8;if(z>n-off)return 0;
        if(!memcmp(b+at,"fmt ",4)&&z>=16){fmt=u16(b+off);w->ch=u16(b+off+2);w->rate=u32(b+off+4);align=u16(b+off+12);bits=u16(b+off+14);}
        else if(!memcmp(b+at,"data",4)){w->data=b+off;bytes=z;}
        if(z==n-off)break;at=off+z+(z&1);
    }
    if(fmt!=1||bits!=16||(w->ch!=1&&w->ch!=2)||align!=w->ch*2||w->rate<8000||w->rate>96000||!w->data)return 0;
    w->frames=bytes/align;return w->frames>0;
}
typedef struct {const unsigned char *b;unsigned n,at,seg,ns,body,serial;int first,eof;uint64_t granule;const unsigned char *lace;} ogg;
static int page(ogg *o){
    if(o->at==o->n)return 0;if(o->n-o->at<27)return -1;
    const unsigned char *b=o->b+o->at;
    if(memcmp(b,"OggS",4)||b[4]!=0)return -1;
    unsigned ns=b[26],head=27+ns;if(head>o->n-o->at)return -1;
    unsigned body=0;for(unsigned i=0;i<ns;i++)body+=b[27+i];
    if(body>o->n-o->at-head)return -1;
    unsigned serial=u32(b+14);
    if(o->first){o->serial=serial;o->first=0;}else if(serial!=o->serial)return -1;
    o->granule=u64(b+6);o->lace=b+27;o->ns=ns;o->seg=0;o->body=o->at+head;o->at+=head+body;return 1;
}
static void ogg_reset(ogg *o,const unsigned char *b,unsigned n){memset(o,0,sizeof *o);o->b=b;o->n=n;o->first=1;}
static int packet(ogg *o,unsigned char *dst,unsigned cap){
    unsigned len=0;for(;;){
        if(o->seg==o->ns){int rc=page(o);if(rc<=0)return len?-1:rc;}
        while(o->seg<o->ns){unsigned z=o->lace[o->seg++];if(z>cap-len)return -1;memcpy(dst+len,o->b+o->body,z);o->body+=z;len+=z;if(z<255)return (int)len;}
    }
}
static int wait_ready(void){
    while(!GET(p.stop)&&GET(p.paused)&&GET(p.seek)<0)sceKernelDelayThread(20000);
    return !GET(p.stop);
}
static int output(int port,int16_t *pcm,unsigned n){
    int vol=GET(p.volume);
    for(unsigned i=0;i<n;i++)pcm[i]=(int16_t)((int)pcm[i]*vol/100);
    for(unsigned i=n;i<GRAIN;i++)pcm[i]=0;
    int rc=sceAudioOutOutput(port,pcm);if(rc<0){SET(p.port_rc,rc);console_logf("[audio-player] output failed 0x%08x",(unsigned)rc);}return rc>=0;
}
static int play_wav(int port,const wav_info *w){
    unsigned total=(unsigned)(((uint64_t)w->frames*RATE)/w->rate);
    if(total>MAX_FRAMES)total=MAX_FRAMES;SET(p.total,(int)(total/48));
    unsigned pos=0;int16_t buf[GRAIN] __attribute__((aligned(64)));
    while(!GET(p.stop)){
        if(!wait_ready())break;int seek=__atomic_exchange_n(&p.seek,-1,__ATOMIC_ACQ_REL);
        if(seek>=0){uint64_t target=(uint64_t)seek*48;pos=target>total?total:(unsigned)target;SET(p.pos,(int)(pos/48));SET(p.status,PLAYING);}
        if(pos>=total){SET(p.status,FINISHED);SET(p.paused,1);sceKernelDelayThread(20000);continue;}
        if(GET(p.paused))continue;
        unsigned count=total-pos;if(count>GRAIN)count=GRAIN;
        for(unsigned i=0;i<count;i++){
            unsigned frame=(unsigned)(((uint64_t)(pos+i)*w->rate)/RATE);const unsigned char *b=w->data+frame*w->ch*2;
            int v=(int16_t)u16(b);if(w->ch==2)v=(v+(int16_t)u16(b+2))/2;buf[i]=(int16_t)v;
        }
        if(!output(port,buf,count))return PORT_ERROR;pos+=count;SET(p.pos,(int)(pos/48));
    }return FINISHED;
}
static int play_ogg(int port,const unsigned char *b,unsigned n){
    // Only single-stream Ogg Opus, mono/stereo family 0. Bounded packet and PCM buffers.
    ogg o;ogg_reset(&o,b,n);unsigned char *pkt=malloc(65536);int16_t *pcm=malloc(5760*sizeof *pcm);
    if(!pkt||!pcm){free(pkt);free(pcm);return BAD_FORMAT;}
    int result=BAD_FORMAT,len=packet(&o,pkt,65536),err=0;
    if(len<19||memcmp(pkt,"OpusHead",8)||pkt[8]>15||(pkt[9]!=1&&pkt[9]!=2)||pkt[18]!=0)goto done;
    unsigned pre=u16(pkt+10);
    if((len=packet(&o,pkt,65536))<8||memcmp(pkt,"OpusTags",8))goto done;
    ogg begin=o,scan;ogg_reset(&scan,b,n);uint64_t last=0;
    while(page(&scan)>0){if(scan.granule!=UINT64_MAX)last=scan.granule;}
    unsigned total=last>pre?(unsigned)((last-pre)>MAX_FRAMES?MAX_FRAMES:last-pre):0;
    SET(p.total,(int)(total/48));
    OpusDecoder *dec=opus_decoder_create(RATE,1,&err);if(!dec||err!=OPUS_OK){if(dec)opus_decoder_destroy(dec);goto done;}
    unsigned decoded=0,played=0,target=0,fill=0;int16_t buf[GRAIN] __attribute__((aligned(64)));
    result=FINISHED;
    while(!GET(p.stop)){
        if(!wait_ready())break;int seek=__atomic_exchange_n(&p.seek,-1,__ATOMIC_ACQ_REL);
        if(seek>=0){o=begin;opus_decoder_ctl(dec,OPUS_RESET_STATE);decoded=played=fill=0;target=(unsigned)seek*48;if(total&&target>total)target=total;SET(p.pos,seek);SET(p.status,PLAYING);}
        if(GET(p.paused))continue;
        len=packet(&o,pkt,65536);
        if(len<0){result=BAD_FORMAT;break;}
        if(len==0||(total&&played>=total)){
            if(fill&&!GET(p.stop)){if(!output(port,buf,fill)){result=PORT_ERROR;break;}fill=0;}
            SET(p.status,FINISHED);SET(p.paused,1);continue;
        }
        int got=opus_decode(dec,pkt,len,pcm,5760,0);if(got<0){result=BAD_FORMAT;break;}
        for(int i=0;i<got&&!GET(p.stop);i++){
            if(decoded++<pre)continue;unsigned pos=decoded-pre-1;
            if(pos<target)continue;if((total&&pos>=total)||pos>=MAX_FRAMES)break;
            buf[fill++]=pcm[i];played=pos+1;
            if(fill==GRAIN){if(!output(port,buf,fill)){result=PORT_ERROR;goto enddec;}fill=0;SET(p.pos,(int)(played/48));if(GET(p.seek)>=0)break;}
        }
        if(played>=MAX_FRAMES){SET(p.status,FINISHED);SET(p.paused,1);}
    }
enddec:opus_decoder_destroy(dec);
done:free(pkt);free(pcm);return result;
}
static int worker(SceSize size,void *arg){
    (void)size;(void)arg;unsigned char *data=NULL;int n=0;long http=0;int result=NET_ERROR;
    net_lock();int rc=GET(p.stop)?-1:https_get_mbedtls(p.url,p.ca,&data,&n,&http,MAX_AUDIO_BYTES);net_unlock();
    SET(p.http,(int)http);SET(p.net_rc,rc);console_logf("[audio-player] download rc=%d HTTP=%ld bytes=%d",rc,http,n);
    if(rc||!data||n<1||GET(p.stop))goto done;
    wav_info wav;int iswav=wav_parse(data,(unsigned)n,&wav),isogg=n>=4&&!memcmp(data,"OggS",4);
    if(!iswav&&!isogg){console_logf("[audio-player] unsupported container bytes=%d",n);result=BAD_FORMAT;goto done;}
    console_logf("[audio-player] container=%s",iswav?"wav":"ogg");
    int port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,GRAIN,RATE,SCE_AUDIO_OUT_MODE_MONO);
    if(port<0){console_logf("[audio-player] MAIN open failed 0x%08x; trying BGM",(unsigned)port);port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM,GRAIN,RATE,SCE_AUDIO_OUT_MODE_MONO);}
    SET(p.port_rc,port);if(port<0){console_logf("[audio-player] BGM open failed 0x%08x",(unsigned)port);result=PORT_ERROR;goto done;}
    int vol[2]={SCE_AUDIO_VOLUME_0DB,SCE_AUDIO_VOLUME_0DB};sceAudioOutSetVolume(port,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);
    SET(p.status,PLAYING);
    result=iswav?play_wav(port,&wav):play_ogg(port,data,(unsigned)n);
    sceAudioOutReleasePort(port);
done:free(data);console_logf("[audio-player] stopped state=%d pos_ms=%d",result,GET(p.pos));SET(p.status,result);SET(p.busy,0);return sceKernelExitDeleteThread(0);
}
int audio_player_open(const char *url,const char *name,const char *ca){
    if(!url||!ca||GET(p.busy)||voice_active())return 0;
    // Only Discord attachment hosts; no user-controlled arbitrary URL fetch.
    if(strncmp(url,"https://cdn.discordapp.com/",27)&&strncmp(url,"https://media.discordapp.net/",29))return 0;
    if(strlen(url)>=sizeof p.url)return 0;
    snprintf(p.url,sizeof p.url,"%s",url);snprintf(p.name,sizeof p.name,"%s",name?name:"Audio");snprintf(p.ca,sizeof p.ca,"%s",ca);
    SET(p.stop,0);SET(p.paused,0);SET(p.pos,0);SET(p.total,0);SET(p.seek,-1);SET(p.volume,100);SET(p.http,0);SET(p.net_rc,0);SET(p.port_rc,0);SET(p.status,LOADING);SET(p.busy,1);
    SceUID t=sceKernelCreateThread("vd_audio_player",worker,0x50,0x10000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(t<0||sceKernelStartThread(t,0,NULL)<0){if(t>=0)sceKernelDeleteThread(t);SET(p.busy,0);return 0;}
    visible=1;return 1;
}
int audio_player_visible(void){return visible;}
void audio_player_close(void){visible=0;SET(p.stop,1);}
static void seek_ms(int ms){int t=GET(p.total);if(ms<0)ms=0;if(t>0&&ms>t)ms=t;SET(p.seek,ms);}
void audio_player_input(unsigned pressed){
    if(pressed&SCE_CTRL_CIRCLE){audio_player_close();return;}
    int st=GET(p.status);if(st!=PLAYING&&st!=FINISHED)return;
    if(pressed&SCE_CTRL_CROSS){if(st==FINISHED){seek_ms(0);SET(p.paused,0);}else SET(p.paused,!GET(p.paused));}
    if(pressed&SCE_CTRL_LEFT)seek_ms(GET(p.pos)-5000);
    if(pressed&SCE_CTRL_RIGHT)seek_ms(GET(p.pos)+5000);
    int v=GET(p.volume);if(pressed&SCE_CTRL_LTRIGGER)v-=5;if(pressed&SCE_CTRL_RTRIGGER)v+=5;if(v<0)v=0;if(v>100)v=100;SET(p.volume,v);
}
void audio_player_touch(int x,int y,int tap){
    if(!tap)return;if(x<130||x>830||y<85||y>459||(x>765&&y<140)){audio_player_close();return;}
    if(y>=244&&y<=286&&x>=170&&x<=790&&GET(p.total)>0){seek_ms((int)((int64_t)(x-170)*GET(p.total)/620));return;}
    if(y>=320&&y<388){if(x<365)audio_player_input(SCE_CTRL_LEFT);else if(x<595)audio_player_input(SCE_CTRL_CROSS);else audio_player_input(SCE_CTRL_RIGHT);}
    if(y>=398&&y<439&&x>=310&&x<=650)SET(p.volume,(x-310)*100/340);
}
void audio_player_draw(void){
    if(voice_active()){audio_player_close();return;}
    int st=GET(p.status),pos=GET(p.pos),total=GET(p.total),v=GET(p.volume);
    ui_rect(0,0,SCREEN_W,SCREEN_H,RGBA8(0,0,0,190));ui_rounded_rect(130,85,700,374,14,COL_SIDEBAR);
    ui_text_bold(155,105,FS_TITLE,COL_TEXT_BRIGHT,TR("Audio player","Reprodutor de áudio"));ui_text(790,105,FS_HEADER,COL_TEXT_MUTED,"X");
    ui_text_bold_clip(170,168,FS_HEADER,COL_TEXT_BRIGHT,p.name,620);
    const char *state=st==LOADING?TR("Downloading...","Baixando áudio..."):st==BAD_FORMAT?TR("Unsupported or invalid audio (WAV / Ogg Opus only)","Áudio inválido ou incompatível (WAV / Ogg Opus)"):st==NET_ERROR?TR("Download failed or file exceeds 8 MiB","Falha no download ou arquivo acima de 8 MiB"):st==PORT_ERROR?TR("Audio output unavailable","Saída de áudio indisponível"):st==FINISHED?TR("Finished","Concluído"):GET(p.paused)?TR("Paused","Pausado"):TR("Playing","Reproduzindo");
    ui_text_clip(170,207,FS_SMALL,COL_TEXT_MUTED,state,620);
    if(st==NET_ERROR||st==PORT_ERROR){char err[80];if(st==NET_ERROR)snprintf(err,sizeof err,"HTTP %d / TLS rc %d",GET(p.http),GET(p.net_rc));else snprintf(err,sizeof err,"AudioOut 0x%08x",(unsigned)GET(p.port_rc));ui_text_clip(170,230,FS_TINY,COL_RED,err,620);}
    ui_rounded_rect(170,255,620,12,6,COL_ELEVATED);if(total>0&&pos>0){int f=(int)((int64_t)pos*620/total);if(f>620)f=620;ui_rounded_rect(170,255,f,12,6,COL_BLURPLE);}
    char t[64];snprintf(t,sizeof t,"%02d:%02d / %02d:%02d",pos/60000,pos/1000%60,total/60000,total/1000%60);ui_text(170,280,FS_SMALL,COL_TEXT_MUTED,t);
    const char *labels[]={ "-5s", (st==FINISHED||GET(p.paused))?TR("Play","Reproduzir"):TR("Pause","Pausar"), "+5s" };
    for(int i=0;i<3;i++){int x=170+i*210;ui_rounded_rect(x,324,200,55,8,i==1?COL_BLURPLE:COL_ELEVATED);ui_text_bold(x+100-ui_text_bold_w(FS_BODY,labels[i])/2,340,FS_BODY,COL_WHITE,labels[i]);}
    char gain[48];snprintf(gain,sizeof gain,"Vol %d%%",v);ui_text(170,410,FS_SMALL,COL_TEXT_BRIGHT,gain);ui_rounded_rect(310,414,340,10,5,COL_ELEVATED);if(v)ui_rounded_rect(310,414,340*v/100,10,5,COL_BLURPLE);
    ui_text_clip(170,440,FS_TINY,COL_TEXT_MUTED,TR("X: play/pause  O: close  L/R: volume","X: reproduzir/pausar  O: fechar  L/R: volume"),620);
}
