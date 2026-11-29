#include "voice/dave_frame.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
int LLVMFuzzerTestOneInput(const uint8_t *data,size_t size){
    uint8_t key[16]={0},plain[4096],sealed[4112];uint32_t nonce=0;
    if(size>sizeof plain)return 0;
    (void)dave_frame_peek_nonce(data,size,&nonce);
    (void)dave_frame_decrypt(key,data,size,plain,sizeof plain,&nonce);
    if(size){
        int n=dave_frame_encrypt(key,42,data,size,sealed,sizeof sealed);
        assert(n>0);
        assert(dave_frame_decrypt(key,sealed,(size_t)n,plain,sizeof plain,&nonce)==(int)size);
        assert(nonce==42&&!memcmp(data,plain,size));
        sealed[0]^=1;
        assert(dave_frame_decrypt(key,sealed,(size_t)n,plain,sizeof plain,NULL)<0);
    }
    return 0;
}
