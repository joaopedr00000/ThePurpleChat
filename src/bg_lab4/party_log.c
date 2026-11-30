#define CONSOLE_IMPLEMENTATION
#include "console.h"
#include "log_format.h"
#include "bg_lab4/protocol.h"
#include <psp2/kernel/processmgr.h>
#include <stdarg.h>
#include <stdio.h>
#define LOG BG4_DIR "/log.txt"
#define PREV BG4_DIR "/log.prev.txt"
void console_init(vita2d_pgf *font){
 (void)font;
 sceIoRemove(PREV);sceIoRename(LOG,PREV);
 const char header[]="TPC PARTY R3 LATENCY PROBE\n";
 bg4_write(LOG,header,sizeof header-1);
}
static void log_line(const char *fmt,va_list ap){
 char msg[400],line[480];log_format(msg,sizeof msg,fmt,ap);
 unsigned long long ms=sceKernelGetProcessTimeWide()/1000ULL;
 int n=snprintf(line,sizeof line,"%llu.%03u %s\n",ms/1000ULL,(unsigned)(ms%1000ULL),msg);
 if(n<=0||n>=(int)sizeof line)return;
 SceUID fd=sceIoOpen(LOG,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
 if(fd>=0){sceIoWrite(fd,line,n);sceIoSyncByFd(fd,0);sceIoClose(fd);}
}
void console_logf(const char *fmt,...){va_list ap;va_start(ap,fmt);log_line(fmt,ap);va_end(ap);}
void console_dbgf(const char *fmt,...){va_list ap;va_start(ap,fmt);log_line(fmt,ap);va_end(ap);}
