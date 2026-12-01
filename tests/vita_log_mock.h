#ifndef TPC_HOST_VITA_H
#define TPC_HOST_VITA_H
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef int SceUID;
typedef unsigned SceSize;
typedef struct {char d_name[256];} SceIoDirent;
typedef struct {long long st_size;} SceIoStat;
typedef void vita2d_pgf;
#define SCE_O_RDONLY O_RDONLY
#define SCE_O_WRONLY O_WRONLY
#define SCE_O_CREAT O_CREAT
#define SCE_O_TRUNC O_TRUNC
#define SCE_O_EXCL O_EXCL
#define SCE_O_APPEND O_APPEND
static DIR *mock_dir;
static unsigned long long mock_tick=123456789;
static int mock_write_fail;
static int sceIoOpen(const char *p,int flags,int mode){int f=open(p,flags,mode);if(f<0&&errno==EEXIST)return (int)0x80010011u;return f;}
static int sceIoRead(SceUID f,void *p,unsigned n){return (int)read(f,p,n);}
static int sceIoWrite(SceUID f,const void *p,unsigned n){if(mock_write_fail)return -123;return (int)write(f,p,n);}
static int sceIoSyncByFd(SceUID f,int flag){(void)flag;return fsync(f);}
static int sceIoClose(SceUID f){return close(f);}
static int sceIoRemove(const char *p){return unlink(p);}
static int sceIoRename(const char *a,const char *b){return rename(a,b);}
static int sceIoMkdir(const char *p,int m){return mkdir(p,m);}
static int sceIoGetstat(const char *p,SceIoStat *s){struct stat st;int r=stat(p,&st);if(!r)s->st_size=st.st_size;return r;}
static int sceIoDopen(const char *p){mock_dir=opendir(p);return mock_dir?1:-1;}
static int sceIoDread(SceUID f,SceIoDirent *e){(void)f;struct dirent *d=readdir(mock_dir);if(!d)return 0;snprintf(e->d_name,sizeof e->d_name,"%s",d->d_name);return 1;}
static int sceIoDclose(SceUID f){(void)f;return closedir(mock_dir);}
static unsigned long long sceKernelGetSystemTimeWide(void){return mock_tick;}
static unsigned long long sceKernelGetProcessTimeWide(void){return mock_tick;}
static int sceKernelDelayThread(unsigned us){mock_tick+=us;return 0;}
static int sceKernelCreateThread(const char *name,int (*fn)(SceSize,void*),int pri,int stack,int attr,int mask,void *opt){(void)name;(void)fn;(void)pri;(void)stack;(void)attr;(void)mask;(void)opt;return -456;}
static int sceKernelStartThread(SceUID t,unsigned n,void *p){(void)t;(void)n;(void)p;return -1;}
static int sceKernelDeleteThread(SceUID t){(void)t;return 0;}
static void vita2d_pgf_draw_text(vita2d_pgf *f,int x,int y,float scale,unsigned color,const char *s){(void)f;(void)x;(void)y;(void)scale;(void)color;(void)s;}
#endif
