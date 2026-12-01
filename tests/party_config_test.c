#include <assert.h>
#include <string.h>
#include "party_lab/config_edit.h"
int main(void){
    char out[1024],again[1024];int q=0;
    const char *in="# unchanged\r\n*KERNEL\r\nur0:tai/test.skprx\r\n*main\r\nur0:tai/VitaPartyBridge.suprx\r\nur0:tai/QuickMenuReborn.suprx\r\nur0:tai/VitaPartyQuickMenu.suprx\r\n*ALL\r\nux0:tai/other.suprx\r\n";
    int n=tpc_edit_config(in,strlen(in),out,sizeof out,1,&q);assert(n>0&&q==1);
    assert(!strstr(out,"VitaPartyQuickMenu")&&strstr(out,"ur0:tai/test.skprx\r\n")&&strstr(out,"ux0:tai/other.suprx\r\n"));
    assert(tpc_edit_config(out,n,again,sizeof again,1,&q)==n&&!strcmp(out,again));
    const char *dup="*main\n*main\n";assert(tpc_edit_config(dup,strlen(dup),out,sizeof out,1,&q)<0);
    const char *wrong="*KERNEL\nur0:tai/VitaPartyBridge.suprx\n";assert(tpc_edit_config(wrong,strlen(wrong),out,sizeof out,1,&q)<0);
    const char *none="*KERNEL\nur0:tai/x.skprx";assert(tpc_edit_config(none,strlen(none),out,sizeof out,1,&q)>0&&strstr(out,"\n*main\nur0:tai/VitaPartyBridge.suprx\nur0:tai/QuickMenuReborn.suprx\n")&&q==0);
    n=(int)strlen(out);assert(tpc_edit_config(out,n,again,sizeof again,1,&q)==n&&q==1&&!strcmp(out,again));
    const char *badq="*KERNEL\nur0:tai/QuickMenuReborn.suprx\n";assert(tpc_edit_config(badq,strlen(badq),out,sizeof out,1,&q)<0);
    assert(tpc_edit_config(in,strlen(in),out,8,1,&q)<0);
    return 0;
}
