/* Standalone lightweight Party-style probe; no network, account, renderer or Discord state. */
#include "bg_lab4/protocol.h"
#include "bg_lab4/sim_call.h"
#include "console.h"
#include <psp2/appmgr.h>
#include <psp2/audioout.h>
#include <psp2/kernel/processmgr.h>
unsigned int _newlib_heap_size_user=4*1024*1024;
int main(void){
 uint64_t start=(uint64_t)sceKernelGetSystemTimeWide();bg4_request req={0};
 sceIoMkdir(BG4_DIR,0777);
 const char entry[]="PARTY-R3 service main entered\n";bg4_write(BG4_ENTRY_LOG,entry,sizeof entry-1);
 console_init(NULL);
 console_logf("[party-probe] START heap_kib=4096 requested_budget_kib=16384");
 SceAppMgrBudgetInfo budget={0};budget.size=sizeof budget;
 int rc=sceAppMgrGetBudgetInfo(&budget);
 console_logf("[party-probe] budget rc=%d mode=%d user_total_kib=%u user_free_kib=%u phycont_total_kib=%u phycont_free_kib=%u",rc,budget.app_mode,budget.total_user_rw_mem/1024,budget.free_user_rw/1024,budget.total_phycont_mem/1024,budget.free_phycont_mem/1024);
 if(bg4_read(BG4_REQUEST,&req,sizeof req)&&sceIoRemove(BG4_REQUEST)>=0&&req.magic==BG4_MAGIC&&req.mic>=BG4_SIM_MODE&&req.mic<=BG4_BGM_PROBE&&start>=req.issued&&start-req.issued<=30000000ULL&&!req.guild[0]&&!req.channel[0]&&!bg4_stopping()){
  if(bg4_write(BG4_ACTIVE,&start,sizeof start)){
   const unsigned char ready=1;bg4_write(BG4_READY,&ready,1);
   int profile=req.mic==BG4_MAIN_PROBE?SCE_AUDIO_OUT_PORT_TYPE_MAIN:req.mic==BG4_BGM_PROBE?SCE_AUDIO_OUT_PORT_TYPE_BGM:SCE_AUDIO_OUT_PORT_TYPE_VOICE;
   bg4_sim_call(req.mic==BG4_SIM_MIC_MODE,start+300000000ULL,profile);
  }
 }else console_logf("[party-probe] invalid/expired request");
 sceIoRemove(BG4_ACTIVE);sceIoRemove(BG4_REQUEST);sceIoRemove(BG4_READY);
 console_logf("[party-probe] END elapsed_ms=%u",(unsigned)(((uint64_t)sceKernelGetSystemTimeWide()-start)/1000));
 return sceAppMgrDestroyAppByAppId(-2);
}
