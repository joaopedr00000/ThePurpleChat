#include "update/notice.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#define CHECK(p,t,s) assert(notice_parse((const unsigned char*)(p),strlen(p),t)==s)
int main(void){
    const char *good="TPC-NOTICE-1\n2\n1800000000\n1800003600\n";
    CHECK(good,1800000000u,NOTICE_WARNING);
    CHECK(good,1799999999u,NOTICE_UNAVAILABLE);
    CHECK(good,1800003600u,NOTICE_UNAVAILABLE);
    CHECK("TPC-NOTICE-1\n0\n1800000000\n1800003600\n",1800000001u,NOTICE_CLEAR);
    CHECK("TPC-NOTICE-1\n1\n1800000000\n1800003600\n",1800000001u,NOTICE_ADVISORY);
    CHECK("TPC-NOTICE-1\n3\n1800000000\n1800003600\n",1800000001u,NOTICE_UNAVAILABLE);
    CHECK("TPC-NOTICE-1\n2\n1800000000\n1801000000\n",1800000001u,NOTICE_UNAVAILABLE);
    CHECK("TPC-NOTICE-1\n2\n1800000000\n1799999999\n",1800000001u,NOTICE_UNAVAILABLE);
    CHECK("TPC-NOTICE-1\n2\n180000000x\n1800003600\n",1800000001u,NOTICE_UNAVAILABLE);
    CHECK("TPC-NOTICE-1\n2\n1800000000\n1800003600\nextra",1800000001u,NOTICE_UNAVAILABLE);
    assert(notice_parse(NULL,0,0)==NOTICE_UNAVAILABLE);
    for(size_t i=0;i<strlen(good);i++)assert(notice_parse((const unsigned char*)good,i,1800000001u)==NOTICE_UNAVAILABLE);
    puts("notice format checks passed");return 0;
}
