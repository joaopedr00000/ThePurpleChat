/* SPDX-License-Identifier: MIT
 * Independent probe based on the documented BG-App-PSV / BGFTP launch pattern.
 * No Discord data, credentials, microphone, audio or network are accessed.
 */
#include <psp2/sysmodule.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include "lab_log.h"
extern int SceBgAppUtil_7C3525B5(int);
int main(void){
    char line[128];
    lab_append("\n[launcher] explicit lab launch\n");
    int load=sceSysmoduleLoadModule(SCE_SYSMODULE_BG_APP_UTIL);
    snprintf(line,sizeof line,"[launcher] module rc=0x%08X\n",(unsigned)load);
    lab_append(line);
    if(load>=0){
        /* Mode 0 is the value demonstrated by BG-App-PSV and BGFTP. */
        int rc=SceBgAppUtil_7C3525B5(0);
        snprintf(line,sizeof line,"[launcher] start rc=0x%08X; launcher exiting\n",(unsigned)rc);
        lab_append(line);
    }
    sceKernelExitProcess(0);
    return 0;
}
