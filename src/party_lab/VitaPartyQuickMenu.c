/* SPDX-License-Identifier: MIT -- CangacoDev BR.
 * Lab: intercept one known PAF label API; no offsets or system file edits.
 * The opt-in visual change does not change the original Party audio callback. */
#include "common.h"
#define LOG PARTY_DIR "/quickmenu.log"
#define ENABLE PARTY_DIR "/menu-label-test.enable"
static SceUID hook=-1;
static tai_hook_ref_t original;
static unsigned seen;
static unsigned called;
static int replace_label;
typedef const uint16_t *(*label_fn)(void *,const void *);
static const uint16_t *find16(const uint16_t *s,const uint16_t *needle) {
    if(!s||!needle)return NULL;
    for(unsigned i=0;i<192&&s[i];i++){
        unsigned j=0;
        while(needle[j]&&i+j<192&&s[i+j]&&s[i+j]==needle[j])j++;
        if(!needle[j])return s+i;
    }
    return NULL;
}
static int contains(const uint16_t *s,const void *needle){return find16(s,(const uint16_t*)needle)!=NULL;}
static const uint16_t *label_hook(void *plugin,const void *param){
    const uint16_t *text=TAI_CONTINUE(const uint16_t *,original,plugin,param);
    if(__atomic_exchange_n(&called,1,__ATOMIC_ACQ_REL)==0)
        party_log(LOG,"[menu] SceShell PAF label import invoked\n");
    if(!text||!contains(text,u"Party")||!contains(text,u"Prior"))return text;
    int pt=contains(text,u"Priorizar")&&(contains(text,u"bate-papo")||contains(text,u"bate papo"));
    int en=contains(text,u"Prioritize")&&contains(text,u"Chat Audio");
    if(!pt&&!en)return text;
    /* No logging of unrelated resources, no allocations, no widget offsets. */
    if(__atomic_exchange_n(&seen,1,__ATOMIC_ACQ_REL)==0)
        party_log(LOG,pt?"[menu] matched Portuguese Party priority label\n":"[menu] matched English Party priority label\n");
    if(!replace_label)return text;
    return (const uint16_t*)(pt?u"Priorizar \u00e1udio de bate-papo do Discord (teste)":u"Prioritize Discord Chat Audio (test)");
}
int module_start(SceSize argc,const void *args){
    (void)argc;(void)args;
    const char *early="ur0:tai/TPC-quickmenu-boot.log";
    if(party_boot(early,LOG,"quickmenu")<0)return SCE_KERNEL_START_FAILED;
    replace_label=party_exists(ENABLE);
    /* taiHEN cannot hook exports of shared libraries. Hook only the
       SceShell import of the known ScePafToplevel label lookup. */
    hook=taiHookFunctionImport(&original,"SceShell",0x4D9A9DD0,0x19CEFDA7,label_hook);
    char line[160];sceClibSnprintf(line,sizeof line,"[menu] SceShell label import hook=%08x visual_test=%d (native audio callback unchanged)\n",(unsigned)hook,replace_label);party_write(early,line);party_log(LOG,line);
    return hook<0?SCE_KERNEL_START_FAILED:SCE_KERNEL_START_SUCCESS;
}
int module_stop(SceSize argc,const void *args){
    (void)argc;(void)args;
    if(hook>=0){if(taiHookRelease(hook,original)<0)return SCE_KERNEL_STOP_FAIL;hook=-1;}
    return SCE_KERNEL_STOP_SUCCESS;
}
