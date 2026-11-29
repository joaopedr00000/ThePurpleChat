#ifndef VITADISCORD_NATIVE_LOGIN_H
#define VITADISCORD_NATIVE_LOGIN_H
#include <stddef.h>
typedef enum { NL_FAILED, NL_SUCCESS, NL_TOTP, NL_CAPTCHA } nl_result;
typedef struct { char ticket[1024], instance[128], token[128], status[160]; } nl_session;
void nl_wipe(void *p,size_t n);
nl_result nl_login(nl_session *s,const char *ca,const char *login,const char *password);
nl_result nl_totp(nl_session *s,const char *ca,const char *code);
int nl_import(char *token,size_t cap);
#endif
