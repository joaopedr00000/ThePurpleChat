/* Optional voice-only SceShell module. Never auto-loaded at boot. */
#include "common.h"
#include "handoff_auth.h"
#include <psp2/kernel/sysmem.h>
#include <stdlib.h>
extern void _init_vita_newlib(void);
extern void __libc_init_array(void);
extern int main(void);
static SceUID voice_thread=-1;
static tpc_auth_payload session_auth;
int tpc_bg_take_auth(uint64_t issued,char *out){int ok=session_auth.issued==issued&&tpc_auth_token_valid(session_auth.token);if(ok)sceClibMemcpy(out,session_auth.token,sizeof session_auth.token);tpc_auth_wipe(&session_auth,sizeof session_auth);return ok;}
#define TRACE "ur0:tai/TPC-voice-" TPC_LAB_VERSION ".log"
static int run_voice(SceSize argc,void *args){
    (void)argc;(void)args;
    party_write(TRACE,"[voice-core] initializing private newlib runtime\n");
    _init_vita_newlib();
    void *probe=malloc(65536);
    if(!probe){tpc_auth_wipe(&session_auth,sizeof session_auth);party_write(TRACE,"[voice-core] heap allocation failed\n");party_write("ux0:data/discord/background/failed","1");sceIoRemove("ux0:data/discord/background/request.bin");return 0;}
    free(probe);__libc_init_array();
    party_write(TRACE,"[voice-core] entering real Discord voice engine\n");
    main();tpc_auth_wipe(&session_auth,sizeof session_auth);
    party_write(TRACE,"[voice-core] ended; reboot required before another transfer\n");
    return 0;
}
int module_start(SceSize argc,const void *args){
    if(argc!=sizeof(tpc_auth_payload)||!args||party_shell_info()<0||!party_exists("ux0:data/discord/background/request.bin"))return SCE_KERNEL_START_FAILED;
    sceClibMemcpy(&session_auth,args,sizeof session_auth);
    if(!tpc_auth_token_valid(session_auth.token)){tpc_auth_wipe(&session_auth,sizeof session_auth);return SCE_KERNEL_START_FAILED;}
    voice_thread=sceKernelCreateThread("TPCVoiceCore",run_voice,0x70,0x80000,0,0,NULL);
    if(voice_thread<0){tpc_auth_wipe(&session_auth,sizeof session_auth);return SCE_KERNEL_START_FAILED;}
    if(sceKernelStartThread(voice_thread,0,NULL)<0){sceKernelDeleteThread(voice_thread);voice_thread=-1;tpc_auth_wipe(&session_auth,sizeof session_auth);return SCE_KERNEL_START_FAILED;}
    return SCE_KERNEL_START_SUCCESS;
}
int module_stop(SceSize argc,const void *args){
    (void)argc;(void)args;
    /* C++ runtime and TLS are not safe to unload until reboot. */
    return SCE_KERNEL_STOP_FAIL;
}
