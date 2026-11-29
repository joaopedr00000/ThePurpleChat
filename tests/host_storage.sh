#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/psp2/io"
cat > "$tmp/psp2/io/fcntl.h" <<'EOF'
#pragma once
#include <fcntl.h>
#include <unistd.h>
typedef int SceUID;
#define SCE_O_RDONLY O_RDONLY
#define SCE_O_WRONLY O_WRONLY
#define SCE_O_CREAT O_CREAT
#define SCE_O_TRUNC O_TRUNC
int sceIoOpen(const char*,int,int);
int sceIoRead(int,void*,size_t);
int sceIoWrite(int,const void*,size_t);
int sceIoClose(int);
int sceIoSyncByFd(int,int);
int sceIoSync(const char*,int);
int sceIoRemove(const char*);
EOF
cat > "$tmp/psp2/io/stat.h" <<'EOF'
#pragma once
#include <sys/stat.h>
typedef struct stat SceIoStat;
#define SCE_S_ISDIR S_ISDIR
#define SCE_S_ISREG S_ISREG
int sceIoGetstat(const char*,SceIoStat*);
int sceIoMkdir(const char*,int);
int sceIoRmdir(const char*);
EOF
cat > "$tmp/psp2/io/dirent.h" <<'EOF'
#pragma once
#include "stat.h"
#include "fcntl.h"
typedef struct {char d_name[256];SceIoStat d_stat;} SceIoDirent;
int sceIoDopen(const char*);
int sceIoDread(int,SceIoDirent*);
int sceIoDclose(int);
EOF
cat > "$tmp/test.c" <<'EOF'
#include "storage.h"
#include <psp2/io/dirent.h>
#include <assert.h>
#include <errno.h>
#include <dirent.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
static DIR *ds[40];
static int rc(int v){return v>=0?v:errno==ENOENT?(int)0x80010002u:-1;}
int sceIoGetstat(const char*p,SceIoStat*s){return rc(lstat(p,s));}
int sceIoMkdir(const char*p,int m){return rc(mkdir(p,m));}
int sceIoRmdir(const char*p){return rc(rmdir(p));}
int sceIoRemove(const char*p){return rc(unlink(p));}
int sceIoOpen(const char*p,int f,int m){if((f&O_CREAT)&&m!=0666)return -1;return rc(open(p,f,m));}
int sceIoRead(int f,void*p,size_t n){return read(f,p,n);}
int sceIoWrite(int f,const void*p,size_t n){return write(f,p,n);}
int sceIoClose(int f){return close(f);}
int sceIoSyncByFd(int f,int x){(void)x;return fsync(f);}
int sceIoSync(const char*p,int x){(void)p;(void)x;return 0;}
int sceIoDopen(const char*p){DIR*d=opendir(p);if(!d)return rc(-1);for(int i=0;i<40;i++)if(!ds[i]){ds[i]=d;return i;}closedir(d);return -1;}
int sceIoDread(int i,SceIoDirent*e){errno=0;struct dirent*d=readdir(ds[i]);if(!d)return errno?-1:0;snprintf(e->d_name,sizeof e->d_name,"%s",d->d_name);return fstatat(dirfd(ds[i]),d->d_name,&e->d_stat,AT_SYMLINK_NOFOLLOW)<0?-1:1;}
int sceIoDclose(int i){int r=closedir(ds[i]);ds[i]=NULL;return r;}
static void file(const char*p){FILE*f=fopen(p,"wb");assert(f);assert(fputs("test",f)>=0);assert(!fclose(f));}
int main(int argc,char**argv){
    assert(argc==2&&!chdir(argv[1]));
    assert(!mkdir("ux0:data",0700));
    assert(!mkdir("ux0:data/cordless",0700));
    assert(!mkdir("ux0:data/cordless/imgcache",0700));
    assert(!mkdir("ux0:data/cordless/AutoUpdate",0700));
    file("ux0:data/cordless/AutoUpdate/pending");
    file("ux0:data/cordless/imgcache/a");
    file("ux0:data/cordless/vault.a");
    file("ux0:data/unrelated.txt");
    assert(!storage_prepare());
    assert(!access("ux0:data/cordless/vault.a",F_OK));
    assert(!unlink("ux0:data/cordless/AutoUpdate/pending"));
    assert(!symlink("../unrelated.txt","ux0:data/cordless/unsafe"));
    assert(!storage_prepare());assert(!access("ux0:data/unrelated.txt",F_OK));
    assert(!unlink("ux0:data/cordless/unsafe"));
    assert(storage_prepare());assert(access("ux0:data/cordless",F_OK)!=0);
    assert(!access("ux0:data/unrelated.txt",F_OK));
    assert(!access("ux0:data/discord/cache/images",F_OK));
    assert(!access("ux0:data/discord/media/sounds",F_OK));
    file("ux0:data/discord/account/vault.a");
    assert(!mkdir("ux0:data/cordless",0700));file("ux0:data/cordless/new.txt");
    assert(storage_prepare());assert(!access("ux0:data/discord/account/vault.a",F_OK));
    assert(!access("ux0:data/cordless/new.txt",F_OK));
    puts("storage reset, scope and restart tests passed");
}
EOF
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I"$tmp" -Isrc src/storage.c "$tmp/test.c" -o "$tmp/test"
"$tmp/test" "$tmp"
