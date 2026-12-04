#include "fluxer_call_grid.h"
#include <assert.h>
int main(void){
 assert(vf_grid_pages(64)==11&&vf_grid_pages(0)==1&&vf_grid_page_count(64,10)==4);
 for(unsigned n=1;n<=6;n++)for(unsigned i=0;i<n;i++){vf_grid_rect r=vf_grid_tile(n,i);assert(r.x>=0&&r.y>=0&&r.x+r.w<=960&&r.y+r.h<=430);assert(vf_grid_hit(r,r.x,r.y));assert(!vf_grid_hit(r,r.x+r.w,r.y));for(unsigned j=0;j<i;j++){vf_grid_rect b=vf_grid_tile(n,j);assert(r.x>=b.x+b.w||b.x>=r.x+r.w||r.y>=b.y+b.h||b.y>=r.y+r.h);}}
 assert(vf_controls_visible(1,5000000,0));assert(!vf_controls_visible(1,5000001,0));assert(vf_controls_visible(1,6000000,1));return 0;
}
