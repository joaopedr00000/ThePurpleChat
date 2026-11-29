#include "update/notice.h"
#include "tls/https_get.h"
#include "net_common.h"
#include "console.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <psp2/kernel/threadmgr.h>
#ifdef VD_NOTICE_SIGNING_KEY
#include <sodium.h>
static char ca_path[256];
#endif
static int state=NOTICE_OFF;
static void publish(notice_state s){__atomic_store_n(&state,s,__ATOMIC_RELEASE);}
notice_state notice_poll(void){return (notice_state)__atomic_load_n(&state,__ATOMIC_ACQUIRE);}
#ifdef VD_NOTICE_SIGNING_KEY
#define NOTICE_URL "https://raw.githubusercontent.com/joaopedr00000/ThePurpleChat/main/notices/current.signed"
static int decode_hex(const unsigned char *s,size_t n,unsigned char *out,size_t cap){
    if(n!=cap*2)return 0;
    for(size_t i=0;i<cap;i++){
        unsigned v=0;for(int j=0;j<2;j++){
            unsigned c=s[2*i+j];if(c>='0'&&c<='9')c-='0';else if(c>='a'&&c<='f')c=c-'a'+10;else if(c>='A'&&c<='F')c=c-'A'+10;else return 0;
            v=(v<<4)|c;
        }out[i]=(unsigned char)v;
    }return 1;
}
static int worker(SceSize argc,void *arg){
    (void)argc;(void)arg;
    unsigned char *data=NULL, key[32], sig[64];int n=0;long code=0;
    notice_state result=NOTICE_UNAVAILABLE;
    static const char *const hdr[]={"Accept: application/octet-stream","User-Agent: ThePurpleChat-Notice","Cache-Control: no-cache",NULL};
    const char *hex=VD_NOTICE_SIGNING_KEY;
    if(sodium_init()<0||!decode_hex((const unsigned char*)hex,strlen(hex),key,sizeof key))goto done;
    net_lock();
    int rc=https_request("GET",NOTICE_URL,ca_path,hdr,NULL,0,&data,&n,&code,NOTICE_MAX_BYTES);
    net_unlock();
    if(rc||code!=200||!data||n<=129||n>NOTICE_MAX_BYTES||data[n-1]!='\n')goto done;
    size_t payload=(size_t)n-129;
    if(!decode_hex(data+payload,128,sig,sizeof sig)||
       crypto_sign_verify_detached(sig,data,(unsigned long long)payload,key))goto done;
    time_t now=time(NULL);
    if(now>0)result=notice_parse(data,payload,(uint64_t)now);
done:
    free(data);
    console_logf("[notice] state=%d",result);
    publish(result);
    return sceKernelExitDeleteThread(0);
}
#endif
void notice_start(const char *ca){
#ifdef VD_NOTICE_SIGNING_KEY
    if(notice_poll()!=NOTICE_OFF)return;
    if(!ca||strlen(ca)>=sizeof ca_path){publish(NOTICE_UNAVAILABLE);return;}
    memcpy(ca_path,ca,strlen(ca)+1);publish(NOTICE_CHECKING);
    SceUID t=sceKernelCreateThread("discord_notice",worker,0x40,0x100000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(t<0){publish(NOTICE_UNAVAILABLE);return;}
    if(sceKernelStartThread(t,0,NULL)<0){sceKernelDeleteThread(t);publish(NOTICE_UNAVAILABLE);}
#else
    (void)ca;
#endif
}
