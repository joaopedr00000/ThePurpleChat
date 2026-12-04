#include "model/settings.h"
#include "ui/theme.h"
#include "console.h"

#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <mbedtls/sha256.h>

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/audioin.h>
// Older VitaSDK headers omit this firmware export (SceAudioIn NID A0EB852F).
extern int sceAudioInSelectInput(int mode);

#define DATA_DIR      "ux0:data/discord/settings"
#define SETTINGS_PATH DATA_DIR "/settings.bin"
#define SETTINGS_MAGIC 0x434C5331u  // 'CLS1'

app_settings g_settings;

static void defaults(void)
{
    memset(&g_settings, 0, sizeof g_settings);
    g_settings.theme       = 0;  // dark
    g_settings.accent      = 0;  // blurple
    g_settings.font_size   = 2;  // large, Vita accessibility default
    g_settings.density     = 0;  // cozy
    g_settings.clock_24h   = 0;  // 12-hour
    g_settings.open_last   = 0;  // Home
    g_settings.mic_gain = 100;
    g_settings.output_gain = 100;
    g_settings.audio_prefs_version=1;
    g_settings.mic_sensitivity=50;
    g_settings.camera_mirror=1;g_settings.camera_device=0;
    g_settings.low_battery = 0;  // full frame rate by default; economy remains opt-in
}

void settings_load(void)
{
    defaults();
    SceUID fd = sceIoOpen(SETTINGS_PATH, SCE_O_RDONLY, 0);
    if (fd >= 0) {
        unsigned magic = 0;
        app_settings s = g_settings;
        int m = sceIoRead(fd, &magic, sizeof magic);
        int r = sceIoRead(fd, &s, sizeof s);
        sceIoClose(fd);
        if (m == (int)sizeof magic && magic == SETTINGS_MAGIC && (r == (int)sizeof s || r == (int)offsetof(app_settings,camera_mirror) || r == (int)offsetof(app_settings,echo_cancel) || r == (int)offsetof(app_settings,noise_reduction) || r == (int)offsetof(app_settings,noise_reduction)+4 || r == (int)offsetof(app_settings,audio_prefs_version) || r == (int)offsetof(app_settings,mute_message_sounds) || r == 8*(int)sizeof(int) || r == 7*(int)sizeof(int)))
            g_settings = s;
    }
    if(g_settings.audio_prefs_version!=1){g_settings.mic_source=0;g_settings.audio_prefs_version=1;}
    g_settings.camera_mirror=!!g_settings.camera_mirror;g_settings.camera_device=!!g_settings.camera_device;
    if(g_settings.mic_source<0||g_settings.mic_source>2)g_settings.mic_source=0;
    g_settings.mute_message_sounds=!!g_settings.mute_message_sounds;
    g_settings.echo_cancel=!!g_settings.echo_cancel;g_settings.noise_reduction=!!g_settings.noise_reduction;g_settings.push_to_talk=!!g_settings.push_to_talk;g_settings.perf_overlay=!!g_settings.perf_overlay;
    if(g_settings.mic_sensitivity<0||g_settings.mic_sensitivity>100)g_settings.mic_sensitivity=50;
    if(g_settings.language<0 || g_settings.language>=VD_LANG_COUNT)g_settings.language=0;
    if(g_settings.mic_gain<0||g_settings.mic_gain>200)g_settings.mic_gain=100;
    if(g_settings.output_gain<0||g_settings.output_gain>200)g_settings.output_gain=100;
    if(g_settings.font_size<0||g_settings.font_size>2)g_settings.font_size=2;
    #ifndef TPC_BG_LAB4
    theme_apply_all();
    #endif
}

int settings_apply_mic_source(void){
    int v=g_settings.mic_source;
    if(!v)return 0;
    return sceAudioInSelectInput(v==1?0:1);
}

void settings_save(void)
{
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(DATA_DIR, 0777);
    SceUID fd = sceIoOpen(SETTINGS_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) { console_logf("[settings] save open failed 0x%08x", (unsigned)fd); return; }
    unsigned magic = SETTINGS_MAGIC;
    sceIoWrite(fd, &magic, sizeof magic);
    sceIoWrite(fd, &g_settings, sizeof g_settings);
    sceIoSyncByFd(fd, 0);
    sceIoClose(fd);
    sceIoSync("ux0:", 0);
}

static void password_hash(const char *password,uint64_t salt,unsigned char out[32]){
    unsigned char buf[264]={0};size_t n=strlen(password);if(n>255)n=255;
    memcpy(buf,&salt,8);memcpy(buf+8,password,n);mbedtls_sha256(buf,8+n,out,0);
    for(int i=0;i<20000;i++){memcpy(buf,out,32);memcpy(buf+32,&salt,8);mbedtls_sha256(buf,40,out,0);}
    volatile unsigned char *v=buf;for(size_t i=0;i<sizeof buf;i++)v[i]=0;
}
int settings_locked(void){return g_settings.lock_salt!=0;}
int settings_check_password(const char *password){
    if(!settings_locked())return 1;unsigned char h[32];password_hash(password,g_settings.lock_salt,h);
    unsigned diff=0;for(int i=0;i<32;i++)diff|=h[i]^g_settings.lock_hash[i];return diff==0;
}
void settings_set_password(const char *password){
    if(!password||!password[0]){g_settings.lock_salt=0;memset(g_settings.lock_hash,0,32);}
    else{SceRtcTick tick={0};sceRtcGetCurrentTick(&tick);g_settings.lock_salt=tick.tick?tick.tick:1;password_hash(password,g_settings.lock_salt,g_settings.lock_hash);}
    settings_save();
}
static int local_tick(SceRtcTick *utc,SceDateTime *out){
    SceRtcTick local;if(sceRtcConvertUtcToLocalTime(utc,&local)<0)return 0;return sceRtcSetTick(out,&local)>=0;
}
int settings_local_unix(long long seconds,SceDateTime *out){
    SceDateTime base={0};base.year=1970;base.month=1;base.day=1;SceRtcTick t;
    if(seconds<0||seconds>253402300799LL||sceRtcGetTick(&base,&t)<0)return 0;
    t.tick+=(uint64_t)seconds*1000000ULL;return local_tick(&t,out);
}
int settings_utc_tick(const char *iso,SceRtcTick *out){
    int y,m,d,h,mi,s=0,n=0;SceDateTime dt={0};SceRtcTick t;
    if(!iso||sscanf(iso,"%d-%d-%dT%d:%d:%d%n",&y,&m,&d,&h,&mi,&s,&n)!=6)return 0;
    if(y<1970||y>9999||m<1||m>12||d<1||d>31||h<0||h>23||mi<0||mi>59||s<0||s>59)return 0;
    dt.year=y;dt.month=m;dt.day=d;dt.hour=h;dt.minute=mi;dt.second=s;
    if(sceRtcGetTick(&dt,&t)<0)return 0;
    const char *q=iso+n;if(*q=='.'){q++;while(*q>='0'&&*q<='9')q++;}
    if(*q=='+'||*q=='-'){int oh=0,om=0;if(sscanf(q+1,"%2d:%2d",&oh,&om)==2&&oh<=23&&om<=59){
        uint64_t offset=(uint64_t)(oh*60+om)*60000000ULL;if(*q=='+')t.tick-=offset;else t.tick+=offset;}}
    *out=t;return 1;
}

int settings_local_iso(const char *iso,SceDateTime *out){SceRtcTick t;return settings_utc_tick(iso,&t)&&local_tick(&t,out);}
