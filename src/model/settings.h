#ifndef CORDLESS_MODEL_SETTINGS_H
#define CORDLESS_MODEL_SETTINGS_H
#include <stdint.h>
#include "model/i18n.h"
#include <psp2/rtc.h>

// App-local settings, saved to ux0:data/discord/settings/settings.bin.
typedef struct {
    int  theme;        // 0 dark, 1 light
    int  accent;       // accent preset index
    int  font_size;    // 0 small, 1 medium, 2 large
    int  density;      // 0 cozy, 1 compact
    int  clock_24h;    // 0 = 12-hour, 1 = 24-hour
    int  open_last;    // 0 open Home, 1 open last channel
    int  low_battery;  // 1 idle frame-skip, 0 always 60fps
    int language; // 0 Portuguese (Brazil), 1 English
    int mic_gain, output_gain;
    uint64_t lock_salt;
    unsigned char lock_hash[32];
    int mute_message_sounds; // 0=play, 1=silent (calls unaffected)
    int mic_source; // 0 automatic, 1 built-in, 2 wired headset
    int audio_prefs_version;
    int noise_reduction, push_to_talk, mic_sensitivity, perf_overlay;
    int echo_cancel;
    int camera_mirror,camera_device;
} app_settings;

extern app_settings g_settings;
#define TR(en,pt) vd_translate(g_settings.language,(en),(pt))

// Load from disk (or defaults), then apply theme + font.
void settings_load(void);
// Persist g_settings to disk.
void settings_save(void);
int settings_apply_mic_source(void);
int settings_locked(void);
int settings_check_password(const char *password);
void settings_set_password(const char *password);
int settings_utc_tick(const char *iso, SceRtcTick *out);
int settings_local_iso(const char *iso, SceDateTime *out);
int settings_local_unix(long long seconds, SceDateTime *out);

#endif  // CORDLESS_MODEL_SETTINGS_H
