/* SPDX-License-Identifier: MIT -- CangacoDev BR.
 * QuickMenuReborn client. No direct PAF hooks or firmware offsets.
 * ABI from Ibrahim778/QuickMenuReborn (MIT); only documented functions.
 * This button tests the resident Bridge, not a live Discord call. */
#include "common.h"
#define LOG PARTY_DIR "/quickmenu.log"
#define EARLY "ur0:tai/TPC-quickmenu-boot.log"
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
static void on_load(const char *id){
    QuickMenuRebornSetWidgetLabel(id,"Discord - Audio test");
    party_log(LOG,"[menu] QMR widget opened\n");
}
static void on_press(const char *id,SceInt32 hash,SceInt32 event,void *user){
    (void)hash;(void)event;(void)user;
    sceIoMkdir("ux0:data/discord",0777);sceIoMkdir(PARTY_DIR,0777);
    SceUID fd=sceIoOpen(TONE,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
    int rc=fd<0?fd:sceIoClose(fd);
    char line[128];
    sceClibSnprintf(line,sizeof line,"[menu] explicit tone request rc=%08x\n",(unsigned)rc);
    party_log(LOG,line);
    QuickMenuRebornSetWidgetLabel(id,rc>=0?"Discord - Test requested":"Discord - Request failed");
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
    QuickMenuRebornSetWidgetLabel(BTN,"Discord - Audio test");
    QuickMenuRebornAssignOnLoadHandler(on_load,BTN);
    QuickMenuRebornRegisterEventHanlder(BTN,0x10000008,on_press,NULL);
    party_write(EARLY,"[menu] QMR widget registered; waiting for menu open\n");
    return SCE_KERNEL_START_SUCCESS;
fail:
    cleanup();party_write(EARLY,"[menu] QMR widget registration failed\n");
    return SCE_KERNEL_START_FAILED;
}
int module_stop(SceSize argc,const void *args){(void)argc;(void)args;cleanup();return SCE_KERNEL_STOP_SUCCESS;}
