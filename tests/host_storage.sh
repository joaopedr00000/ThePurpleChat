#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/psp2/io"
cat > "$tmp/psp2/io/stat.h" <<'EOF'
#pragma once
#include <sys/stat.h>
typedef struct stat SceIoStat;
#define SCE_S_ISDIR S_ISDIR
int sceIoGetstat(const char*,SceIoStat*);
int sceIoMkdir(const char*,int);
EOF
cat > "$tmp/test.c" <<'EOF'
#include "storage.h"
#include <psp2/io/stat.h>
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
static int rc(int v){return v>=0?v:errno==ENOENT?(int)0x80010002u:-1;}
int sceIoGetstat(const char*p,SceIoStat*s){return rc(lstat(p,s));}
int sceIoMkdir(const char*p,int m){return rc(mkdir(p,m));}
static void file(const char*p){FILE*f=fopen(p,"wb");assert(f);assert(fputs("preserve",f)>=0);assert(!fclose(f));}
static void unchanged(const char*p){char b[9]={0};FILE*f=fopen(p,"rb");assert(f);assert(fread(b,1,8,f)==8);assert(b[0]=='p'&&b[7]=='e'&&fgetc(f)==EOF);fclose(f);}
int main(int argc,char**argv){
    assert(argc==2&&!chdir(argv[1]));
    assert(!mkdir("ux0:data",0700));
    assert(!mkdir("ux0:data/cordless",0700));
    assert(!mkdir("ux0:data/cordless/AutoUpdate",0700));
    file("ux0:data/cordless/AutoUpdate/pending");
    file("ux0:data/cordless/vault.a");
    file("ux0:data/unrelated.txt");
    assert(storage_prepare());
    unchanged("ux0:data/cordless/vault.a");
    unchanged("ux0:data/cordless/AutoUpdate/pending");
    unchanged("ux0:data/unrelated.txt");
    assert(!access("ux0:data/tpc-demo/cache/images",F_OK));
    assert(!access("ux0:data/tpc-demo/media/sounds",F_OK));
    file("ux0:data/tpc-demo/account/vault.a");
    assert(storage_prepare());
    unchanged("ux0:data/tpc-demo/account/vault.a");
    unchanged("ux0:data/cordless/vault.a");
    assert(!rmdir("ux0:data/tpc-demo/cache/images"));
    file("ux0:data/tpc-demo/cache/images");
    assert(!storage_prepare());
    unchanged("ux0:data/tpc-demo/cache/images");
    unchanged("ux0:data/cordless/vault.a");
    puts("storage preservation and restart tests passed");
}
EOF
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I"$tmp" -Isrc src/storage.c "$tmp/test.c" -o "$tmp/test"
"$tmp/test" "$tmp"
