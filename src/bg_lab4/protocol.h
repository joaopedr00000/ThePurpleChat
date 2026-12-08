#ifndef TPC_BG4_PROTOCOL_H
#define TPC_BG4_PROTOCOL_H
#include "voice/peer_audio.h"
#include "party_lab/handoff_auth.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#if defined(TPC_NATIVE_MIN_BUDGET_KIB)
#if TPC_NATIVE_MIN_BUDGET_KIB == 4096
#define BG4_DIR "ux0:data/TPC-Native-Lab6-4M"
#else
#define BG4_DIR "ux0:data/TPC-Native-Lab6-8M"
#endif
#elif defined(TPC_NATIVE_LAB)
#define BG4_DIR "ux0:data/TPC-Native-Lab5"
#else
#define BG4_DIR "ux0:data/discord/background"
#endif
#define BG4_LAUNCH_LOG BG4_DIR "/launcher.txt"
#define BG4_ENTRY_LOG BG4_DIR "/service-entry.txt"
#define BG4_READY BG4_DIR "/ready"
#define BG4_MEDIA BG4_DIR "/media-ready"
#define BG4_FAILED BG4_DIR "/failed"
#define BG4_REQUEST BG4_DIR "/request.bin"
#define BG4_CONFIG BG4_DIR "/channel.txt"
#define BG4_SIM_MODE 2u
#define BG4_SIM_MIC_MODE 3u
#define BG4_MAIN_PROBE 4u
#define BG4_BGM_PROBE 5u
#define BG4_LIFE_PROBE 6u
#define BG4_STOP BG4_DIR "/stop"
#define BG4_ACTIVE BG4_DIR "/active"
#define BG4_MAGIC TPC_BG_MAGIC
typedef struct {uint32_t magic,mic;uint64_t issued;char auth_name[32];uint32_t ptt,deaf;char guild[24],channel[24],account[24];uint32_t peer_count;voice_peer_audio peers[VOICE_PEER_AUDIO_MAX];} bg4_request;
static inline int bg4_id(const char *s,int empty){
 size_t n=strnlen(s,24);if(!n)return empty;if(n<15||n>22)return 0;
 for(size_t i=0;i<n;i++){
  if(s[i]<'0'||s[i]>'9')return 0;
 }
 return 1;
}
static inline int bg4_read(const char *path,void *out,int size){
 SceUID f=sceIoOpen(path,SCE_O_RDONLY,0);if(f<0)return 0;
 int n=sceIoRead(f,out,size);char extra;int end=sceIoRead(f,&extra,1);sceIoClose(f);return n==size&&end==0;
}
static inline int bg4_write(const char *path,const void *data,int size){
 SceUID f=sceIoOpen(path,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);if(f<0)return 0;
 int n=sceIoWrite(f,data,size);int rc=sceIoSyncByFd(f,0);sceIoClose(f);return n==size&&rc>=0;
}
static inline int bg4_exists(const char *path){SceIoStat s;return sceIoGetstat(path,&s)>=0;}
static inline int bg4_stopping(void){return bg4_exists(BG4_STOP);}
static inline int bg4_live(void){for(int i=0;i<3;i++){uint64_t t=0;if(bg4_read(BG4_ACTIVE,&t,sizeof t)){uint64_t now=sceKernelGetSystemTimeWide();return now>=t&&now-t<15000000ULL;}if(!bg4_exists(BG4_ACTIVE))break;sceKernelDelayThread(10000);}return 0;}
static inline int bg4_pending(void){bg4_request r={0};uint64_t now=sceKernelGetSystemTimeWide();return bg4_read(BG4_REQUEST,&r,sizeof r)&&r.magic==BG4_MAGIC&&now>=r.issued&&now-r.issued<30000000ULL;}
#endif
