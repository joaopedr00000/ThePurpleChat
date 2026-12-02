#include <assert.h>
#include <stdint.h>
#include "util/clipboard.h"
int sceClipboardSetText(const uint16_t *p){(void)p;return -1;}
int main(void){
 uint16_t t[16]={'a','b',0};int at=0;
 assert(!clipboard_has_local()&&clipboard_insert_local(t,2,1,15,&at)==0);
 assert(clipboard_set_utf8("X\xF0\x9F\x98\x80")==0);
 assert(clipboard_insert_local(t,2,1,15,&at)==3&&at==4&&t[0]=='a'&&t[1]=='X'&&t[2]==0xD83D&&t[3]==0xDE00&&t[4]=='b'&&t[5]==0);
 assert(clipboard_insert_local(t,5,3,6,&at)==1&&at==3&&t[2]=='X'&&t[3]==0xD83D&&t[4]==0xDE00);
 assert(clipboard_insert_local(t,6,0,6,&at)==-2);
 clipboard_clear_local();assert(!clipboard_has_local());
 assert(clipboard_set_utf8("\xF0\x9F\x98\x80")==0);
 assert(clipboard_insert_local(t,6,0,7,&at)==-2);
 return 0;
}
