#define CONSOLE_IMPLEMENTATION
#include "console.h"
#include "log_format.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>

#if defined(TPC_NATIVE_LAB) && defined(TPC_BG_LAB4)
#define LOG_DIR "ux0:data/TPC-Native-Lab3/"
#elif defined(TPC_BG_LAB4)
#define LOG_DIR "ux0:data/discord/background/"
#else
#define LOG_DIR "ux0:data/discord/logs/"
#endif
#define LOG_PATH LOG_DIR "log.txt"
#define PREV_PATH LOG_DIR "log.prev.txt"
#define EXPORT_PATH LOG_DIR "diagnostics.txt"
#define EXPORT_TMP LOG_DIR "diagnostics.tmp"
#define LOG_LIMIT (2u*1024u*1024u)
#define QUEUE_N 128
#define LINE_N 512
#define SCREEN_N 26
#define MAGIC "TPC-DIAGNOSTICS-3\n"
#ifndef APP_RELEASE
#define APP_RELEASE "development"
#endif
#ifndef APP_REVISION
#define APP_REVISION "unknown"
#endif
#ifndef APP_VERSION
#define APP_VERSION "00.00"
#endif
typedef struct {char line[LINE_N];} entry;
static entry q[QUEUE_N];
static char screen[SCREEN_N][128];
static unsigned head,count,screen_head,screen_count;
static int gate,verbose,perf,request,status,worker_running,worker_error,io_error,io_stage,initialized,pump_gate;
static unsigned dropped,written,export_seq,published_export;
static vita2d_pgf *font;
static char session_header[192],session_tag[48],live_name[96],live_path[160];
static unsigned long long next_pump;
static char batch[QUEUE_N*LINE_N+128];
static unsigned pending;
static int try_lock(void){return !__atomic_exchange_n(&gate,1,__ATOMIC_ACQUIRE);}
static void unlock(void){__atomic_store_n(&gate,0,__ATOMIC_RELEASE);}
static void drop(void){__atomic_fetch_add(&dropped,1,__ATOMIC_RELAXED);}
static int fail(int stage,int rc){__atomic_store_n(&io_stage,stage,__ATOMIC_RELAXED);__atomic_store_n(&io_error,rc<0?rc:-1,__ATOMIC_RELEASE);return 0;}
static void clear_error(void){__atomic_store_n(&io_error,0,__ATOMIC_RELEASE);__atomic_store_n(&io_stage,0,__ATOMIC_RELAXED);}
static int write_all(SceUID f,const char *p,unsigned n){
    while(n){int r=sceIoWrite(f,p,n);if(r<=0)return r<0?r:-1;p+=r;n-=(unsigned)r;}return 0;
}
/* Close after every batch: VitaShell can read a live log even if the app is
 * suspended or exits without a graceful shutdown. No audio thread does I/O. */
static int finish_file(SceUID f,int wr,int stage){
    int sync=wr<0?0:sceIoSyncByFd(f,0);int cl=sceIoClose(f);
    if(wr<0)return fail(stage,wr);
    if(sync<0)return fail(stage,sync);
    if(cl<0)return fail(stage,cl);
    return 1;
}
static int write_file(const char *path,const char *p,unsigned n,int flags,int stage){
    SceUID f=sceIoOpen(path,SCE_O_WRONLY|SCE_O_CREAT|flags,0666);
    if(f<0)return fail(stage,f);
    return finish_file(f,write_all(f,p,n),stage);
}
static int current_file(const char *path){
    char buf[192];unsigned n=(unsigned)strlen(session_header);
    SceUID f=sceIoOpen(path,SCE_O_RDONLY,0);if(f<0)return 0;
    int r=sceIoRead(f,buf,n);sceIoClose(f);return r==(int)n&&!memcmp(buf,session_header,n);
}
static void report_filename(unsigned seq,char *out,unsigned cap){snprintf(out,cap,"TPC-report-%s-%04u.txt",session_tag,seq);}
static int open_session(void){
    sceIoMkdir("ux0:data",0777);sceIoMkdir("ux0:data/discord",0777);sceIoMkdir(LOG_DIR,0777);
    sceIoRemove(EXPORT_PATH);sceIoRemove(EXPORT_TMP);sceIoRemove(LOG_PATH);sceIoRemove(PREV_PATH);
    unsigned long long tick=(unsigned long long)sceKernelGetSystemTimeWide();
    for(unsigned i=0;i<100;i++){
        snprintf(session_tag,sizeof session_tag,APP_VERSION "-%016llx-%02u",tick,i);
        snprintf(live_name,sizeof live_name,"TPC-log-%s.txt",session_tag);
        snprintf(live_path,sizeof live_path,LOG_DIR "%s",live_name);
        snprintf(session_header,sizeof session_header,MAGIC "release=" APP_RELEASE " revision=" APP_REVISION " app_ver=" APP_VERSION "\nsession=%s\n",session_tag);
        SceUID f=sceIoOpen(live_path,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_EXCL,0666);
        if(f<0){if((uint32_t)f==0x80010011u)continue;return fail(1,f);}
        unsigned n=(unsigned)strlen(session_header);
        if(!finish_file(f,write_all(f,session_header,n),2))return 0;
        __atomic_store_n(&written,n,__ATOMIC_RELEASE);
        /* The unique file is authoritative; log.txt is a compatibility mirror. */
        write_file(LOG_PATH,session_header,n,SCE_O_TRUNC,3);
        return 1;
    }
    return fail(1,-1);
}
static int copy_file(const char *source,const char *dest,int flags);
static int reset_current(void){
    unsigned n=(unsigned)strlen(session_header);
    if(!write_file(live_path,session_header,n,SCE_O_TRUNC,2))return 0;
    __atomic_store_n(&written,n,__ATOMIC_RELEASE);
    write_file(LOG_PATH,session_header,n,SCE_O_TRUNC,3);
    return 1;
}
static int append_batch(void){
    if(!pending)return 1;
    if(!current_file(live_path)){
        /* Restore the current session, never append to a file from an old boot. */
        if(!reset_current())return 0;
    }
    unsigned n=__atomic_load_n(&written,__ATOMIC_RELAXED);
    if(n+pending>LOG_LIMIT){
        if(!reset_current())return 0;
        n=(unsigned)strlen(session_header);
    }
    if(!write_file(live_path,batch,pending,SCE_O_APPEND,4)){
        /* A failed sync/close can happen after the bytes were written. Do not
         * replay the same batch and grow duplicates in the live diagnostic. */
        SceIoStat st;
        if(sceIoGetstat(live_path,&st)>=0&&st.st_size>=0&&(uint64_t)st.st_size>n){
            __atomic_store_n(&written,(unsigned)st.st_size,__ATOMIC_RELEASE);pending=0;
        }
        return 0;
    }
    __atomic_store_n(&written,n+pending,__ATOMIC_RELEASE);
    /* Never retry a committed primary batch merely because the mirror failed. */
    int mirror=current_file(LOG_PATH);
    if(!mirror){
        /* Export uses the authoritative file, not the legacy mirror. */
        int ok=copy_file(live_path,LOG_PATH,SCE_O_TRUNC);pending=0;return ok;
    }
    int ok=write_file(LOG_PATH,batch,pending,SCE_O_APPEND,3);
    pending=0;return ok;
}
static int copy_file(const char *source,const char *dest,int flags){
    SceUID in=sceIoOpen(source,SCE_O_RDONLY,0);if(in<0)return fail(5,in);
    SceUID out=sceIoOpen(dest,SCE_O_WRONLY|SCE_O_CREAT|flags,0666);
    if(out<0){sceIoClose(in);return fail(5,out);}
    char buf[4096];unsigned total=0;int rc=0,n;
    while((n=sceIoRead(in,buf,sizeof buf))>0){
        if((unsigned)n>LOG_LIMIT-total){rc=-1;break;}
        rc=write_all(out,buf,(unsigned)n);if(rc<0)break;total+=(unsigned)n;
    }
    if(n<0)rc=n;
    sceIoClose(in);return finish_file(out,rc,5);
}
static int export_report(void){
    __atomic_store_n(&published_export,0,__ATOMIC_RELEASE);
    sceIoRemove(EXPORT_PATH);
    if(!current_file(live_path))return fail(5,-1);
    char name[96],path[160];
    unsigned seq=++export_seq;
    report_filename(seq,name,sizeof name);snprintf(path,sizeof path,LOG_DIR "%s",name);
    if(!copy_file(live_path,path,SCE_O_EXCL)){sceIoRemove(path);return 0;}
    if(!current_file(path)){sceIoRemove(path);return fail(5,-1);}
    __atomic_store_n(&published_export,seq,__ATOMIC_RELEASE);
    /* Publish a fresh legacy export as well; never present an old copy. */
    sceIoRemove(EXPORT_PATH);sceIoRemove(EXPORT_TMP);
    if(!copy_file(path,EXPORT_TMP,SCE_O_TRUNC)){sceIoRemove(EXPORT_TMP);return 0;}
    int rc=sceIoRename(EXPORT_TMP,EXPORT_PATH);
    if(rc<0){sceIoRemove(EXPORT_TMP);return fail(6,rc);}
    return 1;
}
static int clear_generated(void){
    SceUID dir=sceIoDopen(LOG_DIR);if(dir<0)return fail(7,dir);
    SceIoDirent ent;int rc,ok=1;
    while(1){
        memset(&ent,0,sizeof ent);rc=sceIoDread(dir,&ent);if(rc<=0)break;
        const char *name=ent.d_name;
        if((!strncmp(name,"TPC-log-",8)||!strncmp(name,"TPC-report-",11))&&
           !strchr(name,'/')&&!strchr(name,'\\')&&strlen(name)>4&&!strcmp(name+strlen(name)-4,".txt")&&strcmp(name,live_name)){
            char path[384];snprintf(path,sizeof path,LOG_DIR "%s",name);
            int r=sceIoRemove(path);if(r<0){fail(7,r);ok=0;}
        }
    }
    sceIoDclose(dir);if(rc<0){fail(7,rc);ok=0;}
    sceIoRemove(EXPORT_PATH);sceIoRemove(EXPORT_TMP);sceIoRemove(PREV_PATH);
    __atomic_store_n(&published_export,0,__ATOMIC_RELEASE);
    if(!reset_current())ok=0;
    return ok;
}
static void service_once(void){
    if(!__atomic_load_n(&initialized,__ATOMIC_ACQUIRE))return;
    if(__atomic_exchange_n(&pump_gate,1,__ATOMIC_ACQUIRE))return;
    int req=__atomic_load_n(&request,__ATOMIC_ACQUIRE),ok=1;
    if(req==2){
        if(!try_lock())goto done;
        head=count=screen_head=screen_count=0;pending=0;unlock();
        __atomic_store_n(&dropped,0,__ATOMIC_RELAXED);
        clear_error();ok=clear_generated();goto complete;
    }
    if(!pending&&try_lock()){
        while(count){
            const char *p=q[head].line;unsigned n=(unsigned)strlen(p);
            memcpy(batch+pending,p,n);pending+=n;head=(head+1)%QUEUE_N;count--;
        }
        unlock();
        unsigned lost=__atomic_exchange_n(&dropped,0,__ATOMIC_RELAXED);
        if(lost)pending+=(unsigned)snprintf(batch+pending,sizeof batch-pending,"[log] dropped=%u\n",lost);
    }
    if(pending){clear_error();ok=append_batch();}
    if(req==1){
        /* Do not report a successful export while unwritten data is queued. */
        if(!ok||pending){__atomic_store_n(&published_export,0,__ATOMIC_RELEASE);sceIoRemove(EXPORT_PATH);goto complete;}
        if(!try_lock())goto done;
        int queued=count!=0;unlock();if(queued)goto done;
        clear_error();ok=export_report();
        goto complete;
    }
    goto done;
complete:
    __atomic_store_n(&request,0,__ATOMIC_RELEASE);
    __atomic_store_n(&status,ok?2:-1,__ATOMIC_RELEASE);
done:
    __atomic_store_n(&pump_gate,0,__ATOMIC_RELEASE);
}
static int worker(SceSize argc,void *arg){
    (void)argc;(void)arg;
    for(;;){service_once();sceKernelDelayThread(100000);}
    return 0;
}
void console_init(vita2d_pgf *f){
    font=f;
    /* Initialize synchronously; a valid file exists even if the thread fails. */
    if(!open_session()){
        __atomic_store_n(&status,-1,__ATOMIC_RELEASE);
    }
    __atomic_store_n(&initialized,1,__ATOMIC_RELEASE);
    #ifdef TPC_SHELL_VOICE
    return; /* monitor pumps logs, no permanent log thread in SceShell */
    #endif
    SceUID t=sceKernelCreateThread("tpc_log_writer",worker,0x60,0x10000,0,0,NULL);
    if(t<0){__atomic_store_n(&worker_error,t,__ATOMIC_RELEASE);return;}
    int rc=sceKernelStartThread(t,0,NULL);
    if(rc<0){sceKernelDeleteThread(t);__atomic_store_n(&worker_error,rc,__ATOMIC_RELEASE);return;}
    __atomic_store_n(&worker_running,1,__ATOMIC_RELEASE);
}
void console_pump(void){
    if(__atomic_load_n(&worker_running,__ATOMIC_ACQUIRE))return;
    unsigned long long now=sceKernelGetSystemTimeWide();
    if(now<next_pump&&!__atomic_load_n(&request,__ATOMIC_ACQUIRE))return;
    next_pump=now+100000ULL;service_once();
}
int console_io_error(void){return __atomic_load_n(&io_error,__ATOMIC_ACQUIRE);}
int console_io_stage(void){return __atomic_load_n(&io_stage,__ATOMIC_RELAXED);}
int console_writer_error(void){return __atomic_load_n(&worker_error,__ATOMIC_ACQUIRE);}
unsigned console_written_bytes(void){return __atomic_load_n(&written,__ATOMIC_ACQUIRE);}
void console_current_name(char *out,unsigned cap){snprintf(out,cap,"%s",live_name);}
void console_export_name(char *out,unsigned cap){unsigned seq=__atomic_load_n(&published_export,__ATOMIC_ACQUIRE);if(seq)report_filename(seq,out,cap);else if(cap)out[0]=0;}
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
    if(!__atomic_load_n(&initialized,__ATOMIC_ACQUIRE))return 0;
    int old=__atomic_load_n(&status,__ATOMIC_ACQUIRE);
    if(old==1||!__atomic_compare_exchange_n(&status,&old,1,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))return 0;
    __atomic_store_n(&request,v,__ATOMIC_RELEASE);
    if(!__atomic_load_n(&worker_running,__ATOMIC_ACQUIRE))console_pump();return 1;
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
