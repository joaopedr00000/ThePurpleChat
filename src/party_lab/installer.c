/* Optional installer, never downloads executable code or changes unrelated tai entries. */
#include "installer.h"
#include "config_edit.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include "model/settings.h"
#include "console.h"
#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#define MARK "ux0:data/discord/settings/party-installer-seen-" APP_VERSION
#define OPTIN "ux0:data/discord/settings/party-auto-update"
#define BETA_ENABLED "ux0:data/discord/settings/party-beta-enabled-" APP_VERSION
static int beta_enabled=-1;
#define CAP 65536
#define PLUGIN_CAP (16*1024*1024)
#define CFG_UR "ur0:tai/config.txt"
#define CFG_UX "ux0:tai/config.txt"
#define BRIDGE_SRC "app0:data/plugins/VitaPartyBridge.suprx"
#define MENU_SRC "app0:data/plugins/VitaPartyQuickMenu.suprx"
#define QMR_SRC "app0:data/plugins/QuickMenuReborn.suprx"
#define RCO_SRC "app0:data/plugins/qmr_plugin.rco"
#define CORE_SRC "app0:data/plugins/VitaPartyVoice.suprx"
#define QMR_DIR_UR "ur0:QuickMenuReborn"
#define QMR_DIR_UX "ux0:QuickMenuReborn"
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
static int ensure_dir(const char *path){
    SceIoStat st;int rc=sceIoGetstat(path,&st);
    if(rc<0){if((uint32_t)rc!=0x80010002u)return 0;sceIoMkdir(path,0777);rc=sceIoGetstat(path,&st);}
    return rc>=0&&SCE_S_ISDIR(st.st_mode);
}
/* Never overwrite a third-party installation of a different version. */
static int install_dependency(const char *src,const char *dst,int expected,int self){
    unsigned char *buf=malloc(PLUGIN_CAP);if(!buf)return -1;
    int n=read_file(src,buf,PLUGIN_CAP),rc=-14;
    if(n==expected&&(!self||!memcmp(buf,"SCE\0",4))){
        int existing=stat_path(dst);
        if(existing==1)rc=verify(dst,buf,n)?0:-15;
        else if(existing==0)rc=replace_file(dst,buf,n,PLUGIN_CAP);
    }
    free(buf);return rc;
}
static int install(void){
    int ur=stat_path(CFG_UR),ux=stat_path(CFG_UX);
    if(ur<0||ux<0||ur+ux!=1)return -100;
    const char *cfg=ur?CFG_UR:CFG_UX;
    unsigned char *old=malloc(CAP),*newcfg=malloc(CAP);
    if(!old||!newcfg){free(old);free(newcfg);return -101;}
    int n=read_file(cfg,old,CAP),q=0,rc=-102;
    if(n<=0)goto done;
    int nn=tpc_edit_config((const char*)old,(size_t)n,(char*)newcfg,CAP,1,&q);
    if(nn<0)goto done;
    /* V2.5 loads its RCO from ur0 unconditionally, but scans ux0 first. */
    if(!ensure_dir("ur0:tai")||!ensure_dir(QMR_DIR_UR)){rc=-104;goto done;}
    int uxdir=stat_path(QMR_DIR_UX);
    if(uxdir<0||(uxdir==1&&!ensure_dir(QMR_DIR_UX))){rc=-105;goto done;}
    const char *qmr=q==2?TPC_QMR_UX:TPC_QMR_UR;
    const char *client=uxdir?"ux0:QuickMenuReborn/VitaPartyQuickMenu.suprx":"ur0:QuickMenuReborn/VitaPartyQuickMenu.suprx";
    const char *inactive=uxdir?"ur0:QuickMenuReborn/VitaPartyQuickMenu.suprx":"ux0:QuickMenuReborn/VitaPartyQuickMenu.suprx";
    if(stat_path(inactive)!=0){rc=-106;goto done;} /* don't leave duplicate clients in both mounts */
    rc=install_dependency(QMR_SRC,qmr,14234,1);if(rc<0){rc-=500;goto done;}
    rc=install_dependency(RCO_SRC,QMR_DIR_UR "/qmr_plugin.rco",7728,0);if(rc<0){rc-=600;goto done;}
    rc=install_module(BRIDGE_SRC,TPC_BRIDGE_LINE);if(rc<0){rc-=200;goto done;}
    rc=install_module(MENU_SRC,client);if(rc<0){rc-=300;goto done;}
    rc=install_module(CORE_SRC,"ur0:tai/VitaPartyVoice.suprx");if(rc<0){rc-=700;goto done;}
    if(!verify(cfg,old,n)){rc=-103;goto done;}
    rc=replace_file(cfg,newcfg,nn,CAP);if(rc<0){rc-=400;goto done;}
    console_logf("[party-install] cfg=%s qmr=%s client=%s",cfg,qmr,client);
    rc=1;
done:
    free(old);free(newcfg);console_logf("[party-install] result=%d",rc);return rc;
}
static void mark_seen(void){
    if(stat_path(MARK)==0){const char a='1';write_new(MARK,&a,1);}
}
int party_installer_enabled(void){
    if(beta_enabled<0)beta_enabled=stat_path(BETA_ENABLED)==1;
    return beta_enabled;
}
void party_installer_screen(int force){
    if(!force)return; /* Public beta: never install or update on startup. */
    if(!force&&stat_path(MARK)!=0)return;
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,SCE_TOUCH_SAMPLING_STATE_START);
    /* This is a lab installer, not the completed voice feature. */
    int result=-999,finished=0,reboot_rc=0;unsigned prev=0;int touch_prev=0,armed=0;
    /* Prior opt-in authorizes replacing only the bundled VitaParty files on new versions. */
    if(!force&&stat_path(OPTIN)==1){result=install();finished=1;if(result>=0)mark_seen();}
    for(;;){
        SceCtrlData p={0};sceCtrlPeekBufferPositive(0,&p,1);
        unsigned press=p.buttons&~prev;prev=p.buttons;
        SceTouchData td={0};int touch=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&td,1)>=0&&td.reportNum;
        int tap=touch&&!touch_prev;touch_prev=touch;
        int x=touch?td.report[0].x/2:0,y=touch?td.report[0].y/2:0;
        if(!armed){if(!p.buttons&&!touch)armed=1;press=0;tap=0;}
        if(press&SCE_CTRL_CIRCLE||(tap&&x>=498&&x<=880&&y>=440&&y<=506)){if(!finished||result>=0)mark_seen();return;}
        if(!finished&&(press&SCE_CTRL_CROSS||(tap&&x>=80&&x<=462&&y>=440&&y<=506))){
            result=install();finished=1;if(result>=0){mark_seen();const char yes=1;if(stat_path(BETA_ENABLED)==0)write_new(BETA_ENABLED,&yes,1);beta_enabled=stat_path(BETA_ENABLED)==1;if(!beta_enabled)result=-109;}
            continue; /* show result before accepting another press */
        }
        if(finished&&result>=0&&(press&SCE_CTRL_CROSS||(tap&&x>=80&&x<=462&&y>=440&&y<=506))){
            if(sceIoSync("ur0:",0)>=0&&sceIoSync("ux0:",0)>=0){reboot_rc=scePowerRequestColdReset();console_logf("[party-install] cold reset rc=%08x",(unsigned)reboot_rc);if(reboot_rc>=0){sceKernelDelayThread(1500000);return;}}
            else reboot_rc=-1;
        }
        vita2d_start_drawing();vita2d_clear_screen();
        ui_rounded_rect(50,34,860,476,16,COL_ELEVATED);
        ui_text_bold(80,60,28,COL_TEXT_BRIGHT,"VitaParty Bridge / CangacoDev BR");
        if(!finished){
            ui_text_wrapped(80,112,20,COL_TEXT,TR("Optional experimental plugin. Tests native voice audio in the background and a QuickMenuReborn button. Real voice handoff is experimental; may fail due to memory. Timer and audio priority not available.","Plugin experimental opcional. Testa audio nativo em segundo plano e um botao via QuickMenuReborn. Transferencia real experimental; pode falhar por memoria. Contador e prioridade de audio indisponiveis."),800,27);
            ui_text_wrapped(80,230,19,COL_TEXT_MUTED,TR("Installs the bundled Bridge, QuickMenuReborn and menu client, backs up tai config, and updates *main. Installation and updates are manual in this beta. Restart to test.","Instala Bridge, QuickMenuReborn e cliente do menu inclusos, faz backup do config tai e atualiza *main. Instalacao e atualizacoes manuais nesta beta. Reinicie para testar."),800,26);
            ui_rounded_rect(80,440,382,64,8,COL_BLURPLE);ui_text_bold(100,458,22,COL_WHITE,TR("X  Install / update","X  Instalar / atualizar"));
            ui_rounded_rect(498,440,382,64,8,COL_SIDEBAR);ui_text(518,458,22,COL_TEXT_BRIGHT,TR("O  Not now","O  Agora nao"));
        }else{
            char detail[128];snprintf(detail,sizeof detail,TR("Installer result: %d","Resultado da instalacao: %d"),result);
            ui_text_bold(80,120,24,result>=0?COL_GREEN:COL_RED,detail);
            const char *msg=result==1?TR("Bridge, voice core and QuickMenu installed. Restart the system now?","Bridge, motor de voz e cliente do menu instalados. Deseja reiniciar o sistema agora?"):result==-515||result==-615?TR("Existing QuickMenuReborn differs from bundled V2.5. Preserved; check the installation before retrying.","QuickMenuReborn existente difere da V2.5 inclusa. Preservado; confira a instalacao antes de tentar novamente."):result==-106?TR("Conflicting menu client in the other storage. Preserved; check diagnostic log.","Cliente do menu em outro armazenamento. Preservado; confira o diagnostico."):result==-100?TR("Config missing, unreadable or ambiguous. No changes. Check which tai config is active.","Config ausente, ilegivel ou ambiguo. Sem alteracoes. Verifique qual config tai esta ativo."):TR("Installation stopped. Check diagnostic log and .tpc-" APP_VERSION ".bak / .tpc-old files. Do not reboot until config.txt is present.","Instalacao interrompida. Confira log e arquivos .tpc-" APP_VERSION ".bak / .tpc-old. Nao reinicie ate confirmar que config.txt existe.");
            ui_text_wrapped(80,180,21,COL_TEXT,msg,800,30);
            if(result>=0){ui_rounded_rect(80,440,382,64,8,COL_BLURPLE);ui_text_bold(100,458,22,COL_WHITE,TR("X  Restart now","X  Reiniciar agora"));if(reboot_rc<0)ui_text(80,365,18,COL_RED,TR("Restart request failed. Restart manually.","Falha ao reiniciar. Reinicie manualmente."));}
            ui_rounded_rect(498,440,382,64,8,COL_SIDEBAR);ui_text(518,458,22,COL_TEXT_BRIGHT,result>=0?TR("O  Later","O  Mais tarde"):TR("O  Continue","O  Continuar"));
        }
        vita2d_end_drawing();vita2d_swap_buffers();sceKernelDelayThread(30000);
    }
}
