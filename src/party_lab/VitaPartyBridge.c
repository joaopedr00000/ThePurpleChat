/* SPDX-License-Identifier: MIT -- CangacoDev BR.
 * Lab 1: no account, network, microphone, or system hooks. */
#include "common.h"
#include <psp2/audioout.h>
#include <psp2/audioin.h>
#include <psp2/kernel/sysmem.h>
#define LOG PARTY_DIR "/bridge.log"
#define TONE PARTY_DIR "/tone.request"
#define STOP PARTY_DIR "/bridge.stop"
#define DELAYED PARTY_DIR "/tone-delayed.request"
#define FRAME_SAMPLES 960
/* Allocated with module data at load, not a new USER_RW block during a game. */
static int16_t pcm[FRAME_SAMPLES] __attribute__((aligned(64)));
static int delayed_test;
static SceUID worker=-1;
static unsigned running;
static void memory_snapshot(const char *stage) {
    SceKernelFreeMemorySizeInfo m;sceClibMemset(&m,0,sizeof m);m.size=sizeof m;
    int rc=sceKernelGetFreeMemorySize(&m);char line[256];
    sceClibSnprintf(line,sizeof line,"[bridge] %s t_us=%llu free_rc=%08x user=%d cdram=%d phycont=%d\n",stage,(unsigned long long)sceKernelGetSystemTimeWide(),(unsigned)rc,m.size_user,m.size_cdram,m.size_phycont);
    party_log(LOG,line);
}
/* Observation only: never change system mute, route, or adoption. */
static void audio_snapshot(const char *stage){
    int mute=sceAudioInGetStatus(SCE_AUDIO_IN_GETSTATUS_MUTE);
    int adopted=sceAudioOutGetAdopt(SCE_AUDIO_OUT_PORT_TYPE_VOICE);
    char line[160];
    sceClibSnprintf(line,sizeof line,"[bridge] %s native_mic_mute=%d voice_adopt=%d\n",stage,mute,adopted);
    party_log(LOG,line);
}
static void tone(void) {
    memory_snapshot("before_audio");
    int port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_VOICE,FRAME_SAMPLES,48000,SCE_AUDIO_OUT_MODE_MONO);
    char line[128];sceClibSnprintf(line,sizeof line,"[bridge] VOICE open=%08x static_pcm_bytes=%u\n",(unsigned)port,(unsigned)sizeof pcm);party_log(LOG,line);
    if(port<0)goto done;
    int len=sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_LEN);
    int rate=sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_FREQ);
    int mode=sceAudioOutGetConfig(port,SCE_AUDIO_OUT_CONFIG_TYPE_MODE);
    sceClibSnprintf(line,sizeof line,"[bridge] actual PCM len=%d rate=%d mode=%d\n",len,rate,mode);party_log(LOG,line);
    if(len!=FRAME_SAMPLES||rate!=48000||mode!=SCE_AUDIO_OUT_MODE_MONO)goto done;
    audio_snapshot("voice_open");
    unsigned phase=0,frames=0;int rc=0;
    /* Quiet 440Hz triangular wave, 5 seconds maximum, no live mic. */
    for(unsigned f=0;f<250&&__atomic_load_n(&running,__ATOMIC_ACQUIRE)&&!party_exists(STOP);f++){
        for(unsigned j=0;j<FRAME_SAMPLES;j++){
            int x=(int)phase;int tri=x<24000?x:48000-x;
            pcm[j]=(int16_t)((tri-12000)/12);
            phase+=440;if(phase>=48000)phase-=48000;
        }
        rc=sceAudioOutOutput(port,pcm);if(rc<0)break;frames++;
    }
    sceClibSnprintf(line,sizeof line,"[bridge] tone frames=%u rc=%08x\n",frames,(unsigned)rc);party_log(LOG,line);
done:
    if(port>=0)sceAudioOutReleasePort(port);
    memory_snapshot("after_audio");audio_snapshot("voice_closed");
}
static int loop(SceSize args,void *arg) {
    (void)args;(void)arg;
    uint64_t start=sceKernelGetSystemTimeWide(),next=0;
    int armed=delayed_test;
    if(armed)party_log(LOG,"[bridge] explicit delayed tone armed for +45s\n");
    while(__atomic_load_n(&running,__ATOMIC_ACQUIRE)&&!party_exists(STOP)){
        uint64_t now=sceKernelGetSystemTimeWide();
        /* Resident until explicit stop/reboot. Keep a bounded idle footprint. */
        if(now>=next){memory_snapshot("heartbeat");audio_snapshot("heartbeat");next=now+30000000ULL;}
        if(armed&&now-start>=45000000ULL){
            armed=0;party_log(LOG,"[bridge] delayed test triggered\n");tone();
        }else if(party_exists(TONE)){
            int rc=sceIoRemove(TONE);char msg[96];
            sceClibSnprintf(msg,sizeof msg,"[bridge] manual tone request consume=%08x\n",(unsigned)rc);party_log(LOG,msg);
            if(rc>=0){armed=0;tone();}
        }
        sceKernelDelayThread(500000);
    }
    memory_snapshot("worker_exit");return 0;
}
int module_start(SceSize argc,const void *args) {
    (void)argc;(void)args;
    const char *early="ur0:tai/TPC-bridge-boot.log";
    if(party_boot(early,LOG,"bridge")<0)return SCE_KERNEL_START_FAILED;
    if(party_exists(STOP)){party_write(early,"[bridge] stopped by bridge.stop\n");return SCE_KERNEL_START_FAILED;}
    /* Never consume a stale request from an earlier boot. */
    sceIoRemove(TONE);
    delayed_test=party_exists(DELAYED)&&sceIoRemove(DELAYED)>=0;
    party_log(LOG,"[bridge] Lab start (" TPC_LAB_VERSION ", resident, mic OFF, static PCM)\n");
    __atomic_store_n(&running,1,__ATOMIC_RELEASE);
    worker=sceKernelCreateThread("TPCPartyLab",loop,0x10000100,0x8000,0,0,NULL);
    char status[128];sceClibSnprintf(status,sizeof status,"[bridge] create thread=%08x\n",(unsigned)worker);party_write(early,status);
    if(worker<0)return SCE_KERNEL_START_FAILED;
    int start=sceKernelStartThread(worker,0,NULL);
    sceClibSnprintf(status,sizeof status,"[bridge] start thread=%08x\n",(unsigned)start);party_write(early,status);
    if(start<0){sceKernelDeleteThread(worker);worker=-1;return SCE_KERNEL_START_FAILED;}
    return SCE_KERNEL_START_SUCCESS;
}
int module_stop(SceSize argc,const void *args){
    (void)argc;(void)args;__atomic_store_n(&running,0,__ATOMIC_RELEASE);
    if(worker>=0){SceUInt timeout=2000000;if(sceKernelWaitThreadEnd(worker,NULL,&timeout)<0)return SCE_KERNEL_STOP_FAIL;sceKernelDeleteThread(worker);worker=-1;}
    party_log(LOG,"[bridge] stopped\n");return SCE_KERNEL_STOP_SUCCESS;
}
