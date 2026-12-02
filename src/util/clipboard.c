#include "util/clipboard.h"

#include <psp2/sysmodule.h>
#include <string.h>

// vitasdk ships no SceClipboard header, so declare the ABI here. Text is UTF-16LE.
typedef uint16_t cl_wchar16;
static cl_wchar16 local_clip[4096];
extern int sceClipboardSetText(const cl_wchar16 *text);

// UTF-8 -> UTF-16 (with surrogate pairs for astral chars, e.g. emoji).
static int utf8_to_utf16(const char *s, cl_wchar16 *out, int cap)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < cap - 2) {
        unsigned cp; int len;
        unsigned char c = *p;
        if (c < 0x80)            { cp = c;        len = 1; }
        else if ((c >> 5) == 6)  { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
        else { p++; continue; }
        int ok = 1;
        for (int i = 1; i < len; i++) {
            if ((p[i] & 0xC0) != 0x80) { ok = 0; break; }
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        if (!ok) { p++; continue; }
        p += len;
        if ((len==2&&cp<0x80)||(len==3&&cp<0x800)||(len==4&&cp<0x10000)||cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF))cp=0xFFFD;
        if (cp <= 0xFFFF) {
            out[n++] = (cl_wchar16)cp;
        } else {
            cp -= 0x10000;
            out[n++] = (cl_wchar16)(0xD800 | (cp >> 10));
            out[n++] = (cl_wchar16)(0xDC00 | (cp & 0x3FF));
        }
    }
    out[n] = 0;
    return n;
}

int clipboard_set_utf8(const char *utf8)
{
    if (!utf8) return -1;
    clipboard_clear_local();
    if(!utf8_to_utf16(utf8,local_clip,(int)(sizeof local_clip/sizeof local_clip[0])))return -1;
    sceSysmoduleLoadModule(SCE_SYSMODULE_CLIPBOARD);
    (void)sceClipboardSetText(local_clip);
    return 0;
}


void clipboard_clear_local(void){volatile uint16_t *p=local_clip;for(size_t i=0;i<sizeof local_clip/sizeof local_clip[0];i++)p[i]=0;}
int clipboard_has_local(void){return local_clip[0]!=0;}
int clipboard_insert_local(uint16_t *text,int len,int caret,int limit,int *new_caret){
    if(!text||!new_caret||len<0||limit<0||len>limit||caret<0||caret>len)return -1;
    if(caret>0&&caret<len&&text[caret]>=0xDC00&&text[caret]<=0xDFFF&&text[caret-1]>=0xD800&&text[caret-1]<=0xDBFF)caret--;
    if(!local_clip[0])return 0;
    int n=0;while(n<limit-len&&local_clip[n])n++;
    if(n>0&&local_clip[n-1]>=0xD800&&local_clip[n-1]<=0xDBFF)n--;
    if(!n)return -2;
    memmove(text+caret+n,text+caret,(size_t)(len-caret+1)*sizeof *text);
    memcpy(text+caret,local_clip,(size_t)n*sizeof *text);*new_caret=caret+n;return n;
}
