#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/test.c" <<'EOF'
#include "log_format.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static char b[512];
static void fmt(const char*f,...){va_list ap;va_start(ap,f);log_format(b,sizeof b,f,ap);va_end(ap);}
int main(void){
    fmt("[net] HTTP=%ld bytes=%d",401L,42);assert(!strcmp(b,"[net] HTTP=401 bytes=42"));
    fmt("[private] %s %d","secret-token",42);assert(!strstr(b,"secret-token")&&strstr(b,"omitted"));
    fmt("[private] %.8s","password");assert(!strstr(b,"password"));
    fmt("[private] %.*s",3,"secret");assert(!strstr(b,"secret"));
    fmt("[private] %p",(void*)0x1234);assert(!strstr(b,"0x1234"));
    fmt("[private] %c",'Z');assert(!strchr(b,'Z'));
    int n=7;fmt("blocked %n",&n);assert(n==7);
    fmt("safe %% %02X",15);assert(!strcmp(b,"safe % 0F"));
    fmt("bad\nline");assert(!strchr(b,'\n'));
    fmt("invalid %");assert(strstr(b,"omitted"));
    puts("diagnostic format privacy tests passed");
}
EOF
cc -std=c11 -Wall -Wextra -Werror -Isrc src/log_format.c "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
