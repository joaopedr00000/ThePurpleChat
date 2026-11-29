#include "tls/https_get.h"
#include "tls/ws_client.h"
#include "net_common.h"
#include "ui/photo.h"
#include "ui/camera.h"
#include "media/record.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/kernel/threadmgr.h>
static int mutex=-1;
int net_init(void){mutex=sceKernelCreateMutex("demo-local",0,0,NULL);return mutex<0?-1:0;}
void net_lock(void){if(mutex>=0)sceKernelLockMutex(mutex,1,NULL);}
void net_unlock(void){if(mutex>=0)sceKernelUnlockMutex(mutex,1);}
int net_is_connected(void){return 0;}
int net_wait_for_connection(int ms){return 0;}
void net_finish(void){}
void net_app_path(char*out,unsigned n,const char*rel){snprintf(out,n,"ux0:app/%s/%s",APP_TITLEID,rel);}
static int read_asset(const char*name,unsigned char**out,int*len,int limit){
 *out=NULL;*len=0;char path[256],rel[128];snprintf(rel,sizeof rel,"data/demo/%s",name);net_app_path(path,sizeof path,rel);
 FILE*f=fopen(path,"rb");if(!f)return -1;
 if(fseek(f,0,SEEK_END)){fclose(f);return -1;}long sz=ftell(f);if(sz<=0||sz>limit||fseek(f,0,SEEK_SET)){fclose(f);return -1;}
 unsigned char*p=malloc(sz+1);if(!p){fclose(f);return -1;}int ok=fread(p,1,sz,f)==(size_t)sz;fclose(f);if(!ok){free(p);return -1;}p[sz]=0;*out=p;*len=(int)sz;return 0;
}
int https_get_mbedtls(const char*u,const char*ca,unsigned char**out,int*n,long*http,int cap){
 const char*name=NULL;
 if(!strcmp(u,"https://demo.invalid/sample.jpg"))name="sample.jpg";
 else if(!strcmp(u,"https://demo.invalid/sample.mp4"))name="sample.mp4";
 else if(!strcmp(u,"https://demo.invalid/sample.wav"))name="sample.wav";
 else if(!strncmp(u,"https://cdn.discordapp.com/",27)){
   /* Map only fictional pre-seeded hashes to bundled images; never a socket. */
   if(strstr(u,"11111111111111111111111111111111"))name="avatar1.jpg";
   else if(strstr(u,"22222222222222222222222222222222"))name="avatar2.jpg";
   else if(strstr(u,"33333333333333333333333333333333"))name="avatar3.jpg";
   else if(strstr(u,"44444444444444444444444444444444"))name="avatar4.jpg";
   else if(strstr(u,"55555555555555555555555555555555"))name="avatar5.jpg";
 }
 *out=NULL;*n=0;if(http)*http=404;if(!name)return -1;int r=read_asset(name,out,n,cap);if(http)*http=r==0?200:404;return r;
}
int https_request(const char*m,const char*u,const char*ca,const char*const*h,const unsigned char*b,int bl,unsigned char**o,int*n,long*http,int cap){if(o)*o=NULL;if(n)*n=0;if(http)*http=403;return -1;}
int https_request_cookies(const char*m,const char*u,const char*ca,const char*const*h,const unsigned char*b,int bl,unsigned char**o,int*n,long*http,int cap,char*j,size_t jc){if(j&&jc)j[0]=0;return https_request(m,u,ca,h,b,bl,o,n,http,cap);}
int https_request_stream(const char*m,const char*u,const char*ca,const char*const*h,int bl,https_body_reader r,https_body_progress p,void*c,long*http,int cap){if(http)*http=403;return -1;}
int https_get_update(const char*u,const char*ca,unsigned char**o,int*n,int cap,https_update_progress p){if(o)*o=NULL;if(n)*n=0;return -1;}
ws_client*ws_open(const char*u,const char*c,const char*o,const char*a){return NULL;}
int ws_send_text(ws_client*w,const char*t,int l){return -1;}
int ws_send_binary(ws_client*w,const unsigned char*d,int l){return -1;}
int ws_recv(ws_client*w,char**b,size_t*c){return -1;}
int ws_recv_ex(ws_client*w,char**b,size_t*c,int*i){return -1;}
int ws_last_close_code(ws_client*w){return 0;}
void ws_close(ws_client*w){}
bool photo_pick(char*out,size_t n){net_app_path(out,n,"data/demo/sample.jpg");return true;}
bool camera_capture(unsigned char**o,int*n){return read_asset("sample.jpg",o,n,2000000)==0;}
int record_voice_attachment(unsigned char**o,int*n){return read_asset("sample.wav",o,n,2000000)==0;}
