/* SPDX-License-Identifier: MIT -- CangacoDev BR.
 * QuickMenuReborn client. No direct PAF hooks or firmware offsets.
 * ABI from Ibrahim778/QuickMenuReborn (MIT); only documented functions.
 * This button tests the resident Bridge, not a live Discord call. */
#include "common.h"
#include "foreground.h"
#include "handoff_auth.h"
#include "vitaparty_presence.h"
#include <psp2/kernel/sysmem.h>
#define LOG PARTY_DIR "/quickmenu-" TPC_LAB_VERSION ".log"
#define EARLY "ur0:tai/TPC-quickmenu-" TPC_LAB_VERSION ".log"
#define TONE PARTY_DIR "/tone.request"
#define SEP "tpc_voice_lab_separator"
#define BTN "tpc_voice_lab_tone"
#define PROBE_BTN "vitaparty_shared_ram_probe"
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
static volatile int separator=-1,button=-1,probe_button=-1;
static unsigned probe_owner;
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
static int read_offer(tpc_auth_header *h){
    SceUID f=sceIoOpen(REQ,SCE_O_RDONLY,0);if(f<0)return 0;
    int n=sceIoRead(f,h,sizeof *h);sceIoClose(f);
    uint64_t now=sceKernelGetSystemTimeWide();
    return n==sizeof *h&&h->magic==TPC_BG_MAGIC&&h->mic<=1&&now>=h->issued&&now-h->issued<30000000ULL&&tpc_auth_name_valid(h->auth_name);
}
static int fresh_request(void){tpc_auth_header h;return read_offer(&h);}
static void fail_request(const char *msg,const char *reason){state_log(msg);party_write(FAILED,reason);sceIoRemove(REQ);}
static int receive_offer(const tpc_auth_header *h,tpc_auth_payload *auth){
    SceUID block=sceKernelOpenMemBlock(h->auth_name,TPC_AUTH_OPEN_FLAGS);
    if(block<0){char msg[100];sceClibSnprintf(msg,sizeof msg,"[loader] RAM open rc=%08x\n",(unsigned)block);state_log(msg);return -1;}
    void *base=NULL;int ok=0;
    int base_rc=sceKernelGetMemBlockBase(block,&base);char diag[128];
    if(base_rc>=0&&base){
        SceKernelMemBlockInfo info;sceClibMemset(&info,0,sizeof info);info.size=sizeof info;
        int info_rc=sceKernelGetMemBlockInfoByAddr(base,&info);
        sceClibSnprintf(diag,sizeof diag,"[loader] RAM info rc=%08x size=%u\n",(unsigned)info_rc,(unsigned)info.mappedSize);state_log(diag);
        if(info_rc>=0&&info.mappedSize>=sizeof(tpc_auth_block)){
            tpc_auth_block *p=base;
            if(tpc_auth_state(p)==TPC_AUTH_OFFER&&p->magic==TPC_AUTH_MAGIC&&p->issued==h->issued&&tpc_auth_token_valid(p->token)){
                auth->issued=h->issued;sceClibMemcpy(auth->token,p->token,sizeof auth->token);
                tpc_auth_wipe(p->token,sizeof p->token);tpc_auth_set(p,TPC_AUTH_ACK);
                state_log("[loader] RAM offer acknowledged\n");
                uint64_t until=h->issued+25000000ULL;
                while(sceKernelGetSystemTimeWide()<until&&tpc_auth_state(p)==TPC_AUTH_ACK&&!party_exists(STOP))sceKernelDelayThread(50000);
                if(tpc_auth_state(p)==TPC_AUTH_COMMIT&&!party_exists(STOP)){tpc_auth_set(p,TPC_AUTH_TAKEN);ok=1;}
                else tpc_auth_set(p,TPC_AUTH_CANCEL);
            }
        }
    }
    if(base_rc<0||!base){sceClibSnprintf(diag,sizeof diag,"[loader] RAM base rc=%08x\n",(unsigned)base_rc);state_log(diag);}
    sceKernelCloseMemBlock(block);if(!ok)tpc_auth_wipe(auth,sizeof *auth);
    return ok;
}
static int fluxer_presence(vp_presence *p){
    SceUID f=sceIoOpen(VP_FLUX_PRESENCE,SCE_O_RDONLY,0);if(f<0)return 0;
    int n=sceIoRead(f,p,sizeof *p);char extra;int e=sceIoRead(f,&extra,1);sceIoClose(f);
    return n==sizeof *p&&e==0&&vp_presence_valid(p,sceKernelGetSystemTimeWide())?p->state:0;
}
static unsigned current_owner(void){vp_presence p;return vp_owner(tpc_fg_status(),fluxer_presence(&p));}
static const char *owner_name(unsigned owner){return owner==VP_DISCORD?"Discord":owner==VP_FLUXER?"Fluxer":"baseline";}
static void shared_sample(unsigned owner,int sec,int allocation){
    SceKernelFreeMemorySizeInfo m;sceClibMemset(&m,0,sizeof m);m.size=sizeof m;
    int rc=sceKernelGetFreeMemorySize(&m);vp_presence p;int flux=fluxer_presence(&p);char line[260];
    sceClibSnprintf(line,sizeof line,"[shared] owner=%s elapsed=%ds shell_rc=%08x user=%d cdram=%d phycont=%d discord=%d fluxer=%d\n",owner_name(owner),sec,(unsigned)rc,m.size_user,m.size_cdram,m.size_phycont,tpc_fg_status(),flux);state_log(line);
    if(flux){sceClibSnprintf(line,sizeof line,"[shared] Fluxer foreground rc=%08x user=%d cdram=%d phycont=%d\n",(unsigned)p.rc,p.user,p.cdram,p.phycont);state_log(line);}
    if(allocation){
        SceUID block=sceKernelAllocMemBlock("VPSharedProbe",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,64*1024,NULL);
        int fr=block>=0?sceKernelFreeMemBlock(block):0;
        sceClibSnprintf(line,sizeof line,"[shared] temporary 64KiB allocation rc=%08x free=%08x\n",(unsigned)block,(unsigned)fr);state_log(line);
    }
}
static int load_voice(SceSize argc,void *args){
    (void)argc;(void)args;
    sceIoMkdir("ux0:data/discord",0777);sceIoMkdir(BG,0777);
    sceIoRemove(READY);sceIoRemove(REQ);sceIoRemove(ACTIVE);sceIoRemove(MEDIA);sceIoRemove(TPC_FG_FILE);sceIoRemove(TPC_FG_TRANSFER);
    party_write(READY,TPC_LAB_VERSION);
    state_log("[loader] ready for RAM-authorized voice handoff\n");
    uint64_t probe_start=0;unsigned sample=0;
    const unsigned times[]={0,5,15,30,60};
    while(__atomic_load_n(&loader_state,__ATOMIC_ACQUIRE)){
        unsigned owner=__atomic_load_n(&probe_owner,__ATOMIC_ACQUIRE);
        if(owner){
            if(party_exists(ACTIVE)||fresh_request()){
                state_log("[shared] probe cancelled for active/transfer session\n");
                __atomic_store_n(&probe_owner,0,__ATOMIC_RELEASE);probe_start=0;sample=0;
            }else {
                uint64_t now=sceKernelGetSystemTimeWide();
                if(!probe_start){probe_start=now;sample=0;}
                if(sample<5&&now-probe_start>=(uint64_t)times[sample]*1000000ULL){
                    shared_sample(owner,times[sample],sample==0||sample==4);
                    if(++sample==5){state_log("[shared] diagnostic complete; no call transferred\n");__atomic_store_n(&probe_owner,0,__ATOMIC_RELEASE);probe_start=0;sample=0;}
                }
            }
        }else {probe_start=0;sample=0;}
        tpc_auth_header h;
        if(read_offer(&h)){
            if(attempted)fail_request("[loader] voice module already attempted this boot; reboot required\n","B");
            else {
                char msg[160];int ready=0,cancelled=0;
                /* The USER_RW query is local to SceShell, not the foreground app.
                   Retry transient pressure within the foreground's 10 s ACK deadline. */
                for(int i=0;i<6;i++){
                    if(!fresh_request()||party_exists(STOP)){cancelled=1;break;}
                    SceKernelFreeMemorySizeInfo mem;sceClibMemset(&mem,0,sizeof mem);mem.size=sizeof mem;
                    int rc=sceKernelGetFreeMemorySize(&mem);
                    sceClibSnprintf(msg,sizeof msg,"[loader] preflight %d rc=%08x user=%d cdram=%d phycont=%d\n",i+1,(unsigned)rc,mem.size_user,mem.size_cdram,mem.size_phycont);state_log(msg);
                    if(rc>=0&&mem.size_user>=24*1024*1024){ready=1;break;}
                    if(i<5)sceKernelDelayThread(250000);
                }
                if(cancelled||!fresh_request()||party_exists(STOP))fail_request("[loader] transfer cancelled during memory preflight\n","T");
                else if(!ready){
                    /* Small, temporary diagnostic only. Never substitute a successful
                       64 KiB allocation for the voice core's 24 MiB safety floor. */
                    SceUID probe=sceKernelAllocMemBlock("TPCMemProbe",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,64*1024,NULL);
                    int freed=probe>=0?sceKernelFreeMemBlock(probe):0;
                    sceClibSnprintf(msg,sizeof msg,"[loader] USER_RW 64 KiB probe rc=%08x free=%08x\n",(unsigned)probe,(unsigned)freed);state_log(msg);
                    fail_request("[loader] USER_RW safety floor not met (24 MiB); call kept\n","M");
                }
                else {
                    tpc_auth_payload auth;sceClibMemset(&auth,0,sizeof auth);
                    int accepted=receive_offer(&h,&auth);
                    if(accepted<=0)fail_request("[loader] RAM authorization failed or cancelled\n",accepted<0?"O":"A");
                    else {
                        sceKernelDelayThread(1000000);
                        if(fresh_request()&&!party_exists(STOP)){
                            attempted=1;int status=0;
                            int mod=sceKernelLoadStartModule("ur0:tai/VitaPartyVoice.suprx",sizeof auth,&auth,0,NULL,&status);
                            tpc_auth_wipe(&auth,sizeof auth);
                            sceClibSnprintf(msg,sizeof msg,"[loader] voice load=%08x start=%08x\n",(unsigned)mod,(unsigned)status);state_log(msg);
                            if(mod<0||status<0)fail_request("[loader] voice module rejected\n","L");
                            else {for(int j=0;j<60&&party_exists(REQ)&&!party_exists(FAILED);j++)sceKernelDelayThread(100000);if(party_exists(REQ))fail_request("[loader] core did not consume request\n","C");}
                        }else fail_request("[loader] transfer expired or stopped\n","T");
                    }
                    tpc_auth_wipe(&auth,sizeof auth);
                }
            }
        }else if(party_exists(REQ))sceIoRemove(REQ);
        sceKernelDelayThread(500000);
    }
    sceIoRemove(READY);return 0;
}
static void on_load(const char *id){
    int fg=tpc_fg_status();vp_presence p;int flux=fluxer_presence(&p);
    const char *label=party_exists(MEDIA)?"Discord - End voice call":party_exists(ACTIVE)||fresh_request()?"Discord - Stop connecting":fg&&flux?"VitaParty - Conflicting apps":flux?"Fluxer - RAM test only":fg==2?"Discord - Transfer call (close menu)":fg==1?"Discord - Connecting in app":party_exists(FAILED)?"Discord - Voice failed (log)":"Discord - No active call";
    QuickMenuRebornSetWidgetLabel(id,label);
}
static void on_press(const char *id,SceInt32 hash,SceInt32 event,void *user){
    (void)hash;(void)event;(void)user;
    if(party_exists(ACTIVE)||fresh_request()){
        int rc=party_write(STOP,"1");
        QuickMenuRebornSetWidgetLabel(id,rc>=0?"Discord - Ending call":"Discord - Stop failed");
    }else if(tpc_fg_status()==2&&current_owner()==VP_DISCORD){int ok=tpc_fg_transfer_request();state_log(ok?"[menu] foreground transfer requested\n":"[menu] transfer request failed\n");QuickMenuRebornSetWidgetLabel(id,ok?"Discord - Close menu to transfer":"Discord - Transfer request failed");}
    else on_load(id);
}
static void probe_load(const char *id){
    unsigned owner=current_owner();
    const char *label=__atomic_load_n(&probe_owner,__ATOMIC_ACQUIRE)?"VitaParty - Measuring RAM":party_exists(ACTIVE)||fresh_request()?"VitaParty - Call busy":owner==VP_FLUXER?"VitaParty - Test Fluxer RAM":owner==VP_DISCORD?"VitaParty - Test Discord RAM":owner==VP_BASELINE?"VitaParty - Test baseline RAM":"VitaParty - Close other app";
    QuickMenuRebornSetWidgetLabel(id,label);
}
static void probe_press(const char *id,SceInt32 hash,SceInt32 event,void *user){
    (void)hash;(void)event;(void)user;
    unsigned owner=current_owner(),expected=0;
    if(owner&&__atomic_load_n(&loader_state,__ATOMIC_ACQUIRE)&&!party_exists(ACTIVE)&&!fresh_request()&&__atomic_compare_exchange_n(&probe_owner,&expected,owner,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
        state_log("[shared] explicitly requested RAM diagnostic\n");
    }
    probe_load(id);
}
static void cleanup(void){
    if(probe_button){QuickMenuRebornUnregisterWidget(PROBE_BTN);probe_button=0;}
    if(button){QuickMenuRebornUnregisterWidget(BTN);button=0;}
    if(separator){QuickMenuRebornRemoveSeparator(SEP);separator=0;}
}
int module_start(SceSize argc,const void *args){
    (void)argc;(void)args;
    separator=0;button=0;probe_button=0;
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
    if(QuickMenuRebornRegisterWidget(PROBE_BTN,NULL,0)){
        probe_button=1;QuickMenuRebornSetWidgetSize(PROBE_BTN,520,75,0,0);QuickMenuRebornSetWidgetColor(PROBE_BTN,1,1,1,1);
        QuickMenuRebornSetWidgetLabel(PROBE_BTN,"VitaParty - Test RAM");QuickMenuRebornAssignOnLoadHandler(probe_load,PROBE_BTN);QuickMenuRebornRegisterEventHanlder(PROBE_BTN,0x10000008,probe_press,NULL);
    }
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
