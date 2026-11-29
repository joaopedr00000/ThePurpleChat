#include "storage.h"
#include <stdint.h>
#include <psp2/io/stat.h>

#define ROOT "ux0:data/tpc-demo"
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

bool storage_prepare(void){
    static const char *const dirs[]={
        "ux0:data",ROOT,ROOT "/logs",ROOT "/cache",ROOT "/cache/images",
        ROOT "/media",ROOT "/media/sounds",ROOT "/account",
        ROOT "/account/notes",ROOT "/account/favorites",ROOT "/account/folders",
        ROOT "/settings",ROOT "/updates"
    };
    for(unsigned i=0;i<sizeof dirs/sizeof dirs[0];i++)if(!directory(dirs[i]))return false;
    return true;
}
