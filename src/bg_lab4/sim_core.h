#ifndef BG4_SIM_CORE_H
#define BG4_SIM_CORE_H
#include <stdint.h>
#include <string.h>
#define BG4_N 320
#define BG4_DELAY 2
#define BG4_PERIOD_US 20000ULL
#define BG4_BANK 100
/* Absolute schedule: never play an expired backlog in bursts. */
static inline unsigned bg4_skip_late(uint64_t now,uint64_t *next){
 if(now<=*next)return 0;
 uint64_t missed=(now-*next)/BG4_PERIOD_US;
 *next+=missed*BG4_PERIOD_US;
 return (unsigned)missed;
}
typedef struct{int16_t data[BG4_DELAY][BG4_N];unsigned index,count;} bg4_sim_queue;
static inline void bg4_sim_flush(bg4_sim_queue *q){memset(q,0,sizeof *q);}
static inline void bg4_sim_signal(unsigned frame,int16_t out[BG4_N]){
 /* Double pulse every 2s, unmistakable even over game music. */
 unsigned t=frame%100;
 for(unsigned i=0;i<BG4_N;i++){
  unsigned ph=i%40;int v=(ph<20?(int)ph:40-(int)ph)*180-1800;
  out[i]=(t<6||(t>=12&&t<18))?(int16_t)v:0;
 }
}
static inline int bg4_sim_delay(bg4_sim_queue *q,const int16_t in[BG4_N],int16_t out[BG4_N]){
 int ready=q->count>=BG4_DELAY;
 if(ready)memcpy(out,q->data[q->index],sizeof q->data[0]);
 else{memset(out,0,sizeof q->data[0]);q->count++;}
 memcpy(q->data[q->index],in,sizeof q->data[0]);q->index=(q->index+1)%BG4_DELAY;
 return ready;
}
#endif
