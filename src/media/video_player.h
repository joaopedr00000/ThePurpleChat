#ifndef CORDLESS_MEDIA_VIDEO_PLAYER_H
#define CORDLESS_MEDIA_VIDEO_PLAYER_H

// Fetch, demux, and play an H.264 MP4 fullscreen via sceAvcdec. Blocking; returns
// on a tap, end of stream, or error. Hardware-only (no HW video decode in Vita3K).
void video_play(const char *url, const char *cacert_path);
/* 1: save requested, 0: closed, negative: playback error. */
int video_play_attachment(const char *url,const char *ca,int can_download);

#endif  // CORDLESS_MEDIA_VIDEO_PLAYER_H
