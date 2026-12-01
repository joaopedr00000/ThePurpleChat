#ifndef TPC_DOWNLOAD_POLICY_H
#define TPC_DOWNLOAD_POLICY_H
#include <string.h>
#include <stddef.h>
#include <strings.h>
#define TPC_DOWNLOAD_DIR "ux0:Downloads/DiscordDownloads"
#define TPC_DOWNLOAD_LIMIT (256*1024*1024)
#define TPC_DOWNLOAD_MAX_FILES 10
static inline int download_id(const char *s){
    if(!s)return 0;
    size_t n=strlen(s);if(n<15||n>22)return 0;
    for(size_t i=0;i<n;i++)if(s[i]<'0'||s[i]>'9')return 0;
    return 1;
}
static inline int download_url_ok(const char *url){
    if(!url||strpbrk(url,"\r\n\t "))return 0;
    const char *p="https://cdn.discordapp.com/attachments/";
    const char *q="https://media.discordapp.net/attachments/";
    return !strncmp(url,p,strlen(p))||!strncmp(url,q,strlen(q));
}
static inline void download_safe_name(const char *src,char *dst,size_t cap){
    size_t n=0;if(!cap)return;
    if(!src)src="";
    for(const unsigned char *p=(const unsigned char*)src;*p&&n+1<cap;p++){
        unsigned c=*p;
        /* Never interpret a remote filename as a path or device name. */
        if(c<32||c>=127||strchr("/\\:*?\"<>|",c))c='_';
        if(!n&&(c=='.'||c==' '))c='_';
        dst[n++]=(char)c;
    }
    while(n&&(dst[n-1]=='.'||dst[n-1]==' '))n--;
    dst[n]=0;
    if(!n){const char *fallback="attachment";size_t k=strlen(fallback);if(k>=cap)k=cap-1;memcpy(dst,fallback,k);dst[k]=0;}
}
#endif
