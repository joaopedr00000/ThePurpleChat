/* SPDX-License-Identifier: MIT -- real voice-only background service, experimental. */
#include "bg_lab4/protocol.h"
#include "bg_lab4/sim_call.h"
#include "model/settings.h"
#include "model/store.h"
#include "auth/tokenstore.h"
#include "api/discord.h"
#include "gateway/gateway.h"
#include "voice/voice.h"
#include "voice/voice_audio.h"
#include "net_common.h"
#include "tls/ca_bundle.h"
#include "console.h"
#include <psp2/appmgr.h>
#include <psp2/kernel/processmgr.h>
#include <mbedtls/platform_util.h>
#include <stdio.h>
unsigned int _newlib_heap_size_user=40*1024*1024;
#define BG4_MAX_US 300000000ULL
static int wait_gateway(uint64_t deadline){
 while((uint64_t)sceKernelGetSystemTimeWide()<deadline&&!bg4_stopping()&&!gateway_auth_failed()){
  if(!strcmp(gateway_status(),"Connected"))return 1;
  sceKernelDelayThread(100000);
 }return 0;
}
int main(void){
 bg4_request req={0};char token[128]={0},ca[256]={0};int net=0,gw=0,joined=0;
 uint64_t start=sceKernelGetSystemTimeWide(),deadline=start+BG4_MAX_US;
 sceIoMkdir(BG4_DIR,0777);console_init(NULL);
 console_logf("[bg4] START");
 if(!bg4_read(BG4_REQUEST,&req,sizeof req)){console_logf("[bg4] no request");goto end;}
 if(sceIoRemove(BG4_REQUEST)<0||req.magic!=BG4_MAGIC||req.mic>BG4_SIM_MIC_MODE||start<req.issued||start-req.issued>30000000ULL||(req.mic>=BG4_SIM_MODE?(req.guild[0]||req.channel[0]):(!bg4_id(req.guild,1)||!bg4_id(req.channel,0)))||bg4_stopping()){console_logf("[bg4] invalid or expired request");goto end;}
 if(!bg4_write(BG4_ACTIVE,&start,sizeof start))goto end;
 if(req.mic>=BG4_SIM_MODE){bg4_sim_call(req.mic==BG4_SIM_MIC_MODE,deadline,2);goto end;}
 settings_load();
 if(settings_locked()||tokenstore_protection()!=TOKENSTORE_AUTOMATIC||!tokenstore_open(NULL,false)||!tokenstore_load(token,sizeof token)){
  console_logf("[bg4] saved automatic account unavailable or app locked; no bypass");goto end;
 }
 tokenstore_lock();g_settings.push_to_talk=0;
 store_init();if(!store_bg_initialized()){console_logf("[bg4] store allocation failed");goto end;}
 net_app_path(ca,sizeof ca,"data/cacert.pem");ca_bundle_init(ca);
 if(!ca_bundle_get()||net_init()!=0){console_logf("[bg4] network/CA init failed");goto end;}net=1;
 if(!net_wait_for_connection(10000)||bg4_stopping())goto end;
 discord_user me={0};int rc=discord_get_me(token,ca,&me);
 console_logf("[bg4] identity HTTP=%d",rc);if(rc!=200)goto end;
 store_lock();store_set_me(me.username,me.global_name,me.id,me.avatar);store_unlock();
 if(gateway_start(token,ca)!=0)goto end;
 gw=1;
 if(!wait_gateway(sceKernelGetSystemTimeWide()+30000000ULL))goto end;
 if(voice_join(req.guild,req.channel,token,ca)!=0){console_logf("[bg4] voice join refused");goto end;}joined=1;
 mbedtls_platform_zeroize(token,sizeof token);
 int was_ready=0;uint64_t last=0;
 while((uint64_t)sceKernelGetSystemTimeWide()<deadline&&!bg4_stopping()&&voice_active()&&!gateway_auth_failed()){
  uint64_t now=sceKernelGetSystemTimeWide();int ready=voice_media_ready();
  if(ready&&!was_ready){
   console_logf("[bg4] media ready mic_requested=%d",req.mic);
   if(req.mic&&voice_audio_mic_available())voice_set_muted(0);
  }else if(!ready&&was_ready){voice_set_muted(1);console_logf("[bg4] media disconnected");}
  was_ready=ready;
  if(now-last>=1000000ULL){
   last=now;if(!bg4_write(BG4_ACTIVE,&now,sizeof now))break;
   console_logf("[bg4] tick elapsed_ms=%u ready=%d mic=%d decoded=%u ping_ms=%d",(unsigned)((now-start)/1000ULL),ready,!voice_audio_muted(),voice_audio_received(),voice_ping_ms());
  }
  sceKernelDelayThread(100000);
 }
end:
 if(joined){voice_set_muted(1);voice_leave();sceKernelDelayThread(500000);}
 if(gw)gateway_stop();
 if(net)net_finish();
 tokenstore_lock();mbedtls_platform_zeroize(token,sizeof token);
 sceIoRemove(BG4_ACTIVE);sceIoRemove(BG4_REQUEST);
 console_logf("[bg4] END elapsed_ms=%u",(unsigned)((sceKernelGetSystemTimeWide()-start)/1000ULL));
 sceKernelDelayThread(2500000);return sceAppMgrDestroyAppByAppId(-2);
}
