#include <assert.h>
#include "vitaparty_presence.h"
int main(void){
 vp_presence p={100,VP_MAGIC,2,0,0,0,0};
 assert(sizeof p==32&&vp_presence_valid(&p,100));
 assert(!vp_presence_valid(&p,99)&&!vp_presence_valid(&p,100+VP_FRESH_US));
 p.state=3;assert(!vp_presence_valid(&p,100));
 p.state=1;p.magic=0;assert(!vp_presence_valid(&p,100));
 assert(vp_owner(1,0)==VP_DISCORD&&vp_owner(0,1)==VP_FLUXER&&vp_owner(0,0)==VP_BASELINE&&vp_owner(1,1)==0);
 return 0;
}
