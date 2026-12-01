/* Pure, bounded taiHEN config editing; no file I/O. */
#ifndef TPC_PARTY_CONFIG_EDIT_H
#define TPC_PARTY_CONFIG_EDIT_H
#include <stddef.h>
#include <string.h>
#define TPC_BRIDGE_LINE "ur0:tai/VitaPartyBridge.suprx"
#define TPC_OLD_MENU_LINE "ur0:tai/VitaPartyQuickMenu.suprx"
#define TPC_QMR_UR "ur0:tai/QuickMenuReborn.suprx"
#define TPC_QMR_UX "ux0:tai/QuickMenuReborn.suprx"
static inline int tpc_line_eq(const char *p,size_t n,const char *k){
    while(n&&(*p==' '||*p=='\t')){p++;n--;}
    while(n&&(p[n-1]==' '||p[n-1]=='\t'||p[n-1]=='\r'||p[n-1]=='\n'))n--;
    return n==strlen(k)&&!memcmp(p,k,n);
}
static inline int tpc_append(char *out,size_t cap,size_t *used,const char *p,size_t n){
    if(*used>=cap||n>=cap-*used)return -1;
    memcpy(out+*used,p,n);*used+=n;out[*used]=0;return 0;
}
/* Returns byte count or -1. Existing unknown lines preserved verbatim.
   qmr=0 none; 1 ur0; 2 ux0. Only recognize known, explicitly configured QMR. */
static inline int tpc_edit_config(const char *in,size_t len,char *out,size_t cap,int enable,int *qmr){
    size_t at=0,used=0;int main_seen=0,in_main=0,bridge_written=0;
    *qmr=0;if(!cap||memchr(in,0,len))return -1;out[0]=0;
    const char *nl="\n";size_t nn=1;
    for(size_t i=0;i+1<len;i++)if(in[i]=='\r'&&in[i+1]=='\n'){nl="\r\n";nn=2;break;}
    while(at<len){
        size_t end=at;while(end<len&&in[end]!='\n')end++;if(end<len)end++;
        const char *p=in+at;size_t n=end-at;
        const char *trim=p;size_t tn=n;while(tn&&(*trim==' '||*trim=='\t')){trim++;tn--;}
        if(tn&&*trim=='*'){
            if(tpc_line_eq(p,n,"*main")){if(++main_seen>1)return -1;in_main=1;}
            else in_main=0;
            if(tpc_append(out,cap,&used,p,n)<0)return -1;
            if(in_main&&enable){
                if(n&&p[n-1]!='\n'&&tpc_append(out,cap,&used,nl,nn)<0)return -1;
                if(tpc_append(out,cap,&used,TPC_BRIDGE_LINE,sizeof(TPC_BRIDGE_LINE)-1)<0||tpc_append(out,cap,&used,nl,nn)<0)return -1;
                bridge_written=1;
            }
        }else if(tpc_line_eq(p,n,TPC_BRIDGE_LINE)||tpc_line_eq(p,n,TPC_OLD_MENU_LINE)){
            if(!in_main)return -1; /* unexpected placement, don't alter config */
        }else{
            int kind=tpc_line_eq(p,n,TPC_QMR_UR)?1:tpc_line_eq(p,n,TPC_QMR_UX)?2:0;
            if(kind){if(!in_main||*qmr)return -1;*qmr=kind;}
            if(tpc_append(out,cap,&used,p,n)<0)return -1;
        }
        at=end;
    }
    if(enable&&!bridge_written){
        if(used&&out[used-1]!='\n'&&tpc_append(out,cap,&used,nl,nn)<0)return -1;
        if(tpc_append(out,cap,&used,"*main",5)<0||tpc_append(out,cap,&used,nl,nn)<0||
           tpc_append(out,cap,&used,TPC_BRIDGE_LINE,sizeof(TPC_BRIDGE_LINE)-1)<0||tpc_append(out,cap,&used,nl,nn)<0)return -1;
    }
    if(enable&&!*qmr){
        /* Add QMR directly after our bridge entry, without moving other lines. */
        size_t a=0;
        while(a<used){
            size_t e=a;while(e<used&&out[e]!='\n')e++;if(e<used)e++;
            if(tpc_line_eq(out+a,e-a,TPC_BRIDGE_LINE)){
                a=e;size_t add=sizeof(TPC_QMR_UR)-1+nn;
                if(add>=cap-used)return -1;
                memmove(out+a+add,out+a,used-a+1);
                memcpy(out+a,TPC_QMR_UR,sizeof(TPC_QMR_UR)-1);
                memcpy(out+a+sizeof(TPC_QMR_UR)-1,nl,nn);
                used+=add;break;
            }
            a=e;
        }
    }
    return (int)used;
}
#endif
