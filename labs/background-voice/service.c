/* SPDX-License-Identifier: MIT
 * First gate: prove the separate process survives a foreground game.
 * Fixed 180-second wall-clock deadline. No power override or privileged hooks.
 */
#include <psp2/appmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include "lab_log.h"
#define DURATION_US 180000000ULL
#define INTERVAL_US 1000000U
int main(void){
    const unsigned long long start=sceKernelGetSystemTimeWide();
    unsigned long long previous=start;
    unsigned ticks=0,missed=0;
    char line[160];
    lab_append("[service] START; no mic, audio, network or credentials\n");
    while(1){
        unsigned long long now=sceKernelGetSystemTimeWide();
        if(now-start>=DURATION_US)break;
        unsigned long long gap=now-previous;
        if(ticks>0&&gap>1500000ULL)missed++;
        snprintf(line,sizeof line,"[service] tick=%u elapsed_ms=%llu gap_ms=%llu delayed=%u\n",
                 ticks,(now-start)/1000ULL,gap/1000ULL,missed);
        if(lab_append(line)<0)break; /* never spin on storage failure */
        previous=now;ticks++;
        sceKernelDelayThread(INTERVAL_US);
    }
    snprintf(line,sizeof line,"[service] END ticks=%u delayed=%u elapsed_ms=%llu\n",ticks,missed,(sceKernelGetSystemTimeWide()-start)/1000ULL);
    lab_append(line);
    return sceAppMgrDestroyAppByAppId(-2);
}
