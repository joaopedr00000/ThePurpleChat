#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/include/psp2/kernel" "$tmp/include/psp2/io" "$tmp/work"
for header in vita2d.h psp2/kernel/processmgr.h psp2/kernel/threadmgr.h psp2/io/fcntl.h psp2/io/stat.h psp2/io/dirent.h; do
  printf '#include "vita_mock.h"\n' > "$tmp/include/$header"
done
cp tests/vita_log_mock.h "$tmp/include/vita_mock.h"
cat > "$tmp/test.c" <<'EOF'
#include <assert.h>
#include "console.c"
static void contains(const char *path,const char *wanted){
    char b[4096];FILE *f=fopen(path,"rb");assert(f);size_t n=fread(b,1,sizeof b-1,f);fclose(f);b[n]=0;assert(strstr(b,wanted));
}
int main(int argc,char **argv){
    assert(argc==2);int second=atoi(argv[1]);
    console_init(NULL);
    assert(console_writer_error()==-456);
    assert(console_io_error()==0);
    assert(console_written_bytes()>0);
    char name[96],report1[96],report2[96],path[160];
    console_current_name(name,sizeof name);
    assert(strstr(name,second?"-01.txt":"-00.txt"));
    assert(access(EXPORT_PATH,F_OK)!=0);
    contains(LOG_PATH,"TPC-DIAGNOSTICS-3");
    console_logf("[voice] session-test=%d",second);
    console_logf("[secret] token=%s","not-for-export");
    console_pump();
    snprintf(path,sizeof path,LOG_DIR "%s",name);
    contains(path,"[voice] session-test=");
    contains(LOG_PATH,"[voice] session-test=");
    mock_write_fail=1;console_logf("[voice] write-retry=%d",7);
    mock_tick+=100001;console_pump();assert(console_io_error()==-123);
    assert(console_request_export());assert(console_request_status()==-1);assert(access(EXPORT_PATH,F_OK)!=0);
    mock_write_fail=0;mock_tick+=100001;console_pump();assert(console_io_error()==0);
    assert(console_request_export());assert(console_request_status()==2);
    console_export_name(report1,sizeof report1);assert(report1[0]);contains(EXPORT_PATH,"write-retry=7");
    console_logf("[voice] another=%d",9);
    assert(console_request_export());assert(console_request_status()==2);
    console_export_name(report2,sizeof report2);assert(strcmp(report1,report2));
    snprintf(path,sizeof path,LOG_DIR "%s",report2);contains(path,"another=9");
    if(second){assert(console_request_clear());assert(console_request_status()==2);assert(access(path,F_OK)!=0);assert(access(EXPORT_PATH,F_OK)!=0);contains(LOG_PATH,"TPC-DIAGNOSTICS-3");}
    puts("log writer: fresh boot, fallback, injected write failure, new export, clear OK");
    return 0;
}
EOF
cc -std=gnu11 -Wall -Wextra -I"$tmp/include" -I"$root/src" -DAPP_VERSION='"01.22"' -DAPP_REVISION='"hosttest"' "$tmp/test.c" "$root/src/log_format.c" -o "$tmp/test"
cd "$tmp/work"
"$tmp/test" 0
"$tmp/test" 1
