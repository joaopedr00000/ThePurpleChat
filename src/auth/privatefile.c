#include "auth/privatefile.h"
#include <mbedtls/gcm.h>
#include <mbedtls/platform_util.h>
#include <psp2/kernel/rng.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HEAD 16u
#define TAG 16u
static const unsigned char magic[4]={'V','D','P',1};
static bool rw(int fd,unsigned char *buf,size_t n,bool writing){
    size_t pos=0;while(pos<n){int r=writing?sceIoWrite(fd,buf+pos,n-pos):sceIoRead(fd,buf+pos,n-pos);if(r<=0)return false;pos+=(size_t)r;}return true;
}
static bool aad(const char *path,const unsigned char header[HEAD],unsigned char *a,size_t *n){
    size_t len=strlen(path);if(len>400)return false;
    memcpy(a,header,HEAD);memcpy(a+HEAD,path,len);*n=HEAD+len;return true;
}
int privatefile_read(const char *path,const unsigned char key[32],size_t max,unsigned char **out,size_t *n){
    *out=NULL;*n=0;
    SceUID fd=sceIoOpen(path,SCE_O_RDONLY,0);
    if(fd<0){SceIoStat st;if(sceIoGetstat(path,&st)>=0)return -1;
        char bak[416];if(snprintf(bak,sizeof bak,"%s.bak",path)>=(int)sizeof bak)return -1;
        fd=sceIoOpen(bak,SCE_O_RDONLY,0);if(fd<0)return sceIoGetstat(bak,&st)<0?0:-1;
    }
    SceOff sz=sceIoLseek(fd,0,SCE_SEEK_END);
    if(sz<(SceOff)(HEAD+TAG)||sz>(SceOff)(max+HEAD+TAG)||sceIoLseek(fd,0,SCE_SEEK_SET)<0){sceIoClose(fd);return -1;}
    size_t len=(size_t)sz-HEAD-TAG;
    unsigned char *cipher=malloc(len?len:1),*plain=malloc(len+1);
    unsigned char header[HEAD],tag[TAG],a[HEAD+400];size_t an=0;
    bool ok=cipher&&plain&&rw(fd,header,HEAD,false)&&!memcmp(header,magic,4)&&rw(fd,cipher,len,false)&&rw(fd,tag,TAG,false)&&aad(path,header,a,&an);
    sceIoClose(fd);
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    if(ok)ok=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256)==0&&
      mbedtls_gcm_auth_decrypt(&ctx,len,header+4,12,a,an,tag,TAG,cipher,plain)==0;
    mbedtls_gcm_free(&ctx);free(cipher);
    if(!ok){if(plain){mbedtls_platform_zeroize(plain,len+1);free(plain);}return -1;}
    plain[len]=0;*out=plain;*n=len;return 1;
}
bool privatefile_write(const char *path,const unsigned char key[32],const unsigned char *data,size_t n){
    if(n>6u*1024u*1024u||(!data&&n))return false;
    char tmp[416],bak[416];if(snprintf(tmp,sizeof tmp,"%s.tmp",path)>=(int)sizeof tmp||snprintf(bak,sizeof bak,"%s.bak",path)>=(int)sizeof bak)return false;
    unsigned char header[HEAD],tag[TAG],a[HEAD+400];size_t an=0;
    unsigned char *cipher=malloc(n?n:1);if(!cipher)return false;
    memcpy(header,magic,4);
    bool ok=sceKernelGetRandomNumber(header+4,12)>=0&&aad(path,header,a,&an);
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    if(ok)ok=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256)==0&&
      mbedtls_gcm_crypt_and_tag(&ctx,MBEDTLS_GCM_ENCRYPT,n,header+4,12,a,an,data,cipher,TAG,tag)==0;
    mbedtls_gcm_free(&ctx);
    if(ok){
        SceUID fd=sceIoOpen(tmp,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
        if(fd<0)ok=false;
        else {ok=rw(fd,header,HEAD,true)&&rw(fd,cipher,n,true)&&rw(fd,tag,TAG,true)&&sceIoSyncByFd(fd,0)>=0;if(sceIoClose(fd)<0)ok=false;}
    }
    free(cipher);
    if(ok){
        /* Keep old file until the replacement is durably written. */
        SceIoStat st;bool had=sceIoGetstat(path,&st)>=0;
        if(had){sceIoRemove(bak);ok=sceIoRename(path,bak)>=0;}
        if(ok&&sceIoRename(tmp,path)<0){if(had)sceIoRename(bak,path);ok=false;}
        if(ok&&sceIoSync("ux0:",0)<0)ok=false;
        if(ok){sceIoRemove(bak);sceIoSync("ux0:",0);}
    }
    if(!ok)sceIoRemove(tmp);
    return ok;
}
