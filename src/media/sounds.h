#ifndef DISCORD_SOUNDS_H
#define DISCORD_SOUNDS_H
typedef enum { SOUND_MUTE, SOUND_UNMUTE, SOUND_MESSAGE, SOUND_JOIN, SOUND_LEAVE, SOUND_RING, SOUND_RINGBACK, SOUND_COUNT } sound_event;
void sounds_init(void);
void sounds_play(sound_event event);
void sounds_ring(int active);
void sounds_ringback(int active);
#endif
