#include "auth/tokenstore.h"
#include "console.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/rng.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>

/* V1: authenticated header (magic/version, 16-byte salt, 12-byte nonce,
 * 64-bit LE generation), ciphertext, 16-byte GCM tag.
 * Two alternating slots protect the previous verified state on interruption.
 * This format is not rollback-proof against someone who controls the card. */
#define DIR "ux0:data/discord/account"
#define LEGACY_SESSION DIR "/session.bin"
#define LEGACY_ACCOUNTS DIR "/accounts.bin"
#define ITERATIONS 600000u
#define HDR 44u
#define TAG 16u
#define RING DIR "/vault.keyring"
#define RING_BAK RING ".bak"
#define RING_TMP RING ".tmp"
#define LOCAL_KEY DIR "/session.key"
#define RING_HDR 36u
#define RING_SIZE 84u
static const unsigned char ring_magic[7]={'V','D','K','E','Y',1,0};
static const unsigned char magic[8]={'V','D','V','A','U','L','T',2};
static const char *const slots[]={DIR "/vault.a",DIR "/vault.b"};
typedef struct { uint32_t count; char active[128]; account_t accounts[ACCOUNTS_MAX]; } vault_state;
typedef struct { unsigned char nonce[12],cipher[128],tag[16]; } sealed_token;
typedef struct { char name[64],id[24],avatar[40]; sealed_token token; } sealed_account;
typedef struct { uint32_t count; char active_id[24]; sealed_token active; sealed_account accounts[ACCOUNTS_MAX]; } sealed_state;
#define OLD_RECORD (HDR+sizeof(vault_state)+TAG)
#define RECORD (HDR+sizeof(sealed_state)+TAG)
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
/* Automatic storage uses a random local wrapping key, not a hardcoded
 * password or hardware binding. A copied key plus keyring and vault defeats
 * this mode. Password mode wraps the same root without the local key. */
static bool write_exact(const char *p,const unsigned char *b,size_t n){
    /* Real Vita hardware rejects mode 0600 (EINVAL). Match the original
       working client. This mode is not a Unix-style access-control boundary. */
    SceUID fd=sceIoOpen(p,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
    if(fd<0){console_logf("[vault] storage open failed 0x%08x",(unsigned)fd);return false;}
    size_t pos=0;while(pos<n){int r=sceIoWrite(fd,b+pos,n-pos);if(r<=0)break;pos+=(size_t)r;}
    bool ok=pos==n&&sceIoSyncByFd(fd,0)>=0;if(sceIoClose(fd)<0)ok=false;
    return ok;
}
static int read_ring(unsigned char b[RING_SIZE]){
    const char *p=exists(RING)?RING:exists(RING_BAK)?RING_BAK:NULL;
    if(!p)return 0;
    if(!read_exact(p,b,RING_SIZE)||memcmp(b,ring_magic,7)||b[7]>1)return -1;
    return 1;
}
int tokenstore_protection(void){
    unsigned char b[RING_SIZE];int rc=read_ring(b);
    int mode=rc<0?TOKENSTORE_ERROR:rc==1?(b[7]?TOKENSTORE_PASSWORD:TOKENSTORE_AUTOMATIC):
        tokenstore_exists()?TOKENSTORE_PASSWORD:TOKENSTORE_AUTOMATIC;
    wipe(b,sizeof b);return mode;
}
static bool get_wrap_key(const unsigned char b[RING_SIZE],const char *password,unsigned char key[32]){
    if(b[7])return derive(password,b+8,key);
    if(password&&password[0])return false;
    return read_exact(LOCAL_KEY,key,32);
}
static bool unwrap(const unsigned char b[RING_SIZE],const char *password,unsigned char root[32]){
    unsigned char key[32];mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    bool ok=get_wrap_key(b,password,key)&&mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256)==0&&
        mbedtls_gcm_auth_decrypt(&ctx,32,b+24,12,b,RING_HDR,b+68,16,b+36,root)==0;
    mbedtls_gcm_free(&ctx);wipe(key,sizeof key);if(!ok)wipe(root,32);return ok;
}
static bool local_key_create(unsigned char key[32]){
    if(exists(LOCAL_KEY))return read_exact(LOCAL_KEY,key,32);
    unsigned char check[32];
    bool ok=sceKernelGetRandomNumber(key,32)>=0&&write_exact(LOCAL_KEY,key,32)&&
        read_exact(LOCAL_KEY,check,32)&&!memcmp(key,check,32)&&sceIoSync("ux0:",0)>=0;
    if(!ok)sceIoRemove(LOCAL_KEY);
    wipe(check,sizeof check);return ok;
}
static bool ring_write(const unsigned char root[32],const char *password){
    unsigned char b[RING_SIZE]={0},key[32],check[RING_SIZE],decoded[32];
    memcpy(b,ring_magic,7);b[7]=password&&password[0]?1:0;
    sceIoMkdir("ux0:data",0777);sceIoMkdir(DIR,0777);
    bool ok=sceKernelGetRandomNumber(b+8,16)>=0&&sceKernelGetRandomNumber(b+24,12)>=0&&
        (b[7]?derive(password,b+8,key):local_key_create(key));
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    if(ok)ok=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256)==0&&
        mbedtls_gcm_crypt_and_tag(&ctx,MBEDTLS_GCM_ENCRYPT,32,b+24,12,b,RING_HDR,root,b+36,16,b+68)==0;
    mbedtls_gcm_free(&ctx);
    if(ok)ok=write_exact(RING_TMP,b,sizeof b)&&read_exact(RING_TMP,check,sizeof check)&&
        !memcmp(b,check,sizeof b)&&unwrap(check,password,decoded)&&!memcmp(root,decoded,32);
    bool moved=false;
    if(ok&&exists(RING)){
        if(exists(RING_BAK)&&sceIoRemove(RING_BAK)<0)ok=false;
        if(ok){moved=sceIoRename(RING,RING_BAK)>=0;ok=moved;}
    }
    if(ok&&sceIoRename(RING_TMP,RING)<0){
        if(moved)sceIoRename(RING_BAK,RING);ok=false;
    }
    if(ok){
        /* Commit point: the new authenticated record is now the primary. */
        if(sceIoSync("ux0:",0)<0)console_logf("[vault] keyring sync warning");
        if(exists(RING_BAK)&&sceIoRemove(RING_BAK)<0)console_logf("[vault] old keyring removal failed");
        if(b[7]&&exists(LOCAL_KEY)&&sceIoRemove(LOCAL_KEY)<0)console_logf("[vault] local key removal failed");
        sceIoSync("ux0:",0);
    }else sceIoRemove(RING_TMP);
    wipe(b,sizeof b);wipe(key,sizeof key);wipe(check,sizeof check);wipe(decoded,sizeof decoded);return ok;
}
static bool same_key(const unsigned char a[32],const unsigned char b[32]){
    unsigned diff=0;for(unsigned i=0;i<32;i++)diff|=a[i]^b[i];return diff==0;
}
bool tokenstore_change_protection(const char *current,const char *next){
    if(!unlocked||(next&&strlen(next)<12))return false;
    unsigned char b[RING_SIZE],root[32];int rc=read_ring(b);
    bool ok=rc==1?unwrap(b,current,root)&&same_key(root,master):
        rc==0&&derive(current,salt,root)&&same_key(root,master);
    if(ok)ok=ring_write(master,next);
    wipe(b,sizeof b);wipe(root,sizeof root);return ok;
}
/* Per-account and per-purpose keys. The master remains the common trust root. */
static bool scoped_key(const unsigned char root[32],const char *id,const char *purpose,unsigned char key[32]){
    char label[96];int n=snprintf(label,sizeof label,"VitaDiscord/v2/%s/%s",purpose,id);
    if(n<0||n>=(int)sizeof label)return false;
    return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),root,32,
                         (const unsigned char*)label,(size_t)n,key)==0;
}
bool tokenstore_account_key(const char *id,const char *purpose,unsigned char key[32]){
    if(!key)return false;
    if(!unlocked||!id||!id[0]||strlen(id)>=24||strspn(id,"0123456789")!=strlen(id)||
       !purpose||!scoped_key(master,id,purpose,key)){wipe(key,32);return false;}
    return true;
}
static bool token_crypt(const unsigned char root[32],const char *id,const char *purpose,
                        char plain[128],sealed_token *box,bool seal){
    unsigned char key[32];mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    bool ok=scoped_key(root,id,purpose,key)&&mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256)==0;
    if(ok&&seal)ok=sceKernelGetRandomNumber(box->nonce,12)>=0&&
      mbedtls_gcm_crypt_and_tag(&ctx,MBEDTLS_GCM_ENCRYPT,128,box->nonce,12,
        (const unsigned char*)id,strlen(id),(const unsigned char*)plain,box->cipher,16,box->tag)==0;
    else if(ok)ok=mbedtls_gcm_auth_decrypt(&ctx,128,box->nonce,12,
        (const unsigned char*)id,strlen(id),box->tag,16,box->cipher,(unsigned char*)plain)==0;
    mbedtls_gcm_free(&ctx);wipe(key,sizeof key);return ok;
}
static bool encode(const vault_state *s,const unsigned char root[32],sealed_state *out){
    memset(out,0,sizeof *out);out->count=s->count;
    for(unsigned i=0;i<s->count;i++)if(s->active[0]&&!strcmp(s->active,s->accounts[i].token)){
        memcpy(out->active_id,s->accounts[i].id,sizeof out->active_id);break;
    }
    char plain[128];memcpy(plain,s->active,sizeof plain);
    bool ok=token_crypt(root,out->active_id,"active-session",plain,&out->active,true);
    for(unsigned i=0;ok&&i<s->count;i++){
        const account_t *a=&s->accounts[i];sealed_account *b=&out->accounts[i];
        memcpy(b->id,a->id,sizeof b->id);memcpy(b->name,a->name,sizeof b->name);
        memcpy(b->avatar,a->avatar,sizeof b->avatar);memcpy(plain,a->token,sizeof plain);
        ok=token_crypt(root,b->id,"credential",plain,&b->token,true);
    }
    wipe(plain,sizeof plain);return ok;
}
static bool decode(sealed_state *s,const unsigned char root[32],vault_state *out){
    memset(out,0,sizeof *out);
    if(s->count>ACCOUNTS_MAX||!text_ok(s->active_id,sizeof s->active_id))return false;
    out->count=s->count;
    bool ok=token_crypt(root,s->active_id,"active-session",out->active,&s->active,false);
    for(unsigned i=0;ok&&i<s->count;i++){
        sealed_account *a=&s->accounts[i];account_t *b=&out->accounts[i];
        if(!text_ok(a->id,sizeof a->id)){ok=false;break;}
        memcpy(b->id,a->id,sizeof b->id);memcpy(b->name,a->name,sizeof b->name);
        memcpy(b->avatar,a->avatar,sizeof b->avatar);
        ok=token_crypt(root,b->id,"credential",b->token,&a->token,false);
    }
    return ok&&valid(out);
}
static bool decrypt(const unsigned char *b,size_t len,const unsigned char *key,vault_state *out){
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);sealed_state payload;
    bool ok=!memcmp(b,magic,7)&&read64(b+36)>0&&
        mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256)==0;
    if(ok&&b[7]==1&&len==OLD_RECORD)
        ok=mbedtls_gcm_auth_decrypt(&ctx,sizeof *out,b+24,12,b,HDR,b+HDR+sizeof *out,TAG,b+HDR,(unsigned char*)out)==0&&valid(out);
    else if(ok&&b[7]==2&&len==RECORD)
        ok=mbedtls_gcm_auth_decrypt(&ctx,sizeof payload,b+24,12,b,HDR,b+HDR+sizeof payload,TAG,b+HDR,(unsigned char*)&payload)==0&&decode(&payload,key,out);
    else ok=false;
    mbedtls_gcm_free(&ctx);wipe(&payload,sizeof payload);if(!ok)wipe(out,sizeof *out);return ok;
}
static bool persist(const vault_state *next){
    if(!unlocked||generation==UINT64_MAX||!valid(next))return false;
    unsigned char b[RECORD],check[RECORD];vault_state recovered;sealed_state payload;
    memset(b,0,sizeof b);memcpy(b,magic,8);memcpy(b+8,salt,16);
    put64(b+36,generation+1);
    bool ok=sceKernelGetRandomNumber(b+24,12)>=0&&encode(next,master,&payload);
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    if(ok)ok=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,master,256)==0&&
        mbedtls_gcm_crypt_and_tag(&ctx,MBEDTLS_GCM_ENCRYPT,sizeof payload,b+24,12,b,HDR,
            (const unsigned char*)&payload,b+HDR,TAG,b+HDR+sizeof payload)==0;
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
        decrypt(check,sizeof check,master,&recovered)&&!memcmp(next,&recovered,sizeof recovered);
    if(ok){
        int old=active_slot;
        state=*next;generation++;active_slot=dest;
        /* The old slot is removed only after authenticated readback. */
        if(old>=0){sceIoRemove(slots[old]);sceIoSync("ux0:",0);}
    }else if(opened){sceIoRemove(slots[dest]);sceIoSync("ux0:",0);}
    wipe(b,sizeof b);wipe(check,sizeof check);wipe(&recovered,sizeof recovered);wipe(&payload,sizeof payload);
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
    unsigned char ring[RING_SIZE],root[32];int rc=read_ring(ring);
    bool has_vault=tokenstore_exists(),direct=rc==1;
    if(rc<0||(direct&&!unwrap(ring,password,root))||
       (!direct&&has_vault&&(!password||!password[0])))goto fail;
    if(has_vault){
        unsigned char b[RECORD],key[32];vault_state candidate;bool upgrade=false;
        for(int i=0;i<2;i++){
            size_t len=read_exact(slots[i],b,RECORD)?RECORD:read_exact(slots[i],b,OLD_RECORD)?OLD_RECORD:0;
            bool keyed=false;
            if(len&&!memcmp(b,magic,7)){if(direct){memcpy(key,root,32);keyed=true;}else keyed=derive(password,b+8,key);}
            if(keyed&&decrypt(b,len,key,&candidate)&&read64(b+36)>generation){
                state=candidate;memcpy(master,key,32);memcpy(salt,b+8,16);
                generation=read64(b+36);active_slot=i;unlocked=true;upgrade=b[7]==1;
            }
            wipe(b,sizeof b);wipe(key,sizeof key);wipe(&candidate,sizeof candidate);
        }
        #ifdef TPC_BG_LAB4
        if(upgrade)goto fail; /* read-only lab: never migrate or write shared account data */
        #else
        if(unlocked&&upgrade&&!persist(&state))goto fail;
        #endif
        if(!unlocked)goto fail;
        wipe(ring,sizeof ring);wipe(root,sizeof root);return true;
    }
    if(!create)goto fail;
    vault_state initial={0};
    bool ok=migrate(&initial)&&sceKernelGetRandomNumber(salt,sizeof salt)>=0;
    if(ok&&direct)memcpy(master,root,32);
    else if(ok)ok=sceKernelGetRandomNumber(master,32)>=0&&ring_write(master,password);
    if(ok){unlocked=true;ok=persist(&initial);}
    if(ok){
        if(exists(LEGACY_SESSION)&&sceIoRemove(LEGACY_SESSION)<0)console_logf("[vault] legacy session removal failed");
        if(exists(LEGACY_ACCOUNTS)&&sceIoRemove(LEGACY_ACCOUNTS)<0)console_logf("[vault] legacy account removal failed");
        sceIoSync("ux0:",0);
    }
    wipe(&initial,sizeof initial);
    if(!ok)goto fail;
    wipe(ring,sizeof ring);wipe(root,sizeof root);return true;
fail:
    tokenstore_lock();wipe(ring,sizeof ring);wipe(root,sizeof root);return false;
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
/* Commit the active session and roster together. Optional display metadata
 * must not prevent a successfully authenticated token from being saved. */
bool tokenstore_save_account(const char *token,const char *name,const char *id,const char *avatar){
    if(!unlocked||!token||!token[0]||!id||!id[0])return false;
    vault_state next=state;
    bool ok=copy_field(next.active,sizeof next.active,token);
    unsigned i=0;
    while(i<next.count&&strcmp(next.accounts[i].id,id))i++;
    if(ok&&i<ACCOUNTS_MAX){
        account_t *a=&next.accounts[i];
        ok=copy_field(a->token,sizeof a->token,token)&&copy_field(a->id,sizeof a->id,id);
        if(ok){
            memset(a->name,0,sizeof a->name);memset(a->avatar,0,sizeof a->avatar);
            snprintf(a->name,sizeof a->name,"%s",name?name:"");
            snprintf(a->avatar,sizeof a->avatar,"%s",avatar?avatar:"");
            if(i==next.count)next.count++;
        }
    }
    if(ok)ok=!memcmp(&next,&state,sizeof next)||persist(&next);
    wipe(&next,sizeof next);return ok;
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
