#ifndef VITADISCORD_NATIVE_LOGIN_H
#define VITADISCORD_NATIVE_LOGIN_H
#include <stddef.h>
typedef enum { NL_FAILED, NL_SUCCESS, NL_TOTP, NL_CAPTCHA, NL_MFA, NL_SMS_SENT, NL_MFA_RETRY } nl_result;
typedef struct { char ticket[1024], instance[128], token[128], status[160]; unsigned methods, retry_seconds; long http, api; } nl_session;
void nl_wipe(void *p,size_t n);
nl_result nl_login(nl_session *s,const char *ca,const char *login,const char *password);
#define NL_METHOD_TOTP 1u
#define NL_METHOD_SMS 2u
#define NL_METHOD_BACKUP 4u
nl_result nl_verify(nl_session *s,const char *ca,unsigned method,const char *code);
nl_result nl_send_sms(nl_session *s,const char *ca);
int nl_import(char *token,size_t cap);
#endif
