#include "auth/native_login.h"
#include "api/discord.h"
#include "tls/https_get.h"
#include "net_common.h"
#include "console.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/io/fcntl.h>
void nl_wipe(void *p,size_t n){volatile unsigned char *v=p;while(n--)*v++=0;}
static int field(char *dst,size_t cap,const char *s){
    if(!s||!*s||strlen(s)>=cap)return 0;
    memcpy(dst,s,strlen(s)+1);return 1;
}
static nl_result request(nl_session *s,const char *ca,const char *url,json_t *req){
    char *body=req?json_dumps(req,JSON_COMPACT):NULL;
    if(req)json_decref(req);
    if(!body){snprintf(s->status,sizeof s->status,"Out of memory");return NL_FAILED;}
    const char *headers[]={"User-Agent: VitaDiscord/1.06 (PlayStation Vita)","Content-Type: application/json","Accept: application/json",NULL};
    unsigned char *out=NULL;int n=0;long http=0;
    net_lock();
    int rc=https_request("POST",url,ca,headers,(unsigned char*)body,(int)strlen(body),&out,&n,&http,1024*1024);
    net_unlock();nl_wipe(body,strlen(body));free(body);
    json_t *root=out&&n>0?json_loadb((char*)out,(size_t)n,0,NULL):NULL;
    if(out){if(n>0)nl_wipe(out,(size_t)n);free(out);}
    nl_result r=NL_FAILED;
    long api=json_is_object(root)?(long)json_integer_value(json_object_get(root,"code")):0;
    int captcha=json_is_object(root)&&(json_object_get(root,"captcha_key")||json_object_get(root,"captcha_sitekey")||json_object_get(root,"captcha_service"));
    console_logf("[native-auth] rc=%d HTTP=%ld API=%ld captcha=%d",rc,http,api,captcha);
    if(rc!=0)snprintf(s->status,sizeof s->status,"Network/TLS failure. Check Vita clock and log.");
    else if(captcha){r=NL_CAPTCHA;snprintf(s->status,sizeof s->status,"CAPTCHA required. Native challenge unavailable.");}
    else if(http==200 && json_is_object(root)){
        json_t *actions=json_object_get(root,"required_actions");
        if(json_is_array(actions)&&json_array_size(actions))snprintf(s->status,sizeof s->status,"Additional verification required by Discord.");
        else if(field(s->token,sizeof s->token,json_string_value(json_object_get(root,"token")))){r=NL_SUCCESS;}
        else if(json_is_true(json_object_get(root,"mfa"))&&field(s->ticket,sizeof s->ticket,json_string_value(json_object_get(root,"ticket")))){
            field(s->instance,sizeof s->instance,json_string_value(json_object_get(root,"login_instance_id")));
            if(json_is_true(json_object_get(root,"totp"))){r=NL_TOTP;}
            else snprintf(s->status,sizeof s->status,"This MFA method is not implemented.");
        }else snprintf(s->status,sizeof s->status,"Invalid login response.");
    } else snprintf(s->status,sizeof s->status,"Login rejected: HTTP %ld / API %ld",http,api);
    if(root)json_decref(root);
    return r;
}
nl_result nl_login(nl_session *s,const char *ca,const char *login,const char *password){
    nl_wipe(s,sizeof *s);
    return request(s,ca,DISCORD_API_BASE "/auth/login",json_pack("{s:s,s:s}","login",login,"password",password));
}
nl_result nl_totp(nl_session *s,const char *ca,const char *code){
    if(strlen(code)!=6||strspn(code,"0123456789")!=6){snprintf(s->status,sizeof s->status,"Enter six digits.");return NL_FAILED;}
    json_t *j=json_pack("{s:s,s:s}","ticket",s->ticket,"code",code);
    if(j&&s->instance[0])json_object_set_new(j,"login_instance_id",json_string(s->instance));
    return request(s,ca,DISCORD_API_BASE "/auth/mfa/totp",j);
}
// Import only an explicitly supplied, previously authorized native session.
// Never read a browser profile, cookies or password. Never log file contents.
int nl_import(char *token,size_t cap){
    char buf[4097];SceUID fd=sceIoOpen("ux0:data/vitadiscord-auth.json",SCE_O_RDONLY,0);
    if(fd<0)return -1;
    int n=sceIoRead(fd,buf,sizeof buf);sceIoClose(fd);
    if(n<=0||n>4096){nl_wipe(buf,sizeof buf);return -2;}
    int off=n>=3&&(unsigned char)buf[0]==0xef&&(unsigned char)buf[1]==0xbb&&(unsigned char)buf[2]==0xbf?3:0;
    json_t *j=json_loadb(buf+off,(size_t)(n-off),JSON_REJECT_DUPLICATES,NULL);
    nl_wipe(buf,sizeof buf);
    int ok=0;
    if(json_is_object(j)){
        const char *kind=json_string_value(json_object_get(j,"format"));
        const char *t=json_string_value(json_object_get(j,"token"));
        if(kind&&!strcmp(kind,"vitadiscord-session-v1")&&t&&strlen(t)<cap&&strlen(t)>20&&strspn(t,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")==strlen(t))
            ok=field(token,cap,t);
    }
    if(j)json_decref(j);
    return ok?0:-2;
}
