#include "model/settings.h"
#include "auth/native_login.h"
#include "api/discord.h"
#include "tls/https_get.h"
#include "net_common.h"
#include "console.h"
#include "util/b64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/io/fcntl.h>
void nl_wipe(void *p,size_t n){volatile unsigned char *v=p;while(n--)*v++=0;}
static int field(char *dst,size_t cap,const char *s){
    if(!s||!*s||strlen(s)>=cap)return 0;
    memcpy(dst,s,strlen(s)+1);return 1;
}
static nl_result request(nl_session *s,const char *ca,const char *url,json_t *req,int sms_send){
    s->status[0]=0;s->http=0;s->api=0;s->retry_seconds=0;
    char *body=req?json_dumps(req,JSON_COMPACT):NULL;
    if(req)json_decref(req);
    if(!body){snprintf(s->status,sizeof s->status,TR("Out of memory","Memória insuficiente"));return NL_FAILED;}
    // Consistent, truthful client metadata for both password and MFA requests.
    static const char properties[]="{\"os\":\"PlayStation Vita\",\"browser\":\"ThePurpleChat\",\"device\":\"PS Vita\",\"browser_user_agent\":\"ThePurpleChat/1.08 (PlayStation Vita)\",\"client_version\":\"1.08\",\"release_channel\":\"beta\"}";
    char encoded[4*((sizeof properties+2)/3)+1],header[sizeof encoded+24];
    b64_encode((const unsigned char*)properties,strlen(properties),encoded);
    snprintf(header,sizeof header,"X-Super-Properties: %s",encoded);
    const char *headers[]={"User-Agent: ThePurpleChat/1.08 (PlayStation Vita)","Content-Type: application/json","Accept: application/json",header,NULL};
    unsigned char *out=NULL;int n=0;long http=0;
    net_lock();
    int rc=https_request("POST",url,ca,headers,(unsigned char*)body,(int)strlen(body),&out,&n,&http,1024*1024);
    net_unlock();nl_wipe(body,strlen(body));free(body);
    json_t *root=out&&n>0?json_loadb((char*)out,(size_t)n,0,NULL):NULL;
    if(out){if(n>0)nl_wipe(out,(size_t)n);free(out);}
    nl_result r=NL_FAILED;
    long api=json_is_object(root)?(long)json_integer_value(json_object_get(root,"code")):0;
    int captcha=json_is_object(root)&&(json_object_get(root,"captcha_key")||json_object_get(root,"captcha_sitekey")||json_object_get(root,"captcha_service"));
    s->http=http;s->api=api;
    console_logf("[native-auth] rc=%d HTTP=%ld API=%ld captcha=%d json=%d",rc,http,api,captcha,json_is_object(root));
    if(rc!=0)snprintf(s->status,sizeof s->status,TR("Network/TLS failure. Check Vita clock and log.","Falha TLS/rede. Verifique relógio e log."));
    else if(captcha){r=NL_CAPTCHA;snprintf(s->status,sizeof s->status,"CAPTCHA required (HTTP %ld / API %ld).",http,api);}
    else if(http==429){
        double wait=json_is_object(root)?json_number_value(json_object_get(root,"retry_after")):0;
        if(!(wait>0))wait=60;
        if(wait>86400)wait=86400;
        s->retry_seconds=(unsigned)wait+1;
        snprintf(s->status,sizeof s->status,TR("Rate limited. Wait %u seconds.","Limite de tentativas. Aguarde %u segundos."),s->retry_seconds);
    }
    else if(sms_send && (http==200||http==204)){r=NL_SMS_SENT;}
    else if(http==200 && json_is_object(root)){
        json_t *actions=json_object_get(root,"required_actions");
        if(json_is_array(actions)&&json_array_size(actions))snprintf(s->status,sizeof s->status,TR("Additional verification required by Discord.","O Discord exige verificação adicional."));
        else if(field(s->token,sizeof s->token,json_string_value(json_object_get(root,"token")))){r=NL_SUCCESS;}
        else if(json_is_true(json_object_get(root,"mfa"))&&field(s->ticket,sizeof s->ticket,json_string_value(json_object_get(root,"ticket")))){
            field(s->instance,sizeof s->instance,json_string_value(json_object_get(root,"login_instance_id")));
            s->methods=0;
            if(json_is_true(json_object_get(root,"totp")))s->methods|=NL_METHOD_TOTP;
            if(json_is_true(json_object_get(root,"sms")))s->methods|=NL_METHOD_SMS;
            if(json_is_true(json_object_get(root,"backup")))s->methods|=NL_METHOD_BACKUP;
            if(s->methods)r=NL_MFA;
            else snprintf(s->status,sizeof s->status,TR("Passkey/security key verification requires official Discord.","Chave de segurança exige o Discord oficial."));
        }else snprintf(s->status,sizeof s->status,TR("Invalid login response.","Resposta de login inválida."));
    } else if(api==60008){
        snprintf(s->status,sizeof s->status,TR("2FA code rejected (60008). Use a new code or another enabled method.","Código 2FA recusado (60008). Tente novo código."));
        if(s->ticket[0]&&s->methods)r=NL_MFA_RETRY;
    } else if(api==60006)snprintf(s->status,sizeof s->status,TR("2FA session expired. Sign in again (60006).","Sessão 2FA expirada. Entre novamente (60006)."));
    else if(api==70007)snprintf(s->status,sizeof s->status,TR("Phone verification required. Use official Discord (API %ld).","Verificação por telefone exigida (API %ld)."),api);
    else if(api==50035){
        json_t *e=json_is_object(root)?json_object_get(root,"errors"):NULL;
        const char *field_name=json_is_object(e)&&json_object_get(e,"login")?"login":json_is_object(e)&&json_object_get(e,"password")?"password":json_is_object(e)&&json_object_get(e,"code")?"2FA code":"request";
        snprintf(s->status,sizeof s->status,TR("Invalid %s (HTTP %ld / API %ld).","Campo %s inválido (HTTP %ld / API %ld)."),field_name,http,api);
    }else snprintf(s->status,sizeof s->status,TR("Login rejected: HTTP %ld / API %ld%s","Login recusado: HTTP %ld / API %ld%s"),http,api,json_is_object(root)?"":" (not JSON)");
    if(root)json_decref(root);
    return r;
}
nl_result nl_login(nl_session *s,const char *ca,const char *login,const char *password){
    nl_wipe(s,sizeof *s);
    return request(s,ca,DISCORD_API_BASE "/auth/login",json_pack("{s:s,s:s,s:b,s:n,s:n}","login",login,"password",password,"undelete",0,"login_source","gift_code_sku_id"),0);
}
nl_result nl_verify(nl_session *s,const char *ca,unsigned method,const char *code){
    const char *path=method==NL_METHOD_TOTP?DISCORD_API_BASE "/auth/mfa/totp":method==NL_METHOD_SMS?DISCORD_API_BASE "/auth/mfa/sms":method==NL_METHOD_BACKUP?DISCORD_API_BASE "/auth/mfa/backup":NULL;
    if(!path||!(s->methods&method)||!s->ticket[0])return NL_FAILED;
    if(method!=NL_METHOD_BACKUP&&(strlen(code)!=6||strspn(code,"0123456789")!=6)){snprintf(s->status,sizeof s->status,TR("Enter exactly six digits.","Digite exatamente seis dígitos."));return NL_MFA_RETRY;}
    json_t *j=json_pack("{s:s,s:s,s:n,s:n}","ticket",s->ticket,"code",code,"login_source","gift_code_sku_id");
    if(j&&s->instance[0])json_object_set_new(j,"login_instance_id",json_string(s->instance));
    return request(s,ca,path,j,0);
}
nl_result nl_send_sms(nl_session *s,const char *ca){
    if(!(s->methods&NL_METHOD_SMS)||!s->ticket[0])return NL_FAILED;
    return request(s,ca,DISCORD_API_BASE "/auth/mfa/sms/send",json_pack("{s:s}","ticket",s->ticket),1);
}
// Import only an explicitly supplied, previously authorized native session.
// Never read a browser profile, cookies or password. Never log file contents.
int nl_import(char *token,size_t cap){
    char buf[4097];SceUID fd=sceIoOpen("ux0:data/discord-auth.json",SCE_O_RDONLY,0);
    if(fd<0)fd=sceIoOpen("ux0:data/vitadiscord-auth.json",SCE_O_RDONLY,0); // legacy import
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
        if(kind&&(!strcmp(kind,"discord-session-v1")||!strcmp(kind,"vitadiscord-session-v1"))&&t&&strlen(t)<cap&&strlen(t)>20&&strspn(t,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")==strlen(t))
            ok=field(token,cap,t);
    }
    if(j)json_decref(j);
    return ok?0:-2;
}
