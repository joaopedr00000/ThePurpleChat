#include "log_format.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

static int numeric_only(const char *p){
    for(;*p;p++){
        if(*p!='%')continue;
        ++p;if(!*p)return 0;if(*p=='%')continue;
        while(*p&&strchr("-+ #0",*p))++p;
        while(isdigit((unsigned char)*p))++p;
        if(*p=='.'){++p;while(isdigit((unsigned char)*p))++p;}
        if(*p=='h'||*p=='l'){char c=*p++;if(*p==c)++p;}
        else if(*p&&strchr("jztL",*p))++p;
        if(!*p||!strchr("diouxXfFeEgGaA",*p))return 0;
    }
    return 1;
}
void log_format(char *out,size_t cap,const char *fmt,va_list ap){
    if(!out||!cap)return;
    if(!fmt){snprintf(out,cap,"[log] missing format");return;}
    if(numeric_only(fmt))vsnprintf(out,cap,fmt,ap);
    else snprintf(out,cap,"%s [arguments omitted]",fmt);
    out[cap-1]=0;
    for(char *p=out;*p;p++)if((unsigned char)*p<32||*p==127)*p=' ';
}
