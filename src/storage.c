#include "storage.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>

#define ROOT "ux0:data/discord"
#define LEGACY "ux0:data/cordless"
#define MARK ROOT "/settings/.legacy-cleaned-v1"
#define NOENT 0x80010002u

static int missing(int r){return (uint32_t)r==NOENT;}
static bool directory(const char *p){
    SceIoStat st;int r=sceIoGetstat(p,&st);
    if(r<0){
        if(!missing(r))return false;
        if(sceIoMkdir(p,0777)<0&&sceIoGetstat(p,&st)<0)return false;
        r=sceIoGetstat(p,&st);
    }
    return r>=0&&SCE_S_ISDIR(st.st_mode);
}

/* Only invoked with the literal LEGACY root; never follows unknown entry
   types, accepts mount separators, or traverses outside the old directory. */
static bool remove_old_tree(const char *p,unsigned depth){
    if(depth>32)return false;
    SceIoStat st;int r=sceIoGetstat(p,&st);
    if(r<0)return missing(r);
    if(!SCE_S_ISDIR(st.st_mode))return false;
    SceUID d=sceIoDopen(p);if(d<0)return false;
    bool ok=true;SceIoDirent de;
    for(;;){
        memset(&de,0,sizeof de);r=sceIoDread(d,&de);
        if(r<=0){if(r<0)ok=false;break;}
        if(!memchr(de.d_name,0,sizeof de.d_name)){ok=false;break;}
        if(!strcmp(de.d_name,".")||!strcmp(de.d_name,".."))continue;
        if(!de.d_name[0]||strpbrk(de.d_name,"/:\\")){ok=false;break;}
        char child[1024];int n=snprintf(child,sizeof child,"%s/%s",p,de.d_name);
        if(n<0||(size_t)n>=sizeof child){ok=false;break;}
        if(SCE_S_ISDIR(de.d_stat.st_mode)){
            if(!remove_old_tree(child,depth+1)){ok=false;break;}
        }else if(SCE_S_ISREG(de.d_stat.st_mode)){
            r=sceIoRemove(child);if(r<0&&!missing(r)){ok=false;break;}
        }else{ok=false;break;}
    }
    if(sceIoDclose(d)<0)ok=false;
    if(!ok)return false;
    r=sceIoRmdir(p);return r>=0||missing(r);
}

static bool marked(void){
    unsigned char v=0,extra=0;SceUID f=sceIoOpen(MARK,SCE_O_RDONLY,0);
    if(f<0)return false;
    int n=sceIoRead(f,&v,1),tail=sceIoRead(f,&extra,1);
    sceIoClose(f);return n==1&&v==1&&tail==0;
}
bool storage_prepare(void){
    static const char *const dirs[]={
        "ux0:data",ROOT,ROOT "/logs",ROOT "/cache",ROOT "/cache/images",
        ROOT "/media",ROOT "/media/sounds",ROOT "/account",
        ROOT "/account/notes",ROOT "/account/favorites",ROOT "/account/folders",
        ROOT "/settings",ROOT "/updates"
    };
    for(unsigned i=0;i<sizeof dirs/sizeof dirs[0];i++)if(!directory(dirs[i]))return false;
    if(marked())return true;
    /* Preserve recovery files rather than erase an interrupted legacy update.
       This rare situation needs a manual repair before the reset. */
    SceIoStat pending;int r=sceIoGetstat(LEGACY "/AutoUpdate/pending",&pending);
    if(r>=0||!missing(r))return false;
    if(!remove_old_tree(LEGACY,0)||sceIoSync("ux0:",0)<0)return false;
    unsigned char v=1;SceUID f=sceIoOpen(MARK,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
    if(f<0)return false;
    bool ok=sceIoWrite(f,&v,1)==1&&sceIoSyncByFd(f,0)>=0;
    if(sceIoClose(f)<0)ok=false;
    if(sceIoSync("ux0:",0)<0)ok=false;
    if(!ok)sceIoRemove(MARK);
    return ok;
}
