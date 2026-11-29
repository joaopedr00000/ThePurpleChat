#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/psp2/io" "$tmp/psp2/kernel"
cat > "$tmp/psp2/io/fcntl.h" <<'EOF'
#pragma once
#include <fcntl.h>
#include <stddef.h>
#include <sys/types.h>
typedef int SceUID;
typedef off_t SceOff;
#define SCE_SEEK_END SEEK_END
#define SCE_SEEK_SET SEEK_SET
#define SCE_O_RDONLY O_RDONLY
#define SCE_O_WRONLY O_WRONLY
#define SCE_O_CREAT O_CREAT
#define SCE_O_TRUNC O_TRUNC
int sceIoOpen(const char *,int,int);
int sceIoRead(int,void *,size_t);
int sceIoWrite(int,const void *,size_t);
int sceIoClose(int);
int sceIoSyncByFd(int,int);
int sceIoSync(const char *,int);
int sceIoRemove(const char *);
int sceIoRename(const char *,const char *);
SceOff sceIoLseek(int,SceOff,int);
EOF
cat > "$tmp/psp2/io/stat.h" <<'EOF'
#pragma once
#include <sys/stat.h>
typedef struct stat SceIoStat;
int sceIoMkdir(const char *,int);
int sceIoGetstat(const char *,SceIoStat *);
EOF
cat > "$tmp/psp2/kernel/rng.h" <<'EOF'
#pragma once
#include <stddef.h>
int sceKernelGetRandomNumber(void *,size_t);
EOF
cat > "$tmp/console.h" <<'EOF'
#pragma once
void console_logf(const char *,...);
EOF
cat > "$tmp/compat.h" <<'EOF'
#include <mbedtls/version.h>
#include <mbedtls/pkcs5.h>
#if MBEDTLS_VERSION_NUMBER < 0x03060000
static inline int host_pbkdf2(mbedtls_md_type_t type,const unsigned char *p,size_t pn,
  const unsigned char *s,size_t sn,unsigned int rounds,uint32_t kn,unsigned char *k){
    mbedtls_md_context_t ctx;mbedtls_md_init(&ctx);
    int rc=mbedtls_md_setup(&ctx,mbedtls_md_info_from_type(type),1);
    if(!rc)rc=mbedtls_pkcs5_pbkdf2_hmac(&ctx,p,pn,s,sn,rounds,kn,k);
    mbedtls_md_free(&ctx);return rc;
}
#define mbedtls_pkcs5_pbkdf2_hmac_ext host_pbkdf2
#endif
EOF
cat > "$tmp/test.c" <<'EOF'
#include "auth/tokenstore.h"
#include "auth/privatefile.h"
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <assert.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
static int fail_write,fail_rng;
/* Match real Vita hardware: 0600 is rejected for newly created files. */
int sceIoOpen(const char *p,int f,int m){if((f&O_CREAT)&&m!=0666)return -1;return open(p,f,m);}
int sceIoRead(int f,void *p,size_t n){return (int)read(f,p,n);}
int sceIoWrite(int f,const void *p,size_t n){if(fail_write){fail_write=0;return -1;}return (int)write(f,p,n);}
int sceIoClose(int f){return close(f);}
int sceIoSyncByFd(int f,int x){(void)x;return fsync(f);}
int sceIoSync(const char *p,int x){(void)p;(void)x;return 0;}
int sceIoRemove(const char *p){return unlink(p);}
int sceIoRename(const char *a,const char *b){return rename(a,b);}
SceOff sceIoLseek(int fd,SceOff off,int whence){return lseek(fd,off,whence);}
int sceIoMkdir(const char *p,int m){return mkdir(p,m);}
int sceIoGetstat(const char *p,SceIoStat *st){return stat(p,st);}
int sceKernelGetRandomNumber(void *p,size_t n){if(fail_rng){fail_rng=0;return -1;}return getrandom(p,n,0)==(ssize_t)n?0:-1;}
void console_logf(const char *fmt,...){(void)fmt;}
#define DIR "ux0:data/tpc-demo/account/"
static void legacy(const char *path,const char *plain){
    const unsigned char key[]={0x9e,0x3f,0xa1,0x77,0x42,0xdb,0x10,0x8c,0x55,0x2a,0xe4,0x63,0xbf,0x19,0x7d,0xc0};
    FILE *f=fopen(path,"wb");assert(f);for(size_t i=0;i<strlen(plain);i++)assert(fputc((unsigned char)plain[i]^key[i%16],f)!=EOF);assert(!fclose(f));
}
int main(int argc,char **argv){
    assert(argc==2&&!chdir(argv[1]));char out[128];account_t a[ACCOUNTS_MAX];
    assert(!tokenstore_exists()&&!tokenstore_save("fake-token")&&!tokenstore_load(out,sizeof out));
    assert(!mkdir("ux0:data",0700)&&!mkdir("ux0:data/tpc-demo",0700)&&!mkdir("ux0:data/tpc-demo/account",0700));
    legacy(DIR "session.bin","fake-legacy-token");
    legacy(DIR "accounts.bin","123\tExample\t\tfake-legacy-token\n");
    fail_rng=1;assert(!tokenstore_open("test password only",true));
    assert(!access(DIR "session.bin",F_OK)&&!access(DIR "accounts.bin",F_OK));
    assert(tokenstore_open("test password only",true));
    assert(access(DIR "session.bin",F_OK)&&access(DIR "accounts.bin",F_OK));
    assert(tokenstore_load(out,sizeof out)&&!strcmp(out,"fake-legacy-token"));
    assert(accounts_load(a,ACCOUNTS_MAX)==1&&!strcmp(a[0].id,"123"));
    unsigned char k1[32],k2[32],k3[32],*data=NULL;size_t len=0;
    assert(tokenstore_account_key("123","personal-notes",k1));
    assert(tokenstore_account_key("456","personal-notes",k2)&&memcmp(k1,k2,32));
    assert(tokenstore_account_key("123","image-cache",k3)&&memcmp(k1,k3,32));
    assert(privatefile_write(DIR "note.vdp",k1,(const unsigned char*)"private note",12));
    assert(privatefile_read(DIR "note.vdp",k2,1024,&data,&len)==-1&&!data);
    assert(privatefile_read(DIR "note.vdp",k1,1024,&data,&len)==1&&len==12&&!memcmp(data,"private note",12));free(data);
    assert(!rename(DIR "note.vdp",DIR "other.vdp"));
    assert(privatefile_read(DIR "other.vdp",k1,1024,&data,&len)==-1&&!data);
    assert(!rename(DIR "other.vdp",DIR "note.vdp.bak"));
    assert(privatefile_read(DIR "note.vdp",k1,1024,&data,&len)==1&&len==12);free(data);
    assert(privatefile_write(DIR "note.vdp",k1,(const unsigned char*)"replacement",11));
    assert(privatefile_read(DIR "note.vdp",k1,1024,&data,&len)==1&&len==11);free(data);
    assert(tokenstore_save("fake-new-token"));
    fail_write=1;assert(!tokenstore_save("fake-interrupted"));
    tokenstore_lock();assert(!tokenstore_load(out,sizeof out)&&!accounts_load(a,ACCOUNTS_MAX));
    assert(!tokenstore_open("wrong password",false));
    assert(tokenstore_open("test password only",false));
    assert(tokenstore_load(out,sizeof out)&&!strcmp(out,"fake-new-token"));
    assert(accounts_add("fake-second","Another","456",""));
    assert(accounts_remove("123")&&accounts_load(a,ACCOUNTS_MAX)==1&&!strcmp(a[0].id,"456"));
    tokenstore_clear();assert(!tokenstore_load(out,sizeof out));
    tokenstore_lock();assert(tokenstore_open("test password only",false));
    assert(!tokenstore_load(out,sizeof out)&&accounts_load(a,ACCOUNTS_MAX)==1);
    assert(tokenstore_protection()==TOKENSTORE_PASSWORD);
    assert(!tokenstore_change_protection("wrong password",NULL));
    assert(tokenstore_protection()==TOKENSTORE_PASSWORD);
    assert(tokenstore_account_key("456","personal-notes",k1));
    assert(tokenstore_save("fake-second"));
    assert(tokenstore_change_protection("test password only",NULL));
    assert(tokenstore_protection()==TOKENSTORE_AUTOMATIC);
    tokenstore_lock();assert(tokenstore_open(NULL,false));
    assert(tokenstore_load(out,sizeof out)&&!strcmp(out,"fake-second"));
    assert(tokenstore_account_key("456","personal-notes",k2)&&!memcmp(k1,k2,32));
    fail_write=1;assert(!tokenstore_change_protection(NULL,"new password test"));
    tokenstore_lock();assert(tokenstore_open(NULL,false));
    assert(tokenstore_change_protection(NULL,"new password test"));
    assert(tokenstore_protection()==TOKENSTORE_PASSWORD);
    assert(access(DIR "session.key",F_OK)!=0);
    tokenstore_lock();assert(!tokenstore_open(NULL,false));
    assert(!tokenstore_open("test password only",false));
    assert(tokenstore_open("new password test",false));
    assert(tokenstore_account_key("456","personal-notes",k2)&&!memcmp(k1,k2,32));
    assert(tokenstore_load(out,sizeof out)&&!strcmp(out,"fake-second"));
    tokenstore_lock();
    const char *path=!access(DIR "vault.a",F_OK)?DIR "vault.a":DIR "vault.b";
    int fd=open(path,O_RDWR);assert(fd>=0&&lseek(fd,-1,SEEK_END)>=0);
    unsigned char byte;assert(read(fd,&byte,1)==1&&lseek(fd,-1,SEEK_END)>=0);
    byte^=1;assert(write(fd,&byte,1)==1&&!close(fd));
    assert(!tokenstore_open("new password test",false)&&!tokenstore_load(out,sizeof out));
    assert(!unlink(path));
    assert(!unlink(DIR "vault.keyring"));
    assert(tokenstore_protection()==TOKENSTORE_AUTOMATIC);
    assert(tokenstore_open(NULL,true));
    char long_name[128];memset(long_name,'N',sizeof long_name-1);long_name[sizeof long_name-1]=0;
    assert(tokenstore_save_account("fake-auto-token",long_name,"789",""));
    tokenstore_lock();assert(tokenstore_open(NULL,false));
    assert(tokenstore_load(out,sizeof out)&&!strcmp(out,"fake-auto-token"));
    assert(accounts_load(a,ACCOUNTS_MAX)==1&&!strcmp(a[0].id,"789")&&strlen(a[0].name)==63);
    fail_write=1;assert(!tokenstore_save_account("fake-failed","Other","987",""));
    tokenstore_lock();assert(tokenstore_open(NULL,false));
    assert(tokenstore_load(out,sizeof out)&&!strcmp(out,"fake-auto-token"));
    assert(accounts_load(a,ACCOUNTS_MAX)==1&&!strcmp(a[0].id,"789"));
    puts("vault host tests passed");return 0;
}
EOF
sanitizers=(-fsanitize=address,undefined -fno-omit-frame-pointer)
if [[ "${VD_HOST_SANITIZE:-1}" == 0 ]]; then sanitizers=(); fi
cc -std=c11 -D_GNU_SOURCE -g -O1 -Wall -Wextra \
  "${sanitizers[@]}" \
  -I"$tmp" -I"$root/src" -include "$tmp/compat.h" \
  "$root/src/auth/tokenstore.c" "$root/src/auth/privatefile.c" "$tmp/test.c" -lmbedcrypto -o "$tmp/test"
mkdir "$tmp/data"
"$tmp/test" "$tmp/data"
