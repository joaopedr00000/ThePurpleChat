#ifndef TPC_FOREGROUND_H
#define TPC_FOREGROUND_H
#include <stdint.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>
#define TPC_FG_FILE "ux0:data/discord/background/foreground.bin"
#define TPC_FG_MAGIC 0x54434631u
typedef struct {uint64_t time;uint32_t magic,state;} tpc_fg;
static inline int tpc_fg_status(void){
 tpc_fg f={0};SceUID fd=sceIoOpen(TPC_FG_FILE,SCE_O_RDONLY,0);if(fd<0)return 0;
 int n=sceIoRead(fd,&f,sizeof f);sceIoClose(fd);uint64_t now=sceKernelGetSystemTimeWide();
 return n==sizeof f&&f.magic==TPC_FG_MAGIC&&now>=f.time&&now-f.time<15000000ULL&&f.state<=2?f.state:0;
}
static inline void tpc_fg_publish(unsigned state){
 if(!state){sceIoRemove(TPC_FG_FILE);return;}
 tpc_fg f={sceKernelGetSystemTimeWide(),TPC_FG_MAGIC,state};
 SceUID fd=sceIoOpen(TPC_FG_FILE,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
 if(fd>=0){sceIoWrite(fd,&f,sizeof f);sceIoClose(fd);}
}
#endif
