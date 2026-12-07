/* Independent native background app experiment. No plugin or account writes. */
#include "bg_lab4/protocol.h"
#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/sysmodule.h>
#include <psp2/bgapputil.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
static void event(const char *stage,int rc){
 char line[160];int n=snprintf(line,sizeof line,"%s rc=%08x\n",stage,(unsigned)rc);
 if(n<=0||n>=sizeof line)return;
 SceUID f=sceIoOpen(BG4_LAUNCH_LOG,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0600);
 if(f>=0){sceIoWrite(f,line,n);sceIoSyncByFd(f,0);sceIoClose(f);}
}
static int config(bg4_request *r){
 char b[96]={0},guild[24]={0},tail;SceUID f=sceIoOpen(BG4_CONFIG,SCE_O_RDONLY,0);if(f<0)return 0;
 int n=sceIoRead(f,b,sizeof b-1);char extra;int e=sceIoRead(f,&extra,1);sceIoClose(f);
 if(n<=0||e!=0||sscanf(b,"%23s %23s %23s %c",guild,r->channel,r->account,&tail)!=3)return 0;
 if(strcmp(guild,"0"))snprintf(r->guild,24,"%s",guild);
 return bg4_id(r->guild,1)&&bg4_id(r->channel,0)&&bg4_id(r->account,0);
}
static void stop(void){unsigned char one=1;bg4_write(BG4_STOP,&one,1);}
int main(void){
 sceIoMkdir(BG4_DIR,0777);event("Native Lab1 launcher main",0);
 vita2d_init();vita2d_pgf *font=vita2d_load_default_pgf();if(!font){vita2d_fini();return 1;}
 const char *status="Close normal Discord and other BG apps before testing.";
 uint64_t waiting=0;int real=0,armed=0;unsigned prev=0;
 for(;;){
  SceCtrlData p={0};sceCtrlPeekBufferPositive(0,&p,1);unsigned press=p.buttons&~prev;prev=p.buttons;
  if(!armed){if(!p.buttons)armed=1;press=0;}
  if(waiting){
   if(bg4_exists(BG4_FAILED)){waiting=0;status="Service failed. Send logs.";}
   else if(bg4_exists(real?BG4_MEDIA:BG4_READY)&&bg4_live()){event("service acknowledged; launcher exit",0);break;}
   else if(sceKernelGetSystemTimeWide()>=waiting){stop();waiting=0;status="Timeout; stop requested. Send logs.";}
  }
  if(press&SCE_CTRL_CIRCLE){if(waiting)stop();break;}
  if(press&SCE_CTRL_SQUARE){stop();waiting=0;status="Stop requested. Wait for service to end.";}
  if(!waiting&&(press&(SCE_CTRL_START|SCE_CTRL_CROSS|SCE_CTRL_TRIANGLE))){
   bg4_request r={0};r.mic=(press&SCE_CTRL_START)?BG4_SIM_MODE:!!(press&SCE_CTRL_TRIANGLE);
   if(bg4_live()||bg4_pending()){status="Service already active. Square stops it.";}
   else if(r.mic!=BG4_SIM_MODE&&!config(&r)){status="Missing channel.txt: guild channel account IDs.";}
   else{
    r.magic=BG4_MAGIC;r.issued=sceKernelGetSystemTimeWide();sceIoRemove(BG4_STOP);sceIoRemove(BG4_READY);sceIoRemove(BG4_MEDIA);sceIoRemove(BG4_ACTIVE);sceIoRemove(BG4_FAILED);sceIoRemove(BG4_ENTRY_LOG);
    sceIoRemove(BG4_DIR "/request.tmp");
    if(!bg4_write(BG4_DIR "/request.tmp",&r,sizeof r)||sceIoRename(BG4_DIR "/request.tmp",BG4_REQUEST)<0){status="Request write failed.";sceIoRemove(BG4_DIR "/request.tmp");}
    else{
     int rc=sceSysmoduleLoadModule(SCE_SYSMODULE_BG_APP_UTIL);event("load BgAppUtil",rc);
     if(rc>=0){rc=sceBgAppUtilStartBgApp(0);event("StartBgApp(0)",rc);}
     if(rc<0){sceIoRemove(BG4_REQUEST);status="Native launch failed. Send launcher.txt.";}
     else{real=r.mic!=BG4_SIM_MODE;waiting=sceKernelGetSystemTimeWide()+(real?90000000ULL:15000000ULL);status=real?"Waiting for encrypted media...":"Waiting for native service...";}
    }
   }
  }
  vita2d_start_drawing();vita2d_clear_screen();
  vita2d_pgf_draw_text(font,32,55,0xffffffff,1.2f,"VitaParty Native Lab 1 - BGFTP architecture");
  vita2d_pgf_draw_text(font,32,120,0xffffffff,1.0f,"START: offline VOICE beep (no microphone, no account)");
  vita2d_pgf_draw_text(font,32,170,0xffffffff,1.0f,"X: Discord voice receive only (automatic vault only)");
  vita2d_pgf_draw_text(font,32,220,0xffffffff,1.0f,"Triangle: live mic after DAVE keys (consenting test call)");
  vita2d_pgf_draw_text(font,32,270,0xffffffff,1.0f,"Square: stop | Circle: exit | Max 5 minutes");
  vita2d_pgf_draw_text(font,32,330,0xffffffff,0.85f,status);
  vita2d_pgf_draw_text(font,32,385,0xffffffff,0.8f,"Logs: ux0:data/TPC-Native-Lab1/");
  vita2d_pgf_draw_text(font,32,435,0xffffffff,0.8f,"No plugin. After acknowledgement open a game; keep LiveArea card.");
  vita2d_end_drawing();vita2d_swap_buffers();sceKernelDelayThread(16000);
 }
 vita2d_free_pgf(font);vita2d_fini();sceKernelExitProcess(0);return 0;
}
