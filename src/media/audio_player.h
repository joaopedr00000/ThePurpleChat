#ifndef VD_AUDIO_PLAYER_H
#define VD_AUDIO_PLAYER_H
#include <stddef.h>
// UI thread only. Playback/download happen on a worker.
int audio_player_open(const char *url,const char *name,const char *ca);
int audio_player_visible(void);
void audio_player_close(void);
void audio_player_input(unsigned pressed);
void audio_player_touch(int x,int y,int tap);
void audio_player_draw(void);
#endif
