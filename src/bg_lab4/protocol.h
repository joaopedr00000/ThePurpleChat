#ifndef TPC_BG4_PROTOCOL_H
#define TPC_BG4_PROTOCOL_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#define BG4_DIR "ux0:data/TPC-BG4"
#define BG4_REQUEST BG4_DIR "/request.bin"
#define BG4_CONFIG BG4_DIR "/channel.txt"
#define BG4_WEBRTC BG4_DIR "/webrtc.txt"
#define BG4_SIM_MODE 2u
#define BG4_SIM_PORT 8765
#define BG4_STOP BG4_DIR "/stop"
#define BG4_ACTIVE BG4_DIR "/active"
#define BG4_MAGIC 0x54424734u
typedef struct {uint32_t magic,mic;uint64_t issued;char guild[24],channel[24];} bg4_request;
static inline int bg4_id(const char *s,int empty){
 size_t n=strnlen(s,24);if(!n)return empty;if(n<15||n>22)return 0;
 for(size_t i=0;i<n;i++){
  if(s[i]<'0'||s[i]>'9')return 0;
 }
 return 1;
}
/* Only private IPv4 addresses; no external endpoints or DNS. */
static inline int bg4_private_ip(const char *s){
 unsigned a,b,c,d;char tail;
 if(!memchr(s,0,24)||sscanf(s,"%u.%u.%u.%u%c",&a,&b,&c,&d,&tail)!=4||a>255||b>255||c>255||d>255||d==0||d==255)return 0;
 return a==10||(a==172&&b>=16&&b<=31)||(a==192&&b==168);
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
#endif
