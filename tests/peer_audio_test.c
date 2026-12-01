#include <assert.h>
#include "voice/peer_audio.h"
int main(void){
    voice_peer_audio a[VOICE_PEER_AUDIO_MAX]={0},b[VOICE_PEER_AUDIO_MAX]={0},snap[VOICE_PEER_AUDIO_MAX]={0};
    const char *u="11111111111111111",*v="22222222222222222",*w="33333333333333333";
    peer_audio_set_volume(a,u,135);
    assert(peer_audio_toggle(a,u)==1&&peer_audio_effective(a,u)==0&&peer_audio_volume(a,u)==135);
    assert(peer_audio_effective(a,v)==100);
    assert(peer_audio_toggle(a,v)==1&&peer_audio_effective(a,v)==0&&peer_audio_effective(a,w)==100);
    unsigned n=peer_audio_snapshot(a,snap,VOICE_PEER_AUDIO_MAX);assert(n==2&&peer_audio_restore(b,snap,n));
    assert(peer_audio_effective(b,u)==0&&peer_audio_effective(b,v)==0&&peer_audio_effective(b,w)==100);
    assert(peer_audio_toggle(b,u)==0&&peer_audio_effective(b,u)==135&&peer_audio_effective(b,v)==0);
    peer_audio_set_volume(b,v,70);assert(peer_audio_effective(b,v)==0);
    assert(peer_audio_toggle(b,v)==0&&peer_audio_effective(b,v)==70);
    assert(peer_audio_toggle(b,"bad")==-1);snap[0].muted=2;assert(!peer_audio_restore(b,snap,n)&&peer_audio_effective(b,u)==135);
    return 0;
}
