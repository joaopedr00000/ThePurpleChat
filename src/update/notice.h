#ifndef VD_NOTICE_H
#define VD_NOTICE_H
#include <stddef.h>
#include <stdint.h>
typedef enum { NOTICE_OFF=0, NOTICE_CHECKING, NOTICE_CLEAR, NOTICE_ADVISORY, NOTICE_WARNING, NOTICE_UNAVAILABLE } notice_state;
#define NOTICE_MAX_BYTES 256
#define NOTICE_MAX_AGE 172800u
/* Parse only authenticated canonical payload, not the signature. */
notice_state notice_parse(const unsigned char *p,size_t n,uint64_t now);
void notice_start(const char *ca);
notice_state notice_poll(void);
#endif
