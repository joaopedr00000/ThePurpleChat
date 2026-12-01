/* Optional installer, never downloads executable code or changes unrelated tai entries. */
#include "installer.h"
#include "config_edit.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include "model/settings.h"
#include "console.h"
#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#define MARK "ux0:data/discord/settings/party-installer-seen"
#define CAP 65536
#define PLUGIN_CAP 131072
#define CFG_UR "ur0:tai/config.txt"
#define CFG_UX "ux0:tai/config.txt"
#define BRIDGE_SRC "app0:data/plugins/VitaPartyBridge.suprx"
#define MENU_SRC "app0:data/plugins/VitaPartyQuickMenu.suprx"
#define OLD_MENU TPC_OLD_MENU_LINE
static int stat_path(const char *p){SceIoStat st;int r=sceIoGetstat(p,&st);return r>=0?1:(uint32_t)r==0x80010002u?0:-1;}
static int read_file(const char *p,unsigned char *buf,int cap){
    SceUID fd=sceIoOpen(p,SCE_O_RDONLY,0);if(fd<0)return fd;
    int n=0,r=0;while(n<cap){r=sceIoRead(fd,buf+n,cap-n);if(r<=0)break;n+=r;}
    sceIoClose(fd);return r<0?r:n==cap?-1:n;
}
static int write_new(const char *p,const void *buf,int n){
    SceUID fd=sceIoOpen(p,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_EXCL,0666);
    if(fd<0)return fd;
    int at=0,rc=0;while(at<n){int k=sceIoWrite(fd,(const unsigned char*)buf+at,n-at);if(k<=0){rc=k<0?k:-1;break;}at+=k;}
    int close=sceIoClose(fd);if(rc<0||close<0){sceIoRemove(p);return rc<0?rc:close;}
    return 0;
}
static int verify(const char *p,const void *buf,int n){
    unsigned char *tmp=malloc((size_t)n+1);if(!tmp)return 0;
    int r=read_file(p,tmp,n+1);int ok=r==n&&!memcmp(buf,tmp,(size_t)n);free(tmp);return ok;
}
/* Never truncate a live tai file. Keep versioned backup and use same-volume
   rename. If replacement rename is unsupported, park old file, then replace;
   on failure immediately restore it. Preserve recovery files if restore fails. */
static int replace_file(const char *live,const void *buf,int n,int cap){
    char stage[256],backup[256],park[256];
    if(snprintf(stage,sizeof stage,"%s.tpc-new",live)>=(int)sizeof stage||
       snprintf(backup,sizeof backup,"%s.tpc-" APP_VERSION ".bak",live)>=(int)sizeof backup||
       snprintf(park,sizeof park,"%s.tpc-old",live)>=(int)sizeof park)return -1;
    if(stat_path(stage)!=0||stat_path(park)!=0)return -2;
    int exists=stat_path(live);if(exists<0)return -3;
    if(exists&&verify(live,buf,n))return 0;
    if(exists){
        unsigned char *old=malloc((size_t)cap);if(!old)return -4;
        int count=read_file(live,old,cap),br=stat_path(backup);
        int ok=count>=0&&br>=0&&(br==0?write_new(backup,old,count)>=0&&verify(backup,old,count):verify(backup,old,count));
        free(old);if(!ok)return -5; /* never overwrite backup */
    }
    if(write_new(stage,buf,n)<0)return -6;
    if(!verify(stage,buf,n)){sceIoRemove(stage);return -7;}
    const char *mount=live[0]=='u'&&live[1]=='r'?"ur0:":"ux0:";
    if(sceIoSync(mount,0)<0){sceIoRemove(stage);return -8;}
    if(sceIoRename(stage,live)>=0)return sceIoSync(mount,0)>=0&&verify(live,buf,n)?0:-9;
    if(!exists||sceIoRename(live,park)<0){sceIoRemove(stage);return -10;}
    if(sceIoRename(stage,live)<0){
        if(sceIoRename(park,live)>=0)sceIoRemove(stage);
        sceIoSync(mount,0);return -11;
    }
    if(sceIoSync(mount,0)<0||!verify(live,buf,n))return -12;
    sceIoRemove(park);return sceIoSync(mount,0)>=0?0:-13;
}
static int install_module(const char *src,const char *dst){
    unsigned char *p=malloc(PLUGIN_CAP);if(!p)return -1;
    int n=read_file(src,p,PLUGIN_CAP);
    int rc=n>512&&!memcmp(p,"SCE\0",4)?replace_file(dst,p,n,PLUGIN_CAP):-14;
    free(p);return rc;
}
static int configured_qmr(int q){
    if(q==1&&stat_path(TPC_QMR_UR)==1){
        int a=stat_path("ur0:QuickMenuReborn/qmr_plugin.rco"),b=stat_path("ux0:QuickMenuReborn/qmr_plugin.rco");
        if(a==1&&b==0)return 1;
        if(a==0&&b==1)return 2;
    }
    if(q==2&&stat_path(TPC_QMR_UX)==1){
        int a=stat_path("ur0:QuickMenuReborn/qmr_plugin.rco"),b=stat_path("ux0:QuickMenuReborn/qmr_plugin.rco");
        if(a==1&&b==0)return 1;
        if(a==0&&b==1)return 2;
    }
    return 0;
}
/* Return 1 bridge+menu installed, 0 bridge only, negative stage error. */
static int install(void){
    int ur=stat_path(CFG_UR),ux=stat_path(CFG_UX);
    if(ur<0||ux<0||ur+ux!=1)return -100; /* ambiguous or missing */
    const char *cfg=ur?CFG_UR:CFG_UX;
    unsigned char *old=malloc(CAP),*newcfg=malloc(CAP);
    if(!old||!newcfg){free(old);free(newcfg);return -101;}
    int n=read_file(cfg,old,CAP),q=0,rc=-102;
    if(n<=0)goto done;
    int nn=tpc_edit_config((const char*)old,(size_t)n,(char*)newcfg,CAP,1,&q);
    if(nn<0)goto done;
    int menu=configured_qmr(q);
    rc=install_module(BRIDGE_SRC,TPC_BRIDGE_LINE);if(rc<0){rc-=200;goto done;}
    if(menu){
        rc=install_module(MENU_SRC,menu==1?"ur0:QuickMenuReborn/VitaPartyQuickMenu.suprx":"ux0:QuickMenuReborn/VitaPartyQuickMenu.suprx");
        if(rc<0){rc-=300;goto done;}
    }
    if(!verify(cfg,old,n)){rc=-103;goto done;} /* don't overwrite concurrent edit */
    rc=replace_file(cfg,newcfg,nn,CAP);if(rc<0){rc-=400;goto done;}
    rc=menu?1:0;
done:
    free(old);free(newcfg);console_logf("[party-install] result=%d",rc);return rc;
}
static void mark_seen(void){
    if(stat_path(MARK)==0){const char a='1';write_new(MARK,&a,1);}
}
void party_installer_screen(int force){
    if(!force&&stat_path(MARK)!=0)return;
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,SCE_TOUCH_SAMPLING_STATE_START);
    /* This is a lab installer, not the completed voice feature. */
    int result=-999,finished=0;unsigned prev=0;int touch_prev=0,armed=0;
    for(;;){
        SceCtrlData p={0};sceCtrlPeekBufferPositive(0,&p,1);
        unsigned press=p.buttons&~prev;prev=p.buttons;
        SceTouchData td={0};int touch=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&td,1)>=0&&td.reportNum;
        int tap=touch&&!touch_prev;touch_prev=touch;
        int x=touch?td.report[0].x/2:0,y=touch?td.report[0].y/2:0;
        if(!armed){if(!p.buttons&&!touch)armed=1;press=0;tap=0;}
        if(press&SCE_CTRL_CIRCLE||(tap&&x>=498&&x<=880&&y>=440&&y<=506)){mark_seen();return;}
        if(!finished&&(press&SCE_CTRL_CROSS||(tap&&x>=80&&x<=462&&y>=440&&y<=506))){
            result=install();finished=1;if(result>=0)mark_seen();
        }
        if(finished&&(press&SCE_CTRL_CROSS))return;
        vita2d_start_drawing();vita2d_clear_screen();
        ui_rounded_rect(50,34,860,476,16,COL_ELEVATED);
        ui_text_bold(80,60,28,COL_TEXT_BRIGHT,"VitaParty Bridge / CangacoDev BR");
        if(!finished){
            ui_text_wrapped(80,112,20,COL_TEXT,TR("Optional experimental plugin. Tests native voice audio in the background and a QuickMenuReborn button. Real Discord calls, timer and audio priority are NOT available yet.","Plugin experimental opcional. Testa audio nativo em segundo plano e um botao via QuickMenuReborn. Chamadas reais, contador e prioridade de audio AINDA nao estao disponiveis."),800,27);
            ui_text_wrapped(80,230,19,COL_TEXT_MUTED,TR("Installs the bundled Bridge in ur0:tai, updates *main and backs up your config. If QuickMenuReborn is already configured, installs its client too. Reboot manually after installing. No downloads, no changes without confirmation.","Instala o Bridge incluso em ur0:tai, atualiza *main e faz backup do config. Se QuickMenuReborn ja estiver configurado, instala o cliente tambem. Reinicie manualmente. Sem downloads ou alteracoes sem confirmacao."),800,26);
            ui_rounded_rect(80,440,382,64,8,COL_BLURPLE);ui_text_bold(100,458,22,COL_WHITE,TR("X  Install / update","X  Instalar / atualizar"));
            ui_rounded_rect(498,440,382,64,8,COL_SIDEBAR);ui_text(518,458,22,COL_TEXT_BRIGHT,TR("O  Not now","O  Agora nao"));
        }else{
            char detail[128];snprintf(detail,sizeof detail,TR("Installer result: %d","Resultado da instalacao: %d"),result);
            ui_text_bold(80,120,24,result>=0?COL_GREEN:COL_RED,detail);
            const char *msg=result==1?TR("Bridge and QuickMenu client installed. Reboot the Vita.","Bridge e cliente do menu instalados. Reinicie o Vita."):result==0?TR("Bridge installed. QuickMenuReborn not found/configured; install it separately, then run this assistant again. Reboot to test.","Bridge instalado. QuickMenuReborn nao encontrado/configurado; instale-o separadamente e execute novamente este assistente. Reinicie para testar."):result==-100?TR("Config missing, unreadable or ambiguous. No changes. Check which tai config is active.","Config ausente, ilegivel ou ambiguo. Sem alteracoes. Verifique qual config tai esta ativo."):TR("Installation stopped. Check diagnostic log and .tpc-" APP_VERSION ".bak / .tpc-old files. Do not reboot until config.txt is present.","Instalacao interrompida. Confira log e arquivos .tpc-" APP_VERSION ".bak / .tpc-old. Nao reinicie ate confirmar que config.txt existe.");
            ui_text_wrapped(80,180,21,COL_TEXT,msg,800,30);
            ui_rounded_rect(498,440,382,64,8,COL_SIDEBAR);ui_text(518,458,22,COL_TEXT_BRIGHT,TR("O  Continue","O  Continuar"));
        }
        vita2d_end_drawing();vita2d_swap_buffers();sceKernelDelayThread(30000);
    }
}
