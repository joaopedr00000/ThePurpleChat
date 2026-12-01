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
static inline int party_shell(void) {
    tai_module_info_t m;sceClibMemset(&m,0,sizeof m);m.size=sizeof m;
    return taiGetModuleInfo("SceShell",&m)>=0;
}
static inline int party_exists(const char *path) {
    SceIoStat st;return sceIoGetstat(path,&st)>=0;
}
static inline void party_log(const char *path,const char *msg) {
    unsigned n=0;while(msg[n]&&n<511)n++;
    SceUID f=sceIoOpen(path,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
    if(f>=0){sceIoWrite(f,msg,n);sceIoClose(f);}
}
#endif
