#include <assert.h>
#include "media/download_policy.h"
int main(void){
    char s[144];
    download_safe_name("../../ux0:app\\test.txt",s,sizeof s);
    assert(!strpbrk(s,"/\\:")&&s[0]!='.');
    download_safe_name("photo.png",s,sizeof s);assert(!strcmp(s,"photo.png"));
    download_safe_name("",s,sizeof s);assert(!strcmp(s,"attachment"));
    assert(download_url_ok("https://cdn.discordapp.com/attachments/123/456/a.png?ex=1"));
    assert(!download_url_ok("https://cdn.discordapp.com.evil/attachments/x"));
    assert(!download_url_ok("https://cdn.discordapp.com/attachments/x\r\nHost:x"));
    assert(!download_url_ok("http://cdn.discordapp.com/attachments/x"));
    assert(download_id("123456789012345678")&&!download_id("../foo"));
    return 0;
}
