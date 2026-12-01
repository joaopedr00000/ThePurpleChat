/* SPDX-License-Identifier: MIT -- independent BGFTP/BG-App-PSV inspired launcher. */
#include "bg_lab4/protocol.h"
#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/sysmodule.h>
#include <psp2/bgapputil.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <stdlib.h>
static int config(bg4_request *r){
 char b[64]={0};SceUID f=sceIoOpen(BG4_CONFIG,SCE_O_RDONLY,0);if(f<0)return 0;
 int n=sceIoRead(f,b,sizeof b-1);char extra;int end=sceIoRead(f,&extra,1);sceIoClose(f);if(n<=0||end!=0)return 0;
 char g[24]={0},c[24]={0},tail;
 if(sscanf(b,"%23s %23s %c",g,c,&tail)!=2)return 0;
 if(strcmp(g,"0"))snprintf(r->guild,sizeof r->guild,"%s",g);
 snprintf(r->channel,sizeof r->channel,"%s",c);return bg4_id(r->guild,1)&&bg4_id(r->channel,0);
}
static void launch_log(const char *stage,int rc){
 char line[128];int n=snprintf(line,sizeof line,"%s rc=0x%08X\n",stage,(unsigned)rc);
 if(n<=0||n>=(int)sizeof line)return;
 SceUID fd=sceIoOpen(BG4_LAUNCH_LOG,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
 if(fd>=0){sceIoWrite(fd,line,n);sceIoSyncByFd(fd,0);sceIoClose(fd);}
}
int main(void){
 sceIoMkdir("ux0:data",0777);sceIoMkdir(BG4_DIR,0777);
 launch_log("PARTY-REAL-B1 launcher main entered",0);
 vita2d_init();vita2d_pgf *font=vita2d_load_default_pgf();if(!font){vita2d_fini();return 1;}
 const char *status="Close normal Discord first. Configure channel.txt.";uint64_t waiting=0;int real_pending=0;
 SceCtrlData pad={0};sceCtrlPeekBufferPositive(0,&pad,1);unsigned prev=pad.buttons;
 for(;;){
  SceCtrlData p={0};sceCtrlPeekBufferPositive(0,&p,1);unsigned press=p.buttons&~prev;prev=p.buttons;
  if(waiting){
   if(bg4_exists(BG4_FAILED)){waiting=0;status="Call failed. Read log.txt.";} 
   else if(bg4_exists(real_pending?BG4_MEDIA:BG4_READY)){launch_log("service/media confirmed; launcher exiting",0);break;}
   else if((uint64_t)sceKernelGetSystemTimeWide()>=waiting){unsigned char stop=1;bg4_write(BG4_STOP,&stop,1);waiting=0;status="Start timeout. Stop requested. Read log.txt.";}
  }
  if(press&SCE_CTRL_CIRCLE){if(waiting){unsigned char stop=1;bg4_write(BG4_STOP,&stop,1);}break;}
  if(press&SCE_CTRL_SQUARE){waiting=0;unsigned char one=1;status=bg4_write(BG4_STOP,&one,1)?"Stop requested. Wait for END in log.":"Stop request failed";}
  if(!waiting&&(press&(SCE_CTRL_CROSS|SCE_CTRL_TRIANGLE|SCE_CTRL_START|SCE_CTRL_SELECT))){
   bg4_request req={0};uint64_t last=0,now=sceKernelGetSystemTimeWide();
   if(bg4_read(BG4_ACTIVE,&last,sizeof last)&&now>=last&&now-last<12000000ULL){status="Service already active. Square stops it.";}
   #ifndef TPC_BG4_PARTY_PROBE
   else if(!(press&(SCE_CTRL_START|SCE_CTRL_SELECT))&&!config(&req))status="Missing/invalid ux0:data/TPC-Party-Real-B1/channel.txt";
   #endif
   else{
    req.magic=BG4_MAGIC;
    #ifdef TPC_BG4_PARTY_PROBE
    req.mic=(press&SCE_CTRL_START)?BG4_SIM_MODE:(press&SCE_CTRL_SELECT)?BG4_SIM_MIC_MODE:(press&SCE_CTRL_CROSS)?BG4_MAIN_PROBE:BG4_BGM_PROBE;
    #else
    req.mic=(press&SCE_CTRL_START)?BG4_SIM_MODE:(press&SCE_CTRL_SELECT)?BG4_SIM_MIC_MODE:!!(press&SCE_CTRL_TRIANGLE);
    #endif
    req.issued=now;
    sceIoRemove(BG4_STOP);sceIoRemove(BG4_ACTIVE);sceIoRemove(BG4_READY);sceIoRemove(BG4_ENTRY_LOG);sceIoRemove(BG4_MEDIA);sceIoRemove(BG4_FAILED);
    launch_log("request mode",(int)req.mic);
    if(!bg4_write(BG4_REQUEST,&req,sizeof req))status="Could not write one-time request";
    else{
     int rc=sceSysmoduleLoadModule(SCE_SYSMODULE_BG_APP_UTIL);
     launch_log("load BgAppUtil",rc);
     if(rc>=0){rc=sceBgAppUtilStartBgApp(0);launch_log("start mode 0",rc);if((unsigned)rc==0x80106502u){rc=sceBgAppUtilStartBgApp(1);launch_log("start mode 1",rc);}}
     if(rc>=0){
      real_pending=req.mic<BG4_SIM_MODE;
      waiting=(uint64_t)sceKernelGetSystemTimeWide()+(real_pending?90000000ULL:10000000ULL);
      status=real_pending?"Connecting to Discord; Square cancels. Wait for media ready.":"Starting offline probe...";
      continue;
     }
     sceIoRemove(BG4_REQUEST);static char err[80];snprintf(err,sizeof err,"BG start failed: 0x%08X",(unsigned)rc);status=err;
    }
   }
  }
  vita2d_start_drawing();vita2d_clear_screen();
  vita2d_pgf_draw_text(font,32,55,0xffffffff,1.2f,"ThePurpleChat - Party Real B1");
  #ifdef TPC_BG4_PARTY_PROBE
  vita2d_pgf_draw_text(font,32,110,0xffffffff,1.0f,"Latency lab / low memory / offline / 5 minute limit");
  vita2d_pgf_draw_text(font,32,160,0xffffffff,1.0f,"X: MAIN audio control test (no mic)");
  vita2d_pgf_draw_text(font,32,210,0xffffffff,1.0f,"Triangle: BGM audio comparison (no mic)");
  #else
  vita2d_pgf_draw_text(font,32,110,0xffffffff,1.0f,"Real Discord voice / no chat UI / 5 minute limit");
  vita2d_pgf_draw_text(font,32,160,0xffffffff,1.0f,"X: join configured channel (listen only)");
  vita2d_pgf_draw_text(font,32,210,0xffffffff,1.0f,"Triangle: join with LIVE mic after encrypted connection");
  #endif
  vita2d_pgf_draw_text(font,32,260,0xffffffff,1.0f,"Square: stop background call | Circle: close launcher");
  vita2d_pgf_draw_text(font,32,306,0xffffffff,1.0f,"START: VOICE audio (no mic)");
  vita2d_pgf_draw_text(font,32,344,0xffffffff,1.0f,"SELECT: VOICE audio + microphone probe (not saved)");
  vita2d_pgf_draw_text(font,32,395,0xffffffff,0.85f,status);
  vita2d_pgf_draw_text(font,32,444,0xffffffff,0.85f,"Keep LiveArea intact. START/SELECT offline; X/Triangle online.");
  vita2d_end_drawing();vita2d_swap_buffers();sceKernelDelayThread(16000);
 }
 launch_log("launcher exit",0);vita2d_free_pgf(font);vita2d_fini();sceKernelExitProcess(0);return 0;
}
