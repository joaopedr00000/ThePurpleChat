#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/test.c" <<'EOF'
#include "model/i18n.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void){
    const int expanded[]={2,3,4,5,6,15,16,17,18};
    const char *keys[]={"Incoming call","Personal vault (optional)","Password","Direct messages","UI scale","Options","Leave call","Discord - Unlock Password"};
    assert(!strcmp(vd_translate(0,"Discord - Unlock Password","Discord - Senha de desbloqueio"),"Discord - Senha de desbloqueio"));
    assert(!strcmp(vd_translate(0,"Password","Senha"),"Senha"));
    assert(!strcmp(vd_translate(1,"Password","Senha"),"Password"));
    for(unsigned i=0;i<sizeof expanded/sizeof expanded[0];i++){
        for(unsigned k=0;k<sizeof keys/sizeof keys[0];k++){
            const char *s=vd_translate(expanded[i],keys[k],"PT");
            assert(s&&*s);
            assert(!strstr(s,"VitaDiscord"));
            /* Some borrowed words (e.g. Password in Italian) are legitimate. */
        }
        assert(strcmp(vd_translate(expanded[i],"Incoming call","PT"),"Incoming call"));
        char buffer[512];
        int n=snprintf(buffer,sizeof buffer,vd_translate(expanded[i],"L/R: adjust participant volume (%d%%)","PT"),75);
        assert(n>0&&n<(int)sizeof buffer&&strstr(buffer,"75%"));
    }
    for(int i=0;i<VD_LANG_COUNT;i++)assert(vd_lang_name(i)&&*vd_lang_name(i));
    assert(!strcmp(vd_translate(2,"Untranslated test key","PT"),"Untranslated test key"));
    assert(!strcmp(vd_translate(-1,"Password","Senha"),"Password"));
    puts("i18n host checks passed");
}
EOF
cc -std=c99 -Wall -Wextra -Isrc src/model/i18n.c "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
