/* SPDX-License-Identifier: MIT -- CangacoDev BR.
 * QuickMenuReborn client. No direct PAF hooks or firmware offsets.
 * ABI from Ibrahim778/QuickMenuReborn (MIT); only documented functions.
 * This button tests the resident Bridge, not a live Discord call. */
#include "common.h"
#include "foreground.h"
#include <psp2/kernel/sysmem.h>
#define LOG PARTY_DIR "/quickmenu-" TPC_LAB_VERSION ".log"
#define EARLY "ur0:tai/TPC-quickmenu-" TPC_LAB_VERSION ".log"
#define TONE PARTY_DIR "/tone.request"
#define SEP "tpc_voice_lab_separator"
#define BTN "tpc_voice_lab_tone"
typedef void (*QmrEvent)(const char *,SceInt32,SceInt32,void *);
typedef void (*QmrLoad)(const char *);
extern void *QuickMenuRebornRegisterWidget(const char *,const char *,int);
extern int QuickMenuRebornUnregisterWidget(const char *);
extern int QuickMenuRebornSeparator(const char *,float);
extern int QuickMenuRebornRemoveSeparator(const char *);
extern int QuickMenuRebornSetWidgetSize(const char *,float,float,float,float);
extern int QuickMenuRebornSetWidgetColor(const char *,float,float,float,float);
extern int QuickMenuRebornSetWidgetLabel(const char *,const char *);
extern int QuickMenuRebornAssignOnLoadHandler(QmrLoad,const char *);
extern int QuickMenuRebornRegisterEventHanlder(const char *,SceInt32,QmrEvent,void *);
/* Keep an initialized writable segment in this otherwise BSS-only module. */
static volatile int separator=-1,button=-1;
#define BG "ux0:data/discord/background"
#define REQ BG "/request.bin"
#define READY BG "/shell-loader-ready"
#define ACTIVE BG "/active"
#define MEDIA BG "/media-ready"
#define STOP BG "/stop"
#define FAILED BG "/failed"
static SceUID loader=-1;
static int attempted=0,loader_state=0;
static void state_log(const char *msg){party_write(EARLY,msg);party_log(LOG,msg);}
static int fresh_request(void){
    struct {uint32_t magic,mic;uint64_t issued;} h;
    SceUID f=sceIoOpen(REQ,SCE_O_RDONLY,0);if(f<0)return 0;
    int n=sceIoRead(f,&h,sizeof h);sceIoClose(f);
    uint64_t now=sceKernelGetSystemTimeWide();
    return n==sizeof h&&h.magic==0x54424736u&&h.mic<=1&&now>=h.issued&&now-h.issued<30000000ULL;
}
static void fail_request(const char *msg){
    state_log(msg);sceIoRemove(REQ);party_write(FAILED,"1");
}
static int load_voice(SceSize argc,void *args){
    (void)argc;(void)args;
    sceIoMkdir("ux0:data/discord",0777);sceIoMkdir(BG,0777);
    sceIoRemove(READY);sceIoRemove(REQ);sceIoRemove(ACTIVE);sceIoRemove(MEDIA);sceIoRemove(TPC_FG_FILE);sceIoRemove(TPC_FG_TRANSFER);
    party_write(READY,TPC_LAB_VERSION);
    state_log("[loader] ready for real Discord voice handoff\n");
    while(__atomic_load_n(&loader_state,__ATOMIC_ACQUIRE)){
        if(fresh_request()){
            if(attempted){fail_request("[loader] voice module already attempted this boot; reboot required\n");}
            else {
                sceKernelDelayThread(3000000);
                if(fresh_request()&&!party_exists(STOP)){
                    SceKernelFreeMemorySizeInfo mem;sceClibMemset(&mem,0,sizeof mem);mem.size=sizeof mem;
                    int rc=sceKernelGetFreeMemorySize(&mem);char msg[160];
                    sceClibSnprintf(msg,sizeof msg,"[loader] preflight rc=%08x user=%d\n",(unsigned)rc,mem.size_user);state_log(msg);
                    if(rc<0||mem.size_user<24*1024*1024){fail_request("[loader] insufficient free USER_RW for real voice core (24 MiB floor)\n");}
                    else{
                        attempted=1;
                        int status=0;
                        int mod=sceKernelLoadStartModule("ur0:tai/VitaPartyVoice.suprx",0,NULL,0,NULL,&status);
                        sceClibSnprintf(msg,sizeof msg,"[loader] voice load=%08x start=%08x\n",(unsigned)mod,(unsigned)status);state_log(msg);
                        if(mod<0||status<0)fail_request("[loader] voice module rejected\n");
                        else {
                            for(int j=0;j<60&&party_exists(REQ)&&!party_exists(FAILED);j++)sceKernelDelayThread(100000);
                            if(party_exists(REQ))fail_request("[loader] core did not consume request\n");
                        }
                    }
                }
            }
        }else if(party_exists(REQ))sceIoRemove(REQ);
        sceKernelDelayThread(500000);
    }
    sceIoRemove(READY);return 0;
}
static void on_load(const char *id){
    int fg=tpc_fg_status();
    const char *label=party_exists(MEDIA)?"Discord - End voice call":party_exists(ACTIVE)||fresh_request()?"Discord - Stop connecting":fg==2?"Discord - Transfer call (close menu)":fg==1?"Discord - Connecting in app":party_exists(FAILED)?"Discord - Voice failed (log)":"Discord - No active call";
    QuickMenuRebornSetWidgetLabel(id,label);
}
static void on_press(const char *id,SceInt32 hash,SceInt32 event,void *user){
    (void)hash;(void)event;(void)user;
    if(party_exists(ACTIVE)||fresh_request()){
        int rc=party_write(STOP,"1");
        QuickMenuRebornSetWidgetLabel(id,rc>=0?"Discord - Ending call":"Discord - Stop failed");
    }else if(tpc_fg_status()==2){int ok=tpc_fg_transfer_request();state_log(ok?"[menu] foreground transfer requested\n":"[menu] transfer request failed\n");QuickMenuRebornSetWidgetLabel(id,ok?"Discord - Close menu to transfer":"Discord - Transfer request failed");}
    else on_load(id);
}
static void cleanup(void){
    if(button){QuickMenuRebornUnregisterWidget(BTN);button=0;}
    if(separator){QuickMenuRebornRemoveSeparator(SEP);separator=0;}
}
int module_start(SceSize argc,const void *args){
    (void)argc;(void)args;
    separator=0;button=0;
    if(party_boot(EARLY,LOG,"quickmenu-qmr")<0)return SCE_KERNEL_START_FAILED;
    /* V2.5 source declares int but does not return values on these paths.
       Do not mistake indeterminate registers for a failure. */
    QuickMenuRebornSeparator(SEP,20.0f);
    separator=1;
    if(!QuickMenuRebornRegisterWidget(BTN,NULL,0))goto fail;
    button=1;
    QuickMenuRebornSetWidgetSize(BTN,520,75,0,0);
    QuickMenuRebornSetWidgetColor(BTN,1,1,1,1);
    QuickMenuRebornSetWidgetLabel(BTN,"Discord - No active call");
    QuickMenuRebornAssignOnLoadHandler(on_load,BTN);
    QuickMenuRebornRegisterEventHanlder(BTN,0x10000008,on_press,NULL);
    __atomic_store_n(&loader_state,1,__ATOMIC_RELEASE);
    loader=sceKernelCreateThread("TPCVoiceLoader",load_voice,0x10000100,0x8000,0,0,NULL);
    if(loader<0||sceKernelStartThread(loader,0,NULL)<0){if(loader>=0)sceKernelDeleteThread(loader);loader=-1;__atomic_store_n(&loader_state,0,__ATOMIC_RELEASE);state_log("[loader] thread failed\n");}
    party_write(EARLY,"[menu] QMR widget registered; waiting for menu open\n");
    return SCE_KERNEL_START_SUCCESS;
fail:
    cleanup();party_write(EARLY,"[menu] QMR widget registration failed\n");
    return SCE_KERNEL_START_FAILED;
}
int module_stop(SceSize argc,const void *args){(void)argc;(void)args;__atomic_store_n(&loader_state,0,__ATOMIC_RELEASE);if(loader>=0){SceUInt timeout=2000000;if(sceKernelWaitThreadEnd(loader,NULL,&timeout)<0)return SCE_KERNEL_STOP_FAIL;sceKernelDeleteThread(loader);}cleanup();return SCE_KERNEL_STOP_SUCCESS;}
