#define CONSOLE_IMPLEMENTATION
#include "console.h"
#include "log_format.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#ifdef TPC_BG_LAB4
#define LOG_DIR "ux0:data/discord/background/"
#else
#define LOG_DIR "ux0:data/discord/logs/"
#endif
#define LOG_PATH LOG_DIR "log.txt"
#define PREV_PATH LOG_DIR "log.prev.txt"
#define EXPORT_PATH LOG_DIR "diagnostics.txt"
#define EXPORT_TMP LOG_DIR "diagnostics.tmp"
#define LOG_LIMIT (2u*1024u*1024u)
#define QUEUE_N 96
#define LINE_N 512
#define SCREEN_N 26
#define MAGIC "TPC-DIAGNOSTICS-2\n"
#ifndef APP_RELEASE
#define APP_RELEASE "development"
#endif
#ifndef APP_REVISION
#define APP_REVISION "unknown"
#endif

typedef struct {char line[LINE_N];} entry;
static entry q[QUEUE_N];
static char screen[SCREEN_N][128];
static unsigned head,count,screen_head,screen_count;
static int gate,verbose,perf,request,status,ready;
static unsigned dropped;
static vita2d_pgf *font;
static SceUID fd=-1;
static unsigned bytes;
static unsigned long long session_id;
static char session_header[192];
static int try_lock(void){return !__atomic_exchange_n(&gate,1,__ATOMIC_ACQUIRE);}
static void unlock(void){__atomic_store_n(&gate,0,__ATOMIC_RELEASE);}
static void drop(void){__atomic_fetch_add(&dropped,1,__ATOMIC_RELAXED);}
static int write_all(SceUID f,const char *p,unsigned n){
    while(n){int r=sceIoWrite(f,p,n);if(r<=0)return 0;p+=r;n-=(unsigned)r;}return 1;
}
static void close_log(void){
    if(fd>=0){sceIoSyncByFd(fd,0);sceIoClose(fd);fd=-1;}
}
static int safe_file(const char *path){
    char b[192];unsigned len=(unsigned)strlen(session_header);SceUID f=sceIoOpen(path,SCE_O_RDONLY,0);
    if(f<0)return 0;int n=sceIoRead(f,b,len);sceIoClose(f);
    return n==(int)len&&!memcmp(b,session_header,len);
}
static int new_log(int rotate){
    close_log();
    if(rotate){
        sceIoRemove(PREV_PATH);
        /* Rotation keeps prior boot/segment. Old-format logs are never exported. */
        sceIoRename(LOG_PATH,PREV_PATH);
    }
    fd=sceIoOpen(LOG_PATH,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
    if(fd<0)return 0;
    bytes=(unsigned)strlen(session_header);
    if(!write_all(fd,session_header,bytes)){close_log();return 0;}
    return 1;
}
static int append_line(const char *p){
    unsigned n=(unsigned)strlen(p);
    if(fd<0){
        SceIoStat st;
        if(safe_file(LOG_PATH)&&sceIoGetstat(LOG_PATH,&st)>=0&&st.st_size>=0&&st.st_size<=LOG_LIMIT){
            fd=sceIoOpen(LOG_PATH,SCE_O_WRONLY|SCE_O_APPEND,0);bytes=(unsigned)st.st_size;
            if(fd<0)return 0;
        }else if(!new_log(0))return 0;
    }
    if(bytes+n>LOG_LIMIT&&!new_log(1))return 0;
    if(!write_all(fd,p,n)){close_log();return 0;}bytes+=n;return 1;
}
static int copy_safe(SceUID out,const char *path){
    if(!safe_file(path))return 1;
    SceUID in=sceIoOpen(path,SCE_O_RDONLY,0);if(in<0)return 0;
    char b[4096];unsigned total=0;int n,ok=1;
    while((n=sceIoRead(in,b,sizeof b))>0){if((unsigned)n>LOG_LIMIT-total||!write_all(out,b,(unsigned)n)){ok=0;break;}total+=(unsigned)n;}
    if(n<0)ok=0;sceIoClose(in);return ok;
}
static int export_report(void){
    if(fd>=0&&sceIoSyncByFd(fd,0)<0)return 0;
    sceIoRemove(EXPORT_TMP);
    SceUID out=sceIoOpen(EXPORT_TMP,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
    if(out<0)return 0;
    int ok=copy_safe(out,PREV_PATH)&&safe_file(LOG_PATH)&&copy_safe(out,LOG_PATH)&&sceIoSyncByFd(out,0)>=0;
    if(sceIoClose(out)<0)ok=0;
    if(ok){sceIoRemove(EXPORT_PATH);ok=sceIoRename(EXPORT_TMP,EXPORT_PATH)>=0;}
    else sceIoRemove(EXPORT_PATH);
    if(!ok)sceIoRemove(EXPORT_TMP);return ok;
}
static int worker(SceSize argc,void *arg){
    (void)argc;(void)arg;
    session_id=(unsigned long long)sceKernelGetSystemTimeWide();
    snprintf(session_header,sizeof session_header,MAGIC "release=" APP_RELEASE " revision=" APP_REVISION " app_ver=" APP_VERSION "\nsession=%016llx\n",session_id);
    sceIoRemove(EXPORT_PATH);sceIoRemove(EXPORT_TMP);
    int opened=new_log(1);
    __atomic_store_n(&ready,opened?1:-1,__ATOMIC_RELEASE);
    unsigned tick=0;
    for(;;){
        int req=__atomic_load_n(&request,__ATOMIC_ACQUIRE);
        if(req==2&&try_lock()){
            head=count=screen_head=screen_count=0;unlock();
            close_log();sceIoRemove(LOG_PATH);sceIoRemove(PREV_PATH);
            sceIoRemove(EXPORT_PATH);sceIoRemove(EXPORT_TMP);
            int ok=new_log(0);
            __atomic_store_n(&ready,ok?1:-1,__ATOMIC_RELEASE);
            __atomic_store_n(&request,0,__ATOMIC_RELEASE);
            __atomic_store_n(&status,ok?2:-1,__ATOMIC_RELEASE);
        }
        for(unsigned i=0;i<QUEUE_N;i++){
            entry e;
            if(!try_lock())break;
            if(!count){unlock();break;}
            e=q[head];head=(head+1)%QUEUE_N;count--;unlock();
            if(!append_line(e.line)){drop();__atomic_store_n(&ready,-1,__ATOMIC_RELEASE);break;}
            __atomic_store_n(&ready,1,__ATOMIC_RELEASE);
        }
        unsigned lost=__atomic_exchange_n(&dropped,0,__ATOMIC_RELAXED);
        if(lost){char b[96];snprintf(b,sizeof b,"[log] dropped=%u\n",lost);if(!append_line(b))__atomic_fetch_add(&dropped,lost,__ATOMIC_RELAXED);}
        if(req==1){
            int ok=export_report();
            __atomic_store_n(&status,ok?2:-1,__ATOMIC_RELEASE);
            __atomic_store_n(&request,0,__ATOMIC_RELEASE);
        }
        if(++tick>=8){tick=0;if(fd>=0&&sceIoSyncByFd(fd,0)<0)__atomic_store_n(&ready,-1,__ATOMIC_RELEASE);}
        sceKernelDelayThread(250000);
    }
    return 0;
}
void console_init(vita2d_pgf *f){
    font=f;
    SceUID t=sceKernelCreateThread("tpc_log_writer",worker,0x70,0x10000,0,
#ifdef TPC_BG_LAB4
    0,
#else
    SCE_KERNEL_CPU_MASK_USER_1,
#endif
    NULL);
    if(t<0){__atomic_store_n(&ready,-1,__ATOMIC_RELEASE);return;}
    if(sceKernelStartThread(t,0,NULL)<0){sceKernelDeleteThread(t);__atomic_store_n(&ready,-1,__ATOMIC_RELEASE);}
}
static void vlog(int debug,const char *fmt,va_list ap){
    char msg[LINE_N-64],line[LINE_N];
    log_format(msg,sizeof msg,fmt,ap);
    unsigned long long ms=sceKernelGetProcessTimeWide()/1000ull;
    snprintf(line,sizeof line,"%llu.%03u %c %s\n",ms/1000ull,(unsigned)(ms%1000ull),debug?'D':'I',msg);
    if(!try_lock()){drop();return;}
    if(count==QUEUE_N){drop();unlock();return;}
    snprintf(q[(head+count)%QUEUE_N].line,LINE_N,"%s",line);count++;
    snprintf(screen[screen_head],sizeof screen[0],"%.127s",msg);
    screen_head=(screen_head+1)%SCREEN_N;if(screen_count<SCREEN_N)screen_count++;
    unlock();
}
void console_logf(const char *fmt,...){va_list ap;va_start(ap,fmt);vlog(0,fmt,ap);va_end(ap);}
void console_dbgf(const char *fmt,...){if(!console_verbose())return;va_list ap;va_start(ap,fmt);vlog(1,fmt,ap);va_end(ap);}
int console_verbose(void){return __atomic_load_n(&verbose,__ATOMIC_RELAXED);}
void console_set_verbose(int on){__atomic_store_n(&verbose,!!on,__ATOMIC_RELAXED);}
int console_perf_logging(void){return __atomic_load_n(&perf,__ATOMIC_RELAXED);}
void console_set_perf_logging(int on){__atomic_store_n(&perf,!!on,__ATOMIC_RELAXED);}
static int enqueue_request(int v){
    if(__atomic_load_n(&ready,__ATOMIC_ACQUIRE)<0)return 0;
    int old=__atomic_load_n(&status,__ATOMIC_ACQUIRE);
    if(old==1||!__atomic_compare_exchange_n(&status,&old,1,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))return 0;
    __atomic_store_n(&request,v,__ATOMIC_RELEASE);return 1;
}
int console_request_export(void){return enqueue_request(1);}
int console_request_clear(void){return enqueue_request(2);}
int console_request_status(void){return __atomic_load_n(&status,__ATOMIC_ACQUIRE);}
void console_draw(void){
    if(!font||!try_lock())return;
    char snap[SCREEN_N][128];unsigned n=screen_count;
    for(unsigned i=0;i<n;i++)memcpy(snap[i],screen[(screen_head+SCREEN_N-n+i)%SCREEN_N],128);
    unlock();
    for(unsigned i=0;i<n;i++)vita2d_pgf_draw_text(font,24,24+20*i,1.0f,0xffffffff,snap[i]);
}
