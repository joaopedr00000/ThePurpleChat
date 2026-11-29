#include "auth/tokenstore.h"
#include "console.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/rng.h>
#include <mbedtls/gcm.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>

/* V1: authenticated header (magic/version, 16-byte salt, 12-byte nonce,
 * 64-bit LE generation), ciphertext, 16-byte GCM tag.
 * Two alternating slots protect the previous verified state on interruption.
 * This format is not rollback-proof against someone who controls the card. */
#define DIR "ux0:data/cordless"
#define LEGACY_SESSION DIR "/session.bin"
#define LEGACY_ACCOUNTS DIR "/accounts.bin"
#define ITERATIONS 600000u
#define HDR 44u
#define TAG 16u
static const unsigned char magic[8]={'V','D','V','A','U','L','T',1};
static const char *const slots[]={DIR "/vault.a",DIR "/vault.b"};
typedef struct { uint32_t count; char active[128]; account_t accounts[ACCOUNTS_MAX]; } vault_state;
#define RECORD (HDR+sizeof(vault_state)+TAG)
static vault_state state;
static unsigned char master[32],salt[16];
static uint64_t generation;
static int active_slot=-1;
static bool unlocked;
static void wipe(void *p,size_t n){mbedtls_platform_zeroize(p,n);}
static bool exists(const char *p){SceIoStat st;return sceIoGetstat(p,&st)>=0;}
static uint64_t read64(const unsigned char *p){
    uint64_t v=0;for(unsigned i=0;i<8;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static void put64(unsigned char *p,uint64_t v){for(unsigned i=0;i<8;i++)p[i]=(unsigned char)(v>>(8*i));}
static bool text_ok(const char *p,size_t n){return memchr(p,0,n)!=NULL;}
static bool valid(const vault_state *s){
    if(s->count>ACCOUNTS_MAX||!text_ok(s->active,sizeof s->active))return false;
    for(unsigned i=0;i<s->count;i++){
        const account_t *a=&s->accounts[i];
        if(!text_ok(a->token,sizeof a->token)||!text_ok(a->name,sizeof a->name)||
           !text_ok(a->id,sizeof a->id)||!text_ok(a->avatar,sizeof a->avatar)||
           !a->token[0]||!a->id[0])return false;
        for(unsigned j=0;j<i;j++)if(!strcmp(a->id,s->accounts[j].id))return false;
    }
    return true;
}
static bool read_exact(const char *p,unsigned char *b,size_t n){
    SceUID fd=sceIoOpen(p,SCE_O_RDONLY,0);if(fd<0)return false;
    size_t pos=0;unsigned char extra;
    while(pos<n){int r=sceIoRead(fd,b+pos,n-pos);if(r<=0)break;pos+=(size_t)r;}
    bool ok=pos==n&&sceIoRead(fd,&extra,1)==0;
    sceIoClose(fd);return ok;
}
static bool derive(const char *password,const unsigned char *s,unsigned char *key){
    if(!password||!password[0]||strlen(password)>255)return false;
    return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,(const unsigned char*)password,
        strlen(password),s,16,ITERATIONS,32,key)==0;
}
static bool decrypt(const unsigned char *b,const unsigned char *key,vault_state *out){
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    bool ok=!memcmp(b,magic,8)&&read64(b+36)>0&&
        mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256)==0&&
        mbedtls_gcm_auth_decrypt(&ctx,sizeof *out,b+24,12,b,HDR,b+HDR+sizeof *out,TAG,
                                b+HDR,(unsigned char*)out)==0&&valid(out);
    mbedtls_gcm_free(&ctx);if(!ok)wipe(out,sizeof *out);return ok;
}
static bool persist(const vault_state *next){
    if(!unlocked||generation==UINT64_MAX||!valid(next))return false;
    unsigned char b[RECORD],check[RECORD];vault_state recovered;
    memset(b,0,sizeof b);memcpy(b,magic,8);memcpy(b+8,salt,16);
    put64(b+36,generation+1);
    bool ok=sceKernelGetRandomNumber(b+24,12)>=0;
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    if(ok)ok=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,master,256)==0&&
        mbedtls_gcm_crypt_and_tag(&ctx,MBEDTLS_GCM_ENCRYPT,sizeof *next,b+24,12,b,HDR,
            (const unsigned char*)next,b+HDR,TAG,b+HDR+sizeof *next)==0;
    mbedtls_gcm_free(&ctx);
    int dest=active_slot==0?1:0;
    bool opened=false;
    if(ok){
        sceIoMkdir("ux0:data",0777);sceIoMkdir(DIR,0777);
        SceUID fd=sceIoOpen(slots[dest],SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
        if(fd<0)ok=false;
        else{
            opened=true;size_t pos=0;
            while(pos<sizeof b){int r=sceIoWrite(fd,b+pos,sizeof b-pos);if(r<=0)break;pos+=(size_t)r;}
            ok=pos==sizeof b&&sceIoSyncByFd(fd,0)>=0;
            if(sceIoClose(fd)<0)ok=false;
            if(sceIoSync("ux0:",0)<0)ok=false;
        }
    }
    if(ok)ok=read_exact(slots[dest],check,sizeof check)&&!memcmp(b,check,sizeof b)&&
        decrypt(check,master,&recovered)&&!memcmp(next,&recovered,sizeof recovered);
    if(ok){
        int old=active_slot;
        state=*next;generation++;active_slot=dest;
        /* The old slot is removed only after authenticated readback. */
        if(old>=0){sceIoRemove(slots[old]);sceIoSync("ux0:",0);}
    }else if(opened){sceIoRemove(slots[dest]);sceIoSync("ux0:",0);}
    wipe(b,sizeof b);wipe(check,sizeof check);wipe(&recovered,sizeof recovered);
    return ok;
}
void tokenstore_lock(void){
    wipe(&state,sizeof state);wipe(master,sizeof master);wipe(salt,sizeof salt);
    generation=0;active_slot=-1;unlocked=false;
}
bool tokenstore_exists(void){return exists(slots[0])||exists(slots[1]);}
bool tokenstore_unlocked(void){return unlocked;}

/* Legacy XOR is read-only, exclusively for explicitly authorized migration.
 * No new legacy files are ever written. Refuse malformed legacy data rather
 * than discard accounts. */
static int legacy_read(const char *p,unsigned char *b,size_t cap){
    static const unsigned char legacy_key[16]={
        0x9e,0x3f,0xa1,0x77,0x42,0xdb,0x10,0x8c,0x55,0x2a,0xe4,0x63,0xbf,0x19,0x7d,0xc0};
    b[0]=0;
    if(!exists(p))return 0;
    SceUID fd=sceIoOpen(p,SCE_O_RDONLY,0);if(fd<0)return -1;
    size_t pos=0;
    while(pos<cap){int r=sceIoRead(fd,b+pos,cap-pos);if(r<0){sceIoClose(fd);return -1;}if(!r)break;pos+=(size_t)r;}
    sceIoClose(fd);if(pos>=cap)return -1;
    for(size_t i=0;i<pos;i++)b[i]^=legacy_key[i&15];
    if(memchr(b,0,pos))return -1;
    b[pos]=0;return (int)pos;
}
static bool copy_field(char *dst,size_t cap,const char *src){
    size_t n=strlen(src);if(n>=cap)return false;memset(dst,0,cap);memcpy(dst,src,n);return true;
}
static bool migrate(vault_state *s){
    unsigned char b[4097];bool ok=false;
    int n=legacy_read(LEGACY_SESSION,b,sizeof b);
    if(n<0||(n&&!copy_field(s->active,sizeof s->active,(char*)b)))goto done;
    n=legacy_read(LEGACY_ACCOUNTS,b,sizeof b);
    if(n<0)goto done;
    char *p=(char*)b;
    while(*p){
        char *line=p,*end=strchr(p,'\n');if(!end)goto done;*end=0;p=end+1;
        char *fields[4];fields[0]=line;
        for(int i=1;i<4;i++){char *t=strchr(fields[i-1],'\t');if(!t)goto done;*t=0;fields[i]=t+1;}
        if(strchr(fields[3],'\t')||s->count>=ACCOUNTS_MAX)goto done;
        account_t *a=&s->accounts[s->count++];
        if(!copy_field(a->id,sizeof a->id,fields[0])||
           !copy_field(a->name,sizeof a->name,fields[1])||
           !copy_field(a->avatar,sizeof a->avatar,fields[2])||
           !copy_field(a->token,sizeof a->token,fields[3]))goto done;
    }
    ok=valid(s);
done:
    wipe(b,sizeof b);return ok;
}
bool tokenstore_open(const char *password,bool create){
    tokenstore_lock();
    if(!password||!password[0])return false;
    if(tokenstore_exists()){
        unsigned char b[RECORD],key[32];vault_state candidate;
        for(int i=0;i<2;i++){
            if(read_exact(slots[i],b,sizeof b)&&!memcmp(b,magic,8)&&
               derive(password,b+8,key)&&decrypt(b,key,&candidate)&&
               read64(b+36)>generation){
                state=candidate;memcpy(master,key,32);memcpy(salt,b+8,16);
                generation=read64(b+36);active_slot=i;unlocked=true;
            }
            wipe(b,sizeof b);wipe(key,sizeof key);wipe(&candidate,sizeof candidate);
        }
        return unlocked;
    }
    if(!create)return false;
    vault_state initial={0};
    bool ok=migrate(&initial)&&sceKernelGetRandomNumber(salt,sizeof salt)>=0&&derive(password,salt,master);
    if(ok){unlocked=true;ok=persist(&initial);}
    if(ok){
        /* Verified encrypted copy exists; flash deletion is not secure erasure. */
        if(exists(LEGACY_SESSION)&&sceIoRemove(LEGACY_SESSION)<0)console_logf("[vault] legacy session removal failed");
        if(exists(LEGACY_ACCOUNTS)&&sceIoRemove(LEGACY_ACCOUNTS)<0)console_logf("[vault] legacy account removal failed");
        sceIoSync("ux0:",0);
    }else tokenstore_lock();
    wipe(&initial,sizeof initial);return ok;
}
bool tokenstore_save(const char *token){
    if(!unlocked||!token||!token[0]||strlen(token)>=sizeof state.active)return false;
    if(!strcmp(state.active,token))return true;
    vault_state next=state;copy_field(next.active,sizeof next.active,token);
    bool ok=persist(&next);wipe(&next,sizeof next);return ok;
}
bool tokenstore_load(char *out,size_t cap){
    if(!out||!cap)return false;out[0]=0;
    return unlocked&&state.active[0]&&copy_field(out,cap,state.active);
}
void tokenstore_clear(void){
    if(!unlocked||!state.active[0])return;
    vault_state next=state;wipe(next.active,sizeof next.active);
    if(!persist(&next))console_logf("[vault] session removal failed");
    wipe(&next,sizeof next);
}
int accounts_load(account_t *out,int max){
    if(!out||max<=0)return 0;
    if(!unlocked)return 0;
    int n=(int)state.count;if(n>max)n=max;
    memcpy(out,state.accounts,(size_t)n*sizeof *out);return n;
}
bool accounts_add(const char *token,const char *name,const char *id,const char *avatar){
    if(!unlocked||!token||!token[0]||!id||!id[0])return false;
    vault_state next=state;unsigned i;
    for(i=0;i<next.count;i++)if(!strcmp(next.accounts[i].id,id))break;
    if(i==ACCOUNTS_MAX){wipe(&next,sizeof next);return false;}
    account_t *a=&next.accounts[i];
    bool ok=copy_field(a->token,sizeof a->token,token)&&copy_field(a->id,sizeof a->id,id)&&
        copy_field(a->name,sizeof a->name,name?name:"")&&copy_field(a->avatar,sizeof a->avatar,avatar?avatar:"");
    if(ok){if(i==next.count)next.count++;ok=!memcmp(&next,&state,sizeof next)||persist(&next);}
    wipe(&next,sizeof next);return ok;
}
bool accounts_remove(const char *id){
    if(!unlocked||!id)return false;
    vault_state next=state;unsigned i;
    for(i=0;i<next.count;i++)if(!strcmp(next.accounts[i].id,id))break;
    if(i==next.count){wipe(&next,sizeof next);return true;}
    memmove(&next.accounts[i],&next.accounts[i+1],(next.count-i-1)*sizeof(account_t));
    next.count--;wipe(&next.accounts[next.count],sizeof(account_t));
    bool ok=persist(&next);wipe(&next,sizeof next);return ok;
}
