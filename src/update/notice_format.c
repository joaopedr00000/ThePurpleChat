#include "update/notice.h"
#include <string.h>
static int digits(const unsigned char *p,uint64_t *out){
    uint64_t v=0;
    for(unsigned i=0;i<10;i++){if(p[i]<'0'||p[i]>'9')return 0;v=v*10+(p[i]-'0');}
    *out=v;return 1;
}
notice_state notice_parse(const unsigned char *p,size_t n,uint64_t now){
    static const char prefix[]="TPC-NOTICE-1\n";
    const size_t z=sizeof prefix-1;
    /* prefix + one ASCII severity + newline + two fixed-width UTC times */
    if(!p||n!=z+24||memcmp(p,prefix,z)||p[z+1]!='\n'||p[z+12]!='\n'||p[z+23]!='\n')return NOTICE_UNAVAILABLE;
    uint64_t issued,expires;
    if(!digits(p+z+2,&issued)||!digits(p+z+13,&expires)||
       issued<1700000000u||expires<=issued||expires-issued>NOTICE_MAX_AGE||
       now<issued||now>=expires)return NOTICE_UNAVAILABLE;
    switch(p[z]){case '0':return NOTICE_CLEAR;case '1':return NOTICE_ADVISORY;case '2':return NOTICE_WARNING;default:return NOTICE_UNAVAILABLE;}
}
