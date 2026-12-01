#ifndef TPC_PEER_AUDIO_H
#define TPC_PEER_AUDIO_H
#include <stdint.h>
#include <string.h>
#define VOICE_PEER_AUDIO_MAX 128u
typedef struct {char id[24];int32_t gain;uint32_t muted;} voice_peer_audio;
/* Called under store_lock by the voice layer. Local preferences only. */
static inline int peer_audio_valid_id(const char *id){
    if(!id)return 0;
    unsigned i=0;for(;i<24&&id[i];i++)if(id[i]<'0'||id[i]>'9')return 0;
    return i>=15&&i<=22;
}
static inline int peer_audio_find(const voice_peer_audio *p,const char *id){
    if(!peer_audio_valid_id(id))return -1;
    for(unsigned i=0;i<VOICE_PEER_AUDIO_MAX;i++)if(!strcmp(p[i].id,id))return (int)i;
    return -1;
}
static inline int peer_audio_slot(voice_peer_audio *p,const char *id){
    if(!peer_audio_valid_id(id))return -1;
    int i=peer_audio_find(p,id);if(i>=0)return i;
    for(unsigned j=0;j<VOICE_PEER_AUDIO_MAX;j++)if(!p[j].id[0]){
        memcpy(p[j].id,id,strlen(id)+1);p[j].gain=100;p[j].muted=0;return (int)j;
    }
    return -1;
}
static inline int peer_audio_volume(const voice_peer_audio *p,const char *id){int i=peer_audio_find(p,id);return i<0?100:p[i].gain;}
static inline int peer_audio_muted(const voice_peer_audio *p,const char *id){int i=peer_audio_find(p,id);return i<0?0:(int)p[i].muted;}
static inline int peer_audio_effective(const voice_peer_audio *p,const char *id){int i=peer_audio_find(p,id);return i<0?100:p[i].muted?0:p[i].gain;}
static inline void peer_audio_set_volume(voice_peer_audio *p,const char *id,int gain){
    int i=peer_audio_slot(p,id);if(i<0)return;
    p[i].gain=gain<0?0:gain>200?200:gain;
    if(p[i].gain==100&&!p[i].muted)memset(&p[i],0,sizeof p[i]);
}
static inline int peer_audio_toggle(voice_peer_audio *p,const char *id){
    int i=peer_audio_slot(p,id);if(i<0)return -1;
    int r=(int)(p[i].muted=!p[i].muted);
    if(!r&&p[i].gain==100)memset(&p[i],0,sizeof p[i]);
    return r;
}
static inline unsigned peer_audio_snapshot(const voice_peer_audio *p,voice_peer_audio *out,unsigned cap){
    unsigned n=0;for(unsigned i=0;i<VOICE_PEER_AUDIO_MAX&&n<cap;i++)if(p[i].id[0])out[n++]=p[i];return n;
}
static inline int peer_audio_restore(voice_peer_audio *p,const voice_peer_audio *in,unsigned count){
    if(count>VOICE_PEER_AUDIO_MAX||(!in&&count))return 0;
    for(unsigned i=0;i<count;i++){
        if(!memchr(in[i].id,0,sizeof in[i].id)||!peer_audio_valid_id(in[i].id)||in[i].gain<0||in[i].gain>200||in[i].muted>1)return 0;
        for(unsigned j=0;j<i;j++)if(!strcmp(in[i].id,in[j].id))return 0;
    }
    memset(p,0,sizeof(*p)*VOICE_PEER_AUDIO_MAX);if(count)memcpy(p,in,count*sizeof(*p));return 1;
}
#endif
