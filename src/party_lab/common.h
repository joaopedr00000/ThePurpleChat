/* SPDX-License-Identifier: MIT -- CangacoDev BR, experimental opt-in lab. */
#ifndef TPC_PARTY_LAB_COMMON_H
#define TPC_PARTY_LAB_COMMON_H
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <taihen.h>
#include <stdint.h>
#define PARTY_DIR "ux0:data/discord/party-lab"
static inline int party_shell_info(void) {
    tai_module_info_t m;sceClibMemset(&m,0,sizeof m);m.size=sizeof m;
    return taiGetModuleInfo("SceShell",&m);
}
static inline int party_exists(const char *path) {
    SceIoStat st;return sceIoGetstat(path,&st)>=0;
}
static inline int party_write(const char *path,const char *msg) {
    unsigned n=0;while(n<511&&msg[n])n++;
    SceUID f=sceIoOpen(path,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
    if(f<0)return f;
    int rc=sceIoWrite(f,msg,n);sceIoClose(f);return rc==(int)n?0:(rc<0?rc:-1);
}
static inline void party_log(const char *path,const char *msg) {
    if(party_write(path,msg)>=0)return;
    /* ux0 may not be mounted during SceShell startup, especially with storage plugins. */
    sceIoMkdir("ux0:data/discord",0777);sceIoMkdir(PARTY_DIR,0777);
    int rc=party_write(path,msg);
    if(rc<0){
        char fallback[128];
        sceClibSnprintf(fallback,sizeof fallback,"ur0:tai/TPC-%s",path+sizeof(PARTY_DIR));
        party_write(fallback,msg);
    }
}
static inline int party_boot(const char *early,const char *normal,const char *name) {
    char line[224];
    /* First observable action, before taiGetModuleInfo and ux0 access. */
    sceClibSnprintf(line,sizeof line,"[%s] module_start entered (" TPC_LAB_VERSION ")\n",name);
    party_write(early,line);
    int rc=party_shell_info();
    int a=sceIoMkdir("ux0:data/discord",0777);
    int b=sceIoMkdir(PARTY_DIR,0777);
    sceClibSnprintf(line,sizeof line,"[%s] SceShell lookup=%08x mkdir discord=%08x mkdir party-lab=%08x\n",name,(unsigned)rc,(unsigned)a,(unsigned)b);
    party_write(early,line);
    if(rc>=0)party_log(normal,line);
    return rc;
}
#endif
