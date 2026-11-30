#ifndef TPC_BG_LAB_LOG_H
#define TPC_BG_LAB_LOG_H
#include <psp2/io/fcntl.h>
#include <string.h>
#define TPC_BG_LOG "ux0:data/TPC-BG-Lab1.log"
static inline int lab_append(const char *line){
    SceUID fd=sceIoOpen(TPC_BG_LOG,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0600);
    if(fd<0)return fd;
    int n=(int)strlen(line);
    int rc=sceIoWrite(fd,line,n);
    sceIoClose(fd);
    return rc==n?0:-1;
}
#endif
