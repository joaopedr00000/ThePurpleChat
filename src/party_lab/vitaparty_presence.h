/* SPDX-License-Identifier: MIT -- VitaParty shared diagnostic ABI v1.
 * No account, channel, token, network origin or audio data. */
#ifndef VITAPARTY_PRESENCE_H
#define VITAPARTY_PRESENCE_H
#include <stdint.h>
#define VP_DIR "ux0:data/VitaParty"
#define VP_FLUX_PRESENCE VP_DIR "/fluxer-presence.bin"
#define VP_FLUX_TEMP VP_DIR "/fluxer-presence.tmp"
#define VP_MAGIC 0x56504631u
#define VP_FRESH_US 12000000ULL
#define VP_DISCORD 1u
#define VP_FLUXER 2u
#define VP_BASELINE 3u
typedef struct {uint64_t time;uint32_t magic,state;int32_t rc,user,cdram,phycont;} vp_presence;
static inline int vp_presence_valid(const vp_presence *p,uint64_t now){
 return p&&p->magic==VP_MAGIC&&p->state>=1&&p->state<=2&&now>=p->time&&now-p->time<VP_FRESH_US;
}
static inline unsigned vp_owner(int discord,int fluxer){
 return discord&&fluxer?0u:discord?VP_DISCORD:fluxer?VP_FLUXER:VP_BASELINE;
}
#endif
