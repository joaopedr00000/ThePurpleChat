#pragma once
#include <stdint.h>
#define VF_GRID_PAGE 6
#define VF_GRID_MAX 64
#define VF_CONTROLS_US 5000000ull
typedef struct {int x,y,w,h;} vf_grid_rect;
static inline unsigned vf_grid_pages(unsigned n){return n?(n+VF_GRID_PAGE-1)/VF_GRID_PAGE:1;}
static inline unsigned vf_grid_page_count(unsigned n,unsigned page){unsigned start=page*VF_GRID_PAGE;if(start>=n)return 0;unsigned left=n-start;return left>VF_GRID_PAGE?VF_GRID_PAGE:left;}
static inline vf_grid_rect vf_grid_tile(unsigned count,unsigned i){
 unsigned cols=count<=2?count:count<=4?2:3;
 if(!cols||i>=count)return (vf_grid_rect){0,0,0,0};
 unsigned rows=(count+cols-1)/cols,row=i/cols,at=i%cols;
 unsigned inrow=count-row*cols;if(inrow>cols)inrow=cols;
 int w=(936-(int)(cols-1)*8)/(int)cols,h=rows==1?350:174;
 int left=(960-((int)inrow*w+(int)(inrow-1)*8))/2;
 int top=60+(350-((int)rows*h+(int)(rows-1)*8))/2;
 return (vf_grid_rect){left+(int)at*(w+8),top+(int)row*(h+8),w,h};
}
static inline int vf_grid_hit(vf_grid_rect r,int x,int y){return r.w>0&&r.h>0&&x>=r.x&&x<r.x+r.w&&y>=r.y&&y<r.y+r.h;}
static inline int vf_controls_visible(uint64_t last,uint64_t now,int menu){return menu||now<last||now-last<VF_CONTROLS_US;}
