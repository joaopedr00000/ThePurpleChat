/* One-time authorization from an already signed-in foreground session.
 * No token or password is written to disk. Shared mapping is transient and
 * does not claim isolation from other privileged homebrew on a modded Vita. */
#ifndef TPC_HANDOFF_AUTH_H
#define TPC_HANDOFF_AUTH_H
#include <stdint.h>
#define TPC_BG_MAGIC 0x54424737u
#define TPC_AUTH_MAGIC 0x54434131u
#define TPC_AUTH_OFFER 1u
#define TPC_AUTH_ACK 2u
#define TPC_AUTH_COMMIT 3u
#define TPC_AUTH_CANCEL 4u
#define TPC_AUTH_TAKEN 5u
#define TPC_AUTH_BLOCK_SIZE 4096
#define TPC_AUTH_OPEN_FLAGS 0x30
typedef struct {uint32_t magic,mic;uint64_t issued;char auth_name[32];} tpc_auth_header;
typedef struct {uint32_t state,magic;uint64_t issued;char token[128];} tpc_auth_block;
typedef struct {uint64_t issued;char token[128];} tpc_auth_payload;
static inline void tpc_auth_wipe(void *p,unsigned n){volatile unsigned char *v=p;while(n--)*v++=0;}
static inline int tpc_auth_token_valid(const char *p){unsigned i=0;while(i<128&&p[i]){if((unsigned char)p[i]<33||(unsigned char)p[i]>126)return 0;i++;}return i>=20&&i<128;}
static inline int tpc_auth_name_valid(const char *p){if(p[0]!='T'||p[1]!='P'||p[2]!='C'||p[3]!='-')return 0;for(unsigned i=4;i<28;i++)if(!((p[i]>='0'&&p[i]<='9')||(p[i]>='a'&&p[i]<='f')))return 0;return p[28]==0;}
static inline uint32_t tpc_auth_state(tpc_auth_block *p){return __atomic_load_n(&p->state,__ATOMIC_ACQUIRE);}
static inline void tpc_auth_set(tpc_auth_block *p,uint32_t v){__atomic_store_n(&p->state,v,__ATOMIC_RELEASE);}
#endif
