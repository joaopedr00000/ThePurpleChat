#ifndef HOST_STORE_THREADMGR_H
#define HOST_STORE_THREADMGR_H
#include <stddef.h>
typedef int SceUID;
static inline int sceKernelCreateMutex(const char *n,int a,int b,void *o){(void)n;(void)a;(void)b;(void)o;return 1;}
static inline int sceKernelLockMutex(int i,int n,void *o){(void)i;(void)n;(void)o;return 0;}
static inline int sceKernelUnlockMutex(int i,int n){(void)i;(void)n;return 0;}
#endif
