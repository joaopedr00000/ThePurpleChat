/* Offline-only minimal lifecycle control launcher. */
#include "bg_lab4/protocol.h"
#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/sysmodule.h>
#include <psp2/bgapputil.h>
#include <psp2/kernel/processmgr.h>
static void event(const char *s,int rc){
 char line[192];int n=snprintf(line,sizeof line,"time_us=%llu %s rc=%08x\n",(unsigned long long)sceKernelGetSystemTimeWide(),s,(unsigned)rc);
 if(n>0&&n<sizeof line){SceUID f=sceIoOpen(BG4_LAUNCH_LOG,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);if(f>=0){sceIoWrite(f,line,n);sceIoSyncByFd(f,0);sceIoClose(f);}}
}
static void stop(void){unsigned char x=1;bg4_write(BG4_STOP,&x,1);}
int main(void){
 sceIoMkdir(BG4_DIR,0777);event("minimal launcher",TPC_NATIVE_MIN_BUDGET_KIB);
 vita2d_init();vita2d_pgf *font=vita2d_load_default_pgf();if(!font){vita2d_fini();return 1;}
 unsigned prev=0;int armed=0,keep=1;uint64_t waiting=0;const char *status="Choose an offline test.";
 char title[100];snprintf(title,sizeof title,"VitaParty Lab 6 - %u MiB minimal control",TPC_NATIVE_MIN_BUDGET_KIB/1024);
 for(;;){
  SceCtrlData p={0};sceCtrlPeekBufferPositive(0,&p,1);unsigned press=p.buttons&~prev;prev=p.buttons;if(!armed){if(!p.buttons)armed=1;press=0;}
  if(waiting){
   if(bg4_exists(BG4_FAILED)){waiting=0;status="Service failed. Send session log.";}
   else if(bg4_exists(BG4_READY)&&bg4_live()){waiting=0;event(keep?"ready; parent retained":"ready; parent exit",0);if(!keep)break;status="Ready. Press PS; keep LiveArea card.";}
   else if(sceKernelGetSystemTimeWide()>=waiting){waiting=0;stop();status="Timed out. Send launcher/session log.";}
  }
  if(press&SCE_CTRL_CIRCLE){stop();break;}
  if(press&SCE_CTRL_SQUARE){stop();waiting=0;status="Stop requested. Wait for END before restarting.";}
  if(!waiting&&(press&(SCE_CTRL_UP|SCE_CTRL_DOWN|SCE_CTRL_START|SCE_CTRL_SELECT|SCE_CTRL_RTRIGGER))){
   if(bg4_live()||bg4_pending())status="Already active. Square stops it.";
   else{
    bg4_request r={0};r.magic=BG4_MAGIC;r.issued=sceKernelGetSystemTimeWide();r.mic=(press&SCE_CTRL_START)?BG4_SIM_MODE:(press&SCE_CTRL_SELECT)?BG4_MAIN_PROBE:(press&SCE_CTRL_RTRIGGER)?BG4_BGM_PROBE:BG4_LIFE_PROBE;keep=!(press&SCE_CTRL_DOWN);
    sceIoRemove(BG4_STOP);sceIoRemove(BG4_ACTIVE);sceIoRemove(BG4_READY);sceIoRemove(BG4_FAILED);sceIoRemove(BG4_REQUEST);sceIoRemove(BG4_DIR "/request.tmp");
    if(!bg4_write(BG4_DIR "/request.tmp",&r,sizeof r)||sceIoRename(BG4_DIR "/request.tmp",BG4_REQUEST)<0)status="Request write failed.";
    else{int rc=sceSysmoduleLoadModule(SCE_SYSMODULE_BG_APP_UTIL);event("load BgAppUtil",rc);if(rc>=0){rc=sceBgAppUtilStartBgApp(0);event("StartBgApp(0)",rc);}if(rc<0){sceIoRemove(BG4_REQUEST);status="Launch failed. Send launcher.txt.";}else{waiting=sceKernelGetSystemTimeWide()+15000000ULL;status="Waiting for secondary process...";}}
   }
  }
  vita2d_start_drawing();vita2d_clear_screen();
  vita2d_pgf_draw_text(font,30,55,0xffffffff,1.1f,title);
  vita2d_pgf_draw_text(font,30,115,0xffffffff,0.9f,"UP: silent, keep launcher | DOWN: silent, exit launcher");
  vita2d_pgf_draw_text(font,30,165,0xffffffff,0.9f,"START: VOICE | SELECT: MAIN | R: BGM");
  vita2d_pgf_draw_text(font,30,215,0xffffffff,0.9f,"All audio modes keep launcher. Press PS, not Circle.");
  vita2d_pgf_draw_text(font,30,265,0xffffffff,0.9f,"Square: stop | Circle: stop and exit | Max 3 minutes");
  vita2d_pgf_draw_text(font,30,320,0xffffffff,0.9f,status);
  vita2d_pgf_draw_text(font,30,380,0xffffffff,0.85f,BG4_DIR);
  vita2d_pgf_draw_text(font,30,435,0xffffffff,0.85f,"No account, no network, no microphone or plugins.");
  vita2d_end_drawing();vita2d_swap_buffers();sceKernelDelayThread(16000);
 }
 vita2d_free_pgf(font);vita2d_fini();sceKernelExitProcess(0);return 0;
}
