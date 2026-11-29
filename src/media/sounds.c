#include "media/sounds.h"
#include "model/settings.h"
#include "console.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>

// PCM signed little-endian mono, 48 kHz, padded to a 20 ms grain.
// One low-priority worker owns the port; never block gateway/render/voice threads.
#define GRAIN 960
static const char *names[SOUND_COUNT]={"mute","unmute","message","join","leave","ring","ringback"};
static unsigned pending,ringing,ringback,ready;
static unsigned last_message;
static int sound_worker(SceSize args,void *arg){
    (void)args;(void)arg;
    int port=-1,fd=-1,event=-1;
    unsigned mask=0,missing=0;
    static int16_t pcm[2][GRAIN] __attribute__((aligned(64)));
    unsigned bank=0;
    for(;;){
        mask|=__atomic_exchange_n(&pending,0,__ATOMIC_ACQ_REL);
        if(__atomic_load_n(&g_settings.mute_message_sounds,__ATOMIC_RELAXED)){
            mask&=~(1u<<SOUND_MESSAGE);
            if(event==SOUND_MESSAGE){if(fd>=0)sceIoClose(fd);fd=-1;event=-1;}
        }
        if((event==SOUND_RING&&(!__atomic_load_n(&ringing,__ATOMIC_ACQUIRE)||mask))||(event==SOUND_RINGBACK&&(!__atomic_load_n(&ringback,__ATOMIC_ACQUIRE)||mask))){
            if(fd>=0)sceIoClose(fd);fd=-1;event=-1;
        }
        if(fd<0){
            event=-1;
            for(int i=SOUND_LEAVE;i>=0;i--)if(mask&(1u<<i)){event=i;mask&=~(1u<<i);break;}
            if(event<0&&__atomic_load_n(&ringing,__ATOMIC_ACQUIRE)&&!(missing&(1u<<SOUND_RING)))event=SOUND_RING;
            if(event<0&&__atomic_load_n(&ringback,__ATOMIC_ACQUIRE)&&!(missing&(1u<<SOUND_RINGBACK)))event=SOUND_RINGBACK;
            if(event<0){if(port>=0){sceAudioOutOutput(port,NULL);sceAudioOutReleasePort(port);port=-1;}sceKernelDelayThread(20000);continue;}
            char path[128];snprintf(path,sizeof path,"app0:data/sounds/%s.pcm",names[event]);
            fd=sceIoOpen(path,SCE_O_RDONLY,0);
            if(fd<0){
                snprintf(path,sizeof path,"ux0:data/tpc-demo/media/sounds/%s.pcm",names[event]);
                fd=sceIoOpen(path,SCE_O_RDONLY,0);
            }
            if(fd<0){if(!(missing&(1u<<event)))console_logf("[sounds] missing %s",names[event]);missing|=1u<<event;event=-1;continue;}
        }
        if(port<0){
            port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,GRAIN,48000,SCE_AUDIO_OUT_MODE_MONO);
            if(port<0){sceIoClose(fd);fd=-1;event=-1;sceKernelDelayThread(100000);continue;}
            int vol[2]={SCE_AUDIO_VOLUME_0DB,SCE_AUDIO_VOLUME_0DB};
            sceAudioOutSetVolume(port,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,vol);
        }
        int16_t *p=pcm[bank++&1];int n=sceIoRead(fd,p,sizeof pcm[0]);
        if(n<=0){sceIoClose(fd);fd=-1;event=-1;continue;}
        if(n<(int)sizeof pcm[0])memset((unsigned char*)p+n,0,sizeof pcm[0]-n);
        // Notifications use a separate port and never boost above their source level.
        int gain=__atomic_load_n(&g_settings.output_gain,__ATOMIC_RELAXED);if(gain>100)gain=100;if(gain<0)gain=0;
        for(int i=0;i<GRAIN;i++)p[i]=(int16_t)((int)p[i]*gain/100);
        if(sceAudioOutOutput(port,p)<0){sceIoClose(fd);fd=-1;event=-1;sceAudioOutReleasePort(port);port=-1;sceKernelDelayThread(20000);}
    }
    return 0;
}
void sounds_init(void){
    if(__atomic_load_n(&ready,__ATOMIC_ACQUIRE))return;
    SceUID th=sceKernelCreateThread("discord_sounds",sound_worker,0x60,0x10000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(th<0)return;
    if(sceKernelStartThread(th,0,NULL)<0){sceKernelDeleteThread(th);return;}
    __atomic_store_n(&ready,1,__ATOMIC_RELEASE);
}
void sounds_play(sound_event event){
    if(event<0||event>=SOUND_RING||!__atomic_load_n(&ready,__ATOMIC_ACQUIRE))return;
    if(event==SOUND_MESSAGE){
        if(__atomic_load_n(&g_settings.mute_message_sounds,__ATOMIC_RELAXED))return;
        unsigned now=(unsigned)(sceKernelGetProcessTimeWide()/1000ULL);
        unsigned prev=__atomic_load_n(&last_message,__ATOMIC_RELAXED);
        if(prev&&now-prev<900)return;
        __atomic_store_n(&last_message,now,__ATOMIC_RELAXED);
    }
    __atomic_fetch_or(&pending,1u<<event,__ATOMIC_RELEASE);
}
void sounds_ring(int active){__atomic_store_n(&ringing,!!active,__ATOMIC_RELEASE);}

void sounds_ringback(int active){__atomic_store_n(&ringback,!!active,__ATOMIC_RELEASE);}
