/* Phosphor Icons (MIT), NanoSVG (zlib). Single antialiased atlas. */
#include "ui/phosphor.h"
#include <vita2d.h>
#include <stdlib.h>
#include <string.h>
#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"
#include "phosphor_data.h"
#define CELL 48
#define COLS 8
#define ROWS ((PI_COUNT+COLS-1)/COLS)
static vita2d_texture *atlas;
static int tried;
static void init(void){
    if(tried)return;
    tried=1;
    NSVGrasterizer *r=nsvgCreateRasterizer();
    if(!r)return;
    atlas=vita2d_create_empty_texture(CELL*COLS,CELL*ROWS);
    if(!atlas){nsvgDeleteRasterizer(r);return;}
    unsigned char *dst=vita2d_texture_get_datap(atlas);
    unsigned stride=vita2d_texture_get_stride(atlas);
    if(!dst||stride<CELL*COLS*4){vita2d_free_texture(atlas);atlas=NULL;nsvgDeleteRasterizer(r);return;}
    memset(dst,0,stride*CELL*ROWS);
    unsigned char *px=malloc(CELL*CELL*4);
    if(!px){vita2d_free_texture(atlas);atlas=NULL;nsvgDeleteRasterizer(r);return;}
    for(int i=0;i<PI_COUNT;i++){
        size_t len=strlen(pi_svg[i])+1;char *s=malloc(len);if(!s)continue;memcpy(s,pi_svg[i],len);
        NSVGimage *im=nsvgParse(s,"px",96.f);free(s);if(!im)continue;
        if(im->width>0&&im->height>0){
            memset(px,0,CELL*CELL*4);
            float sc=(CELL-4.f)/(im->width>im->height?im->width:im->height);
            nsvgRasterize(r,im,(CELL-im->width*sc)/2,(CELL-im->height*sc)/2,sc,px,CELL,CELL,CELL*4);
            for(int y=0;y<CELL;y++)for(int x=0;x<CELL;x++){
                unsigned char *p=dst+((i/COLS)*CELL+y)*stride+((i%COLS)*CELL+x)*4;
                p[0]=p[1]=p[2]=255;p[3]=px[(y*CELL+x)*4+3];
            }
        }
        nsvgDelete(im);
    }
    free(px);nsvgDeleteRasterizer(r);
}
void pi_draw(phosphor_icon icon,int cx,int cy,int size,unsigned color){
    if(icon<0||icon>=PI_COUNT||size<=0)return;
    if(size>=20&&size<=30)size+=3;
    size=(size*6+2)/5; // +20% over the existing icon scale
    init();if(!atlas)return;
    float sc=(float)size/CELL;
    vita2d_draw_texture_tint_part_scale(atlas,cx-size/2.f,cy-size/2.f,(icon%COLS)*CELL,(icon/COLS)*CELL,CELL,CELL,sc,sc,color);
}
