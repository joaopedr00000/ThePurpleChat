#ifndef CORDLESS_VOICE_VOICE_H
#define CORDLESS_VOICE_VOICE_H

typedef struct {char id[24];char channel[24];int streaming;int video;int muted;int deafened;} voice_peer;
void voice_peer_update(const char *id,const char *channel,int streaming,int video,int muted,int deafened);
int voice_peers(const char *channel,voice_peer *out,int max);
int voice_peer_speaking(const char *id);
#include "voice/peer_audio.h"
int voice_peer_volume(const char *id);
int voice_peer_is_muted(const char *id);
int voice_peer_toggle_mute(const char *id);
unsigned voice_peer_audio_snapshot(voice_peer_audio *out,unsigned cap);
int voice_peer_audio_restore(const voice_peer_audio *in,unsigned count);
void voice_peer_set_volume(const char *id,int gain);
int voice_ssrc_volume(unsigned ssrc);
int voice_ping_ms(void);
void voice_incoming_update(const char *channel,int ringing);
void voice_call_ring_update(const char *channel,int ringing,int ended);
int voice_incoming(char *channel);
int voice_outgoing_waiting(void);
int voice_accept(const char *channel,const char *token,const char *ca);

// Discord voice client: join handshake (main-gateway op4 -> VOICE_SERVER_UPDATE
// -> voice-gateway v8), UDP IP discovery, and the Opus + AEAD audio path.

// Build gate for voice join; 0 makes voice_join() refuse.
#ifndef VOICE_JOIN_ENABLE
#define VOICE_JOIN_ENABLE 0
#endif

// Returns 0 if the join request was accepted (the handshake then runs async).
int  voice_join(const char *guild_id, const char *channel_id,
                const char *token, const char *cacert_path);
void voice_leave(void);
int voice_join_private(const char *channel_id,const char *token,const char *cacert_path);
int voice_media_ready(void);
int voice_e2ee_state(void); /* 0 inactive, 1 negotiating, 2 authenticated keys, 3 unavailable */
void voice_set_muted(int muted);
void voice_set_deafened(int deafened);
int voice_deafened(void);
void voice_on_state(const char *channel_id,const char *session_id,const char *user_id);

// voice_active() is true from join until disconnect; voice_connected() once the
// session description arrives.
int         voice_active(void);
int voice_session_running(void);
int voice_clock_started(void);
int voice_clock_global(void);
void voice_call_origin(const char *cid,const char *mid,int ended);
unsigned voice_elapsed_seconds(void);
int         voice_connected(void);
const char *voice_guild_id(void);
const char *voice_channel_id(void);  // channel we're joining/in ("" if none)
const char *voice_status(void);  // short status text for the UI

// Called by the main gateway worker with the voice server assignment
// (VOICE_SERVER_UPDATE token+endpoint, VOICE_STATE_UPDATE session_id).
void voice_on_server(const char *token, const char *endpoint,
                     const char *session_id, const char *guild_id,
                     const char *channel_id);

#endif  // CORDLESS_VOICE_VOICE_H
