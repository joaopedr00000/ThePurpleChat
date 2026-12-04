#include "ui/phosphor.h"
#include "ui/browser.h"
#include "ui/fluxer_call_grid.h"
#include "ui/fluxer_call_style.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include "ui/ime.h"
#include "ui/inlinekbd.h"
#include "util/clipboard.h"
#include "ui/photo.h"
#include "ui/camera.h"
#include "ui/imagecache.h"
#include "auth/tokenstore.h"
#include "auth/privatefile.h"
#include <mbedtls/platform_util.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include "media/video_player.h"
#include "media/audio_player.h"
#include "media/record.h"
#include "media/download_policy.h"
#include "model/store.h"
#include "model/settings.h"
#include "party_lab/installer.h"
#include "api/discord.h"
#include "gateway/gateway.h"
#include "voice/voice.h"
#include "voice/voice_audio.h"
#include "console.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>  // strcasecmp
#include <math.h>

#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>
#include <psp2/io/fcntl.h>  // sceIoOpen

static long long now_ms(void)
{
    SceRtcTick t; sceRtcGetCurrentTick(&t);
    return (long long)(t.tick / 1000);
}

#define CL_VERSION "1.0.1 Beta 2"  // shown in Settings > About

#define RAIL_W     64
#define SIDE_X     RAIL_W
#define SIDE_W_LARGE 266
#define SIDE_W_NORMAL 230
#define SIDE_W     (g_settings.font_size == 2 ? SIDE_W_LARGE : SIDE_W_NORMAL)
#define MEMBER_W   192
#define TOPBAR_H   52
#define NAV_H      58
#define HOME_QUICK_H 130
#define LIST_TOP(home) (TOPBAR_H+8+((home)?HOME_QUICK_H:0))
#define SETTINGS_NAV_W 280
#define VOICE_BAR_H 52

static int sidebar_bottom(void)
{
    return SCREEN_H - NAV_H - (voice_active() ? VOICE_BAR_H : 0);
}

static char s_token[128];
static char s_cacert[256];
static char s_cur_guild_id[24];  // guild whose channel is open (empty = DM)
static int  s_member_w;  // member panel width this frame (0 = hidden)
static bool s_members_collapsed = true;
static int  s_memtoggle_r[4],s_notify_r[4];
static bool s_channels_collapsed;
static int  s_chtoggle_r[4],s_dm_profile_r[4],s_favorite_r[4];
static int s_inbox_mode,s_inbox_scroll,s_inbox_filter;
static char s_inbox_guild[24];
static store_notice s_preview;
static unsigned long long s_preview_until;
static void preview_pump(void);
#define MAX_FAV 128
static char s_fav_ids[MAX_FAV][24],s_fav_user[24];static int s_fav_n;
static void favorites_toggle(const char *cid);
static bool favorite_has(const char *id);
static void favorites_load(void);
static void inbox_open(int mode);
static void inbox_input(unsigned pressed);
static void inbox_touch(int x,int y,int dy,bool tap);
static void draw_inbox(void);
static void draw_notification_panel(void);
static void notification_input(unsigned p);
static void notification_touch(int x,int y,int dy,bool tap);
static void notification_reset(void);
static int  g_msg_x = SIDE_X + SIDE_W_LARGE;  // default until settings are loaded
static int  s_member_scroll;
static int  s_member_max;

#ifdef GUILD_TEST
static int  s_guild = 0;
#else
static int  s_guild = -1;  // -1 = Home/DMs, else guild index
#endif
static int  s_chan_sel = 0;
static bool s_restored;  // one-shot: restored the last-open view after READY
static int  s_side_scroll = 0;
static int  s_side_max = 0;

// Per-account local folder overrides and fold state. No server-side writes.
#define FOLD_CAP 512
typedef struct {unsigned magic;int nc,nf,no;char cats[FOLD_CAP][24],opened[MAX_GUILDS][32];guild_folder_entry overrides[MAX_GUILDS];} folder_prefs;
static folder_prefs fp;
static char fp_uid[24];
static unsigned s_cat_foldgen;
static void folder_path(char *p,size_t n){snprintf(p,n,"ux0:data/discord/account/folders/%s.bin",fp_uid);}
static void folder_load(void){
    char uid[24];snprintf(uid,sizeof uid,"%s",store_me_id());
    if(!uid[0]||strspn(uid,"0123456789")!=strlen(uid)||!strcmp(uid,fp_uid))return;
    snprintf(fp_uid,sizeof fp_uid,"%s",uid);memset(&fp,0,sizeof fp);
    char path[128];folder_path(path,sizeof path);SceUID fd=sceIoOpen(path,SCE_O_RDONLY,0);
    if(fd>=0){int n=sceIoRead(fd,&fp,sizeof fp);sceIoClose(fd);if(n!=sizeof fp||fp.magic!=0x464f4c31||fp.nc<0||fp.nc>FOLD_CAP||fp.nf<0||fp.nf>MAX_GUILDS||fp.no<0||fp.no>MAX_GUILDS)memset(&fp,0,sizeof fp);}
    for(int i=0;i<fp.nc;i++)fp.cats[i][23]=0;
    for(int i=0;i<fp.nf;i++)fp.opened[i][31]=0;
    for(int i=0;i<fp.no;i++){fp.overrides[i].guild_id[23]=0;fp.overrides[i].folder_id[31]=0;fp.overrides[i].name[95]=0;}
    s_cat_foldgen++;
}
static void folder_save(void){
    if(!fp_uid[0])return;fp.magic=0x464f4c31;
    char path[128];folder_path(path,sizeof path);
    SceUID fd=sceIoOpen(path,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0600);
    if(fd>=0){sceIoWrite(fd,&fp,sizeof fp);sceIoClose(fd);}
}
static bool cat_collapsed(const char *id){for(int i=0;i<fp.nc;i++)if(!strcmp(fp.cats[i],id))return true;return false;}
static void toggle_cat(const char *id){
    if(!id||!*id)return;folder_load();s_cat_foldgen++;
    for(int i=0;i<fp.nc;i++)if(!strcmp(fp.cats[i],id)){memmove(fp.cats[i],fp.cats[i+1],(fp.nc-i-1)*sizeof fp.cats[0]);fp.nc--;folder_save();return;}
    if(fp.nc<FOLD_CAP){snprintf(fp.cats[fp.nc++],24,"%s",id);folder_save();}
}
static bool folder_open(const char *id){for(int i=0;i<fp.nf;i++)if(!strcmp(fp.opened[i],id))return true;return false;}
static void folder_toggle(const char *id){for(int i=0;i<fp.nf;i++)if(!strcmp(fp.opened[i],id)){memmove(fp.opened[i],fp.opened[i+1],(fp.nf-i-1)*sizeof fp.opened[0]);fp.nf--;folder_save();return;}if(fp.nf<MAX_GUILDS){snprintf(fp.opened[fp.nf++],32,"%s",id);folder_save();}}
static const guild_folder_entry *effective_folder(const char *gid){
    for(int i=0;i<fp.no;i++)if(!strcmp(fp.overrides[i].guild_id,gid))return &fp.overrides[i];
    return store_guild_folder(gid);
}
static void folder_override(const char *gid,const char *fid,const char *name,unsigned color){
    int i=0;for(;i<fp.no;i++)if(!strcmp(fp.overrides[i].guild_id,gid))break;
    if(i==fp.no){if(fp.no>=MAX_GUILDS)return;fp.no++;}
    guild_folder_entry *e=&fp.overrides[i];memset(e,0,sizeof *e);
    snprintf(e->guild_id,24,"%s",gid);snprintf(e->folder_id,32,"%s",fid);snprintf(e->name,96,"%s",name);e->color=color;
}
static int s_rail_scroll;
#define RAIL_G0 106
#define RAIL_PITCH 61
typedef struct {int gi,folder;} rail_item;
typedef struct {char id[32],name[96];unsigned color;int n,gi[MAX_GUILDS];} rail_folder;
static rail_item rail_items[2*MAX_GUILDS];static int rail_n;
static rail_folder rail_folders[MAX_GUILDS];static int rail_fn;
static int s_rail_order[MAX_GUILDS],s_rail_order_n;
static int rail_max_scroll(int gcount){(void)gcount;int content=(rail_n+1)*RAIL_PITCH;int avail=SCREEN_H-RAIL_G0-112;return content>avail?content-avail:0;}
static void rail_compute_order(guild *gs,int gcount){
    folder_load();if(gcount>MAX_GUILDS)gcount=MAX_GUILDS;
    bool used[MAX_GUILDS]={0};int n=0;
    store_lock();
    for(int k=0;k<store_guild_order_count()&&n<gcount;k++){const char *id=store_guild_order_id(k);if(!id)continue;for(int i=0;i<gcount;i++)if(!used[i]&&!strcmp(gs[i].id,id)){s_rail_order[n++]=i;used[i]=true;break;}}
    for(int i=0;i<gcount;i++)if(!used[i])s_rail_order[n++]=i;
    s_rail_order_n=n;rail_n=rail_fn=0;
    int membership[MAX_GUILDS];
    for(int k=0;k<n;k++){int gi=s_rail_order[k];const guild_folder_entry *e=effective_folder(gs[gi].id);membership[k]=-1;if(!e||!e->folder_id[0])continue;
        int f=0;for(;f<rail_fn;f++)if(!strcmp(rail_folders[f].id,e->folder_id))break;
        if(f==rail_fn){rail_folder *rf=&rail_folders[rail_fn++];memset(rf,0,sizeof *rf);snprintf(rf->id,32,"%s",e->folder_id);snprintf(rf->name,96,"%s",e->name);rf->color=e->color;}
        rail_folders[f].gi[rail_folders[f].n++]=gi;membership[k]=f;
    }
    store_unlock();
    bool emitted[MAX_GUILDS]={0};
    for(int k=0;k<n;k++){int f=membership[k];if(f<0){rail_items[rail_n++]=(rail_item){s_rail_order[k],-1};continue;}if(emitted[f])continue;emitted[f]=true;rail_items[rail_n++]=(rail_item){-1,f};if(folder_open(rail_folders[f].id))for(int j=0;j<rail_folders[f].n;j++)rail_items[rail_n++]=(rail_item){rail_folders[f].gi[j],f};}
}
static void folder_edit_local(int mode);
static int s_addsrv_y0 = -1, s_addsrv_y1 = -1;
static bool s_discover_open;
static int s_discover_scroll,s_discover_n,s_discover_sel,s_discover_http;
static volatile int s_discover_busy;
static char s_discover_query[100];
#define DISC_MAX 12
static discord_discovery_guild s_discover[DISC_MAX];
static void discover_start(const char *query);
static void discover_touch(int x,int y,int dy,bool tap);
static void discover_draw(void);
static void open_personal_note(void);
static int  s_msg_scroll = 0;
static bool s_want_bottom = true;
static bool s_pending_open = true;  // open the default item on view entry
static int  s_prev_max = 0;  // last frame's max scroll (live-follow)

static char s_unread_boundary[24];  // last-read message id, captured at open
static bool s_want_unread;  // pending: focus the unread boundary once loaded
static bool s_jump_show;
static int  s_jump_r[3];  // hit circle: cx, cy, r

// snowflake (message-id) ordering: longer string = larger, else lexicographic
static bool snowflake_gt(const char *a, const char *b)
{
    if (!a || !a[0]) return false;
    if (!b || !b[0]) return true;
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) return la > lb;
    return strcmp(a, b) > 0;
}

static bool s_fetch_running,s_fetch_pending;
static unsigned s_fetch_generation;
static char s_fetch_cid[24];
#define RECENT_CACHE_SLOTS 3
#define RECENT_CACHE_COUNT 16
static struct {char cid[24];unsigned use;int n;message *msgs;} s_recent[RECENT_CACHE_SLOTS];
static unsigned s_recent_clock;
static char s_open_gid[24];
// the view actually open; can differ from the sidebar selection
static channel s_open_ch;
static bool    s_have_open;
static int     s_back_r[4];
static char   s_fetch_around[24];  // load window centered here (last-read), if set
static char   s_ack_newest[24];  // channel's true newest id, to persist read state
static volatile int s_fetch_http;

static volatile bool s_loading_older;
static volatile bool s_history_done;  // reached the start of the channel
static char s_older_cid[24];
static unsigned s_older_generation;
static int s_call_x0=-1,s_call_x1=-1;
static char s_restore_anchor[24];  // keep this msg id at the top after prepend

typedef struct { int y0, y1; char id[24]; bool own; bool has_spoiler;
                 int av_cy;  // avatar center y (-1 if grouped/none)
                 char author_id[24]; char author[80]; char avatar[40]; } msg_hit;

typedef struct { char mid[24]; int aid, x0, y0, x1, y1; } poll_hit;
static poll_hit s_phit[24];
static int      s_nphit;

typedef struct { char mid[24]; char emoji[80]; bool me; int x0, y0, x1, y1; } react_hit;
static react_hit s_rhit[40];
static int       s_nrhit;

typedef struct { char url[600]; int x0, y0, x1, y1; } img_hit;
static img_hit  s_imghit[24];
static struct {char url[600],name[96];int x0,y0,x1,y1;} s_audiohit[16];
static int s_naudiohit;
static int      s_nimghit;
static bool     s_lightbox_open;
static float s_lightbox_zoom=1.0f;
static char     s_lightbox_url[768];
static char s_lightbox_cid[24],s_lightbox_mid[24],s_lightbox_aid[24];
static struct {char cid[24],mid[24];message_attachment a;int x0,y0,x1,y1;} s_attachment_hit[24];
static int s_nattachment_hit;

// copy src to dst, scaling the width=/height= params so the larger side is d
// while keeping the aspect ratio; URLs without those params copy unchanged
static void make_view_url(const char *src, char *dst, size_t dstsz, int d)
{
    int w = 0, h = 0; const char *q;
    if ((q = strstr(src, "width=")))  { q += 6; while (*q >= '0' && *q <= '9') w = w * 10 + (*q++ - '0'); }
    if ((q = strstr(src, "height="))) { q += 7; while (*q >= '0' && *q <= '9') h = h * 10 + (*q++ - '0'); }
    int nw = d, nh = d;
    if (w > 0 && h > 0) {
        if (w >= h) { nw = d; nh = (int)((long long)h * d / w); }
        else        { nh = d; nw = (int)((long long)w * d / h); }
        if (nw < 1) nw = 1; if (nh < 1) nh = 1;
    }
    size_t o = 0;
    const char *p = src;
    while (*p && o + 1 < dstsz) {
        int kl = !strncmp(p, "width=", 6) ? 6 : (!strncmp(p, "height=", 7) ? 7 : 0);
        if (kl) {
            for (int k = 0; k < kl && o + 1 < dstsz; k++) dst[o++] = *p++;
            while (*p >= '0' && *p <= '9') p++;
            char num[12]; int nn = snprintf(num, sizeof(num), "%d", kl == 6 ? nw : nh);
            for (int k = 0; k < nn && o + 1 < dstsz; k++) dst[o++] = num[k];
        } else {
            dst[o++] = *p++;
        }
    }
    dst[o] = '\0';
}

// message ids whose ||spoilers|| the user tapped to reveal (ring buffer)
static char s_spoil[32][24];
static int  s_spoil_n;
static bool spoiler_shown(const char *id)
{
    for (int i = 0; i < s_spoil_n; i++) if (strcmp(s_spoil[i], id) == 0) return true;
    return false;
}
static void spoiler_reveal(const char *id)
{
    if (spoiler_shown(id)) return;
    if (s_spoil_n < 32) { snprintf(s_spoil[s_spoil_n++], 24, "%s", id); return; }
    memmove(s_spoil[0], s_spoil[1], 24 * 31);
    snprintf(s_spoil[31], 24, "%s", id);
}
static msg_hit s_mhit[MAX_MESSAGES];
static int     s_nmhit;
typedef struct {int x0,y0,x1,y1,index;char mid[24];} bot_hit;
static bot_hit s_bot_hits[48];static int s_bot_hit_n;
static int s_bot_pane_top,s_bot_pane_bot;
typedef struct { int y0, y1; char cid[24], mid[24]; } reply_hit;
static reply_hit s_rephit[MAX_MESSAGES];
static int       s_nrephit;
typedef struct { int x0, y0, x1, y1; char code[40], guild_id[24]; int joined; } inv_hit;
static inv_hit s_invhit[16];
static int     s_ninvhit;
typedef struct { int x0, y0, x1, y1; char url[600]; } vid_hit;
static vid_hit s_vidhit[8];
static int     s_nvidhit;

static int  s_menu = 0;  // 0 closed, 1 action menu, 2 quick reactions, 3 emoji grid
static int  s_menu_sel = 0;
static bool s_emoji_compose;
static int s_picker_sel;
static int s_act_result=0,s_act_done=0;
static int  s_menu_x, s_menu_y;
static char s_act_msg[24];  // message id the menu acts on
static bool s_act_own;
static char s_reply_to[24];  // pending reply target (empty = none)
static int  s_menu_rx, s_menu_ry, s_menu_rw, s_menu_rh, s_menu_rowh, s_menu_rows;

static bool s_compose_active;
static int s_send_busy,s_send_done,s_send_result;
static char s_draft[8001],s_draft_cid[24],s_draft_uid[24],s_draft_reply[24];
static bool s_gain_dirty;
static char s_compose_cid[24];
static char s_compose_reply[24];  // reply target captured at open (empty = none)

static bool     s_prof_open;
static int      s_srvinfo_open;
static char     s_srvinfo_gid[24];
static int      s_srv_confirm_leave;  // Leave button armed for confirm
static int      s_srvbtn_invite[4], s_srvbtn_read[4], s_srvbtn_mute[4], s_srvbtn_leave[4];
static char     s_srv_act_gid[24], s_srv_act_cid[24];
static void open_serverinfo(const char *gid)
{
    snprintf(s_srvinfo_gid, sizeof(s_srvinfo_gid), "%s", gid ? gid : "");
    s_srv_confirm_leave = 0;
    s_srvinfo_open = 1;
}
static char     s_prof_id[24], s_prof_name[80], s_prof_avatar[40];
static char     s_prof_guild[24];
static char     s_prof_bio[256];
static unsigned s_prof_accent;  // 0 = none (use blurple)
static char     s_prof_banner[64];  // banner hash (empty = accent)
static char     s_prof_roles[8][40];
static unsigned s_prof_role_colors[8];  // ABGR, 0 = none
static int      s_prof_nroles;
static char     s_prof_mutuals[8][96];
static int      s_prof_nmut;
static int      s_prof_block_btn[4];
static int      s_prof_note_r[4];
static int      s_prof_kick_btn[4], s_prof_ban_btn[4], s_prof_timeout_btn[4];
static int      s_prof_mod_arm;  // armed mod action: 0 none,1 kick,2 ban,3 timeout
static char     s_mod_gid[24], s_mod_uid[24];
static int      s_mod_action;
static char     s_prof_role_ids[24][24];
static int      s_prof_n_role_ids;
static int      s_prof_rolesedit_r[4];
static int      s_prof_msg_btn[4];
static char     s_msg_uid[24], s_msg_name[80], s_msg_av[40];
static volatile int s_open_dm_pending;  // worker asks the UI thread to open a DM
static char     s_open_dm_id[24], s_open_dm_rid[24], s_open_dm_name[80], s_open_dm_av[40];
static int      s_rolepick_open, s_rolepick_scroll;
static char     s_rp_gid[24], s_rp_uid[24], s_rp_rid[24]; int s_rp_add;
static struct { int y0, y1; char rid[24]; int has; } s_rp_hit[64];
static int      s_n_rp_hit;
static volatile bool s_prof_loading;

static bool     s_settings_open;
static bool s_call_panel;
static bool s_call_screen_lock_req;
bool browser_wants_call_screen_lock(void){bool r=s_call_screen_lock_req;s_call_screen_lock_req=false;return r;}
static void call_screen_lock_request(void){if(voice_media_ready())s_call_screen_lock_req=true;}
static int s_call_sel,s_call_hang_armed,s_call_cols=4;
static char s_call_zoom[24],s_call_zoom_channel[24],s_call_tile_ids[12][24];
static void call_zoom_toggle(int i){if(i<0||i>=12||!s_call_tile_ids[i][0])return;if(!strcmp(s_call_zoom,s_call_tile_ids[i]))s_call_zoom[0]=0;else snprintf(s_call_zoom,sizeof s_call_zoom,"%s",s_call_tile_ids[i]);}
static bool s_call_controls,s_pad_options;
static int s_call_control,s_pad_option_sel;
static int s_call_control_rect[5][4],s_pad_option_rect[7][4];
static char s_last_rail_tap[24];static long long s_last_rail_at;
#define CALL_COMPACT_H 176
static int s_call_compact_rect[4],s_call_compact_buttons[4][4];
static int s_call_tiles[12][4],s_call_gains[12][4],s_call_mutes[12][4];
static bool call_compact_touch(int x,int y,bool tap);
static void draw_call_compact(int x,int w);
static const char *call_e2ee_label(void);
static unsigned call_e2ee_color(void);
static void draw_pad_options(void);
static void icon_reset(void);
static bool call_compact_visible(void);
static int s_modal_kind,s_modal_sel;
static int s_search_sel,s_thr_sel,s_pin_sel;
static int modal_index(int kind,int n,unsigned pressed){if(s_modal_kind!=kind){s_modal_kind=kind;s_modal_sel=0;}if(n<=0)return -1;if(s_modal_sel>=n)s_modal_sel=n-1;if((pressed&(SCE_CTRL_UP|SCE_CTRL_LEFT))&&s_modal_sel>0)s_modal_sel--;else if((pressed&(SCE_CTRL_DOWN|SCE_CTRL_RIGHT))&&s_modal_sel+1<n)s_modal_sel++;return s_modal_sel;}
static void focus_outline(const int *r){if(!r||r[2]<=0||r[3]<=0)return;ui_rect(r[0]-2,r[1]-2,r[2]+4,2,COL_BLURPLE);ui_rect(r[0]-2,r[1]+r[3],r[2]+4,2,COL_BLURPLE);ui_rect(r[0]-2,r[1],2,r[3],COL_BLURPLE);ui_rect(r[0]+r[2],r[1],2,r[3],COL_BLURPLE);}
static int modal_rects(int kind,int **r,int n,unsigned p){int *valid[16];int count=0;for(int i=0;i<n&&count<16;i++)if(r[i]&&r[i][2]>0&&r[i][3]>0)valid[count++]=r[i];int sel=modal_index(kind,count,p);if(p&SCE_CTRL_CIRCLE){s_modal_kind=0;return 1;}if(sel>=0&&(p&SCE_CTRL_CROSS)){int *a=valid[sel];browser_touch(a[0]+a[2]/2,a[1]+a[3]/2,0,true);}return 0;}
static void modal_outline(int kind,int **r,int n){if(s_modal_kind!=kind)return;int k=0;for(int i=0;i<n;i++)if(r[i]&&r[i][2]>0&&r[i][3]>0){if(k++==s_modal_sel){focus_outline(r[i]);break;}}}
static int s_call_hit_n;
static char s_call_hit[12][24];
static void call_gain_step(int delta){if(s_call_sel<0||s_call_sel>=s_call_hit_n||!s_call_hit[s_call_sel][0])return;const char *id=s_call_hit[s_call_sel];voice_peer_set_volume(id,voice_peer_volume(id)+delta);}
static void set_toast(const char *msg);
static void call_toggle_peer_mute(int i){
    if(i<0||i>=s_call_hit_n||!s_call_hit[i][0])return;
    int r=voice_peer_toggle_mute(s_call_hit[i]);
    set_toast(r<0?TR("Participant mute unavailable","Não foi possível silenciar"):r?TR("Participant muted locally","Participante silenciado para você"):TR("Participant audio restored","Áudio do participante restaurado"));
}
static void password_edit(int remove){
    char old[256]={0},a[256]={0},b[256]={0};
    if(settings_locked()&&(!ime_get_secret(TR("Current unlock password","Senha de desbloqueio atual"),old,sizeof old)||!settings_check_password(old)))goto cleanup;
    if(remove){settings_set_password(NULL);goto cleanup;}
    if(ime_get_secret(TR("New unlock password (6+ characters)","Nova senha de desbloqueio (6+ caracteres)"),a,sizeof a)&&strlen(a)>=6&&ime_get_secret(TR("Confirm unlock password","Confirme a senha de desbloqueio"),b,sizeof b)&&!strcmp(a,b))settings_set_password(a);
cleanup:;
    volatile char *v=old,*w=a,*z=b;for(size_t i=0;i<sizeof old;i++){v[i]=0;w[i]=0;z[i]=0;}
}
static bool     s_logout_req;  // polled by main.c to run the logout
static char     s_me_bio[256];
static unsigned s_me_accent;
static char     s_me_banner[64];
static volatile bool s_me_loading;
static int s_my_status=1;
static char s_me_custom[128];
static int s_set_scroll,s_settings_page,s_settings_focus;
static int s_vault_mode=TOKENSTORE_AUTOMATIC;
static const int s_settings_pages[]={0,2,10,3,4,5,6,8,9,7};
#define SETTINGS_PAGE_COUNT ((int)(sizeof s_settings_pages/sizeof s_settings_pages[0]))
#define SETTINGS_NAV_STEP 44
enum { SA_NAME=1,SA_AVATAR,SA_BIO,SA_CUSTOM,SA_SWITCH,SA_LOCK,SA_LOCK_SET,SA_LOCK_REMOVE,SA_LOGOUT,SA_MIC_TEST,SA_AUDIO_TEST,SA_MIC_GAIN,SA_OUT_GAIN,SA_MIC_SOURCE,SA_NOISE,SA_PTT,SA_SENS,SA_ECHO,SA_STATUS=20,SA_PREF=30,SA_SECURITY_MONITOR=50,SA_VAULT_TOGGLE,SA_VAULT_UNLOCK,SA_DIAG_VERBOSE,SA_DIAG_PERF,SA_DIAG_EXPORT,SA_DIAG_CLEAR,SA_PARTY_INSTALL,SA_CAMERA_TEST,SA_CAMERA_DEVICE,SA_CAMERA_MIRROR };
typedef struct {int id,x,y,w,h;} setting_hit;
static setting_hit s_setting_hits[24];
static int s_setting_n;
static bool s_settings_content_focus;
static int settings_nav_index(void){for(int i=0;i<SETTINGS_PAGE_COUNT;i++)if(s_settings_pages[i]==s_settings_page)return i;return 0;}
static void settings_select_page(int page){if(page==8)s_vault_mode=tokenstore_protection();s_settings_page=page;s_settings_focus=0;s_settings_content_focus=false;s_setting_n=0;}
static void settings_action(int id,int x,int tap);

#define MAX_FORUM 32
static bool     s_forum_view;
static char     s_forum_id[24];
static char     s_forum_gid[24];
static channel  s_forum[MAX_FORUM];
static int      s_forum_n;
static volatile bool s_forum_loading;
static int      s_forum_scroll;
static int      s_forum_hit_y0[MAX_FORUM], s_forum_hit_y1[MAX_FORUM];
static int      s_forum_new_x0, s_forum_new_x1, s_forum_new_y0, s_forum_new_y1;
static char     s_forum_status[40];

#define MAX_FTAGS 8
static bool     s_np_open;
static char     s_np_title[128], s_np_content[512];
static char     s_np_tag_ids[MAX_FTAGS][24], s_np_tag_names[MAX_FTAGS][40];
static int      s_np_ntags, s_np_tagsel;  // tagsel: -1 = none chosen
static bool     s_np_tag_required;
static int      s_np_title_r[4], s_np_content_r[4], s_np_post_r[4];
static int      s_np_tag_r[MAX_FTAGS][4];

#define MAX_SEARCH 20
static bool     s_search_open;
static char     s_search_q[128], s_search_gid[24];
static int s_search_is_guild;
static message  s_search_res[MAX_SEARCH];
static int      s_search_n;
static volatile bool s_search_loading;
static int      s_search_btn_x0, s_search_btn_x1;
static int      s_search_hit_y0[MAX_SEARCH], s_search_hit_y1[MAX_SEARCH];
static int      s_search_scroll, s_search_max;
#define MAX_SUSERS 5
typedef struct { char id[24], name[80], avatar[40]; } suser;
static suser    s_susers[MAX_SUSERS];
static int      s_suser_n;
static int      s_suser_hit_y0[MAX_SUSERS], s_suser_hit_y1[MAX_SUSERS];
static char     s_jump_to[24];  // if set, next open_channel loads around this msg
static char     s_pin_anchor[24];  // pin this msg near the top each frame (search jump)

#define FRIEND_PAGE_MAX 512
#define FRIEND_ROW_H 62
#define FRIEND_LIST_TOP 154
#define FRIEND_LIST_BOT 506
#define COMPOSE_H 56
#define COMPOSE_TOP (SCREEN_H-COMPOSE_H)
#define CHAT_BOTTOM (COMPOSE_TOP-28)
#define COMPOSE_SLOT 46
#define TOPBAR_SLOT 44
static int       s_friends_btn[4];
static bool      s_friends_open;
static int       s_confirm_open;
static char      s_confirm_msg[120], s_confirm_fid[24], s_confirm_yes[24];
static int       s_confirm_yes_r[4], s_confirm_no_r[4];
static discord_relationship s_friends[FRIEND_PAGE_MAX];
static int       s_friends_n;
static int s_group_mode,s_group_sel,s_group_count,s_group_busy,s_group_result;
static char s_group_ids[9][24],s_group_open_id[24],s_group_owner[24];
static volatile bool s_friends_loading;
static int       s_friends_scroll, s_friends_max;
static int       s_friends_hit_y0[FRIEND_PAGE_MAX], s_friends_hit_y1[FRIEND_PAGE_MAX];
static int       s_fbtn_a[FRIEND_PAGE_MAX][4], s_fbtn_b[FRIEND_PAGE_MAX][4];
static int s_friend_edit,s_friend_tab,s_friend_result,s_friend_result_ready,s_friend_filter,s_friend_load_error;
static store_known_user s_known[24];
static int s_known_n,s_known_scroll;
static int s_known_hit[24][4];
static void refresh_known(void);
static void refresh_friends(void);
static char s_friend_query[128],s_friend_add_name[80];
static int s_friend_hit_x0[FRIEND_PAGE_MAX],s_friend_hit_x1[FRIEND_PAGE_MAX];
static bool istrstr(const char *hay,const char *needle);
static void friend_act(int kind,const char *id,const char *username);

#define MAX_THR 20
static bool     s_thr_open;
static channel  s_thr[MAX_THR];
static int      s_thr_n;
static volatile bool s_thr_loading;
static char     s_thr_cid[24];
static int      s_thr_btn_x0, s_thr_btn_x1;
static int      s_thr_hit_y0[MAX_THR], s_thr_hit_y1[MAX_THR];

#define MAX_PINS 16
static bool     s_pins_open;
static message  s_pins[MAX_PINS];
static int      s_pins_count;
static volatile bool s_pins_loading;
static char     s_pins_cid[24];
static int      s_pin_btn_x0, s_pin_btn_x1;

typedef struct { bool is_cat; const channel *ch; } row_t;
static row_t s_rows[MAX_CHANNELS + 64];
static int   s_row_count;
static int   s_selectable[MAX_CHANNELS + 64];  // row indices that are channels
static int   s_sel_count;

static voice_peer sidebar_voice_peers[12];
static int sidebar_voice_n;
static char sidebar_voice_id[24];
static void sidebar_voice_snapshot(void){
    sidebar_voice_n=0;sidebar_voice_id[0]=0;
    if(!voice_active())return;
    snprintf(sidebar_voice_id,sizeof sidebar_voice_id,"%s",voice_channel_id());
    if(!sidebar_voice_id[0])return;
    sidebar_voice_n=voice_peers(sidebar_voice_id,sidebar_voice_peers,12);
}
static int sidebar_voice_row(int r,bool home){return !home&&!s_rows[r].is_cat&&s_rows[r].ch->type==CH_VOICE&&sidebar_voice_id[0]&&!strcmp(s_rows[r].ch->id,sidebar_voice_id);}
static void call_identity_request(const char *id);
static void call_avatar_url(const char *id,const char *av,char url[256]);
// must match the row heights drawn in draw_sidebar
static int sidebar_rowh(int r, bool home)
{
    return s_rows[r].is_cat ? 34 : (home ? 60 : (48+(sidebar_voice_row(r,home)?sidebar_voice_n*32:0)));
}
static int sidebar_row_y(int upto, bool home)
{
    int y = 0;
    for (int i = 0; i < upto && i < s_row_count; i++) y += sidebar_rowh(i, home);
    return y;
}
static int sidebar_total_h(bool home)
{
    int y = 0;
    for (int i = 0; i < s_row_count; i++) y += sidebar_rowh(i, home);
    return y;
}

static void draw_avatar(int cx, int cy, int r, const char *url,
                        const char *fallback_name, unsigned bg);
static void draw_guild_icon(int cx, int cy, int half, const char *url,
                            const char *name, unsigned bg);
static void draw_status_dot(int cx, int cy, int status, unsigned ring);

static bool is_text_channel(int type)
{
    return type == CH_TEXT || type == CH_ANNOUNCE || type == CH_FORUM;
}
static bool is_listed_channel(int type)
{
    return is_text_channel(type) || type == CH_VOICE;
}

// fills out[] with indices into g->channels, ordered by position
static void collect_sorted(const guild *g, const char *parent, int want_cat,
                           int *out, int *n)
{
    *n = 0;
    for (int i = 0; i < g->channel_count; i++) {
        const channel *c = &g->channels[i];
        bool cat = (c->type == CH_CATEGORY);
        if (c->hidden) continue;  // permission gating (VIEW_CHANNEL)
        if (want_cat && !cat) continue;
        if (!want_cat) {
            if (cat || !is_listed_channel(c->type)) continue;
            if (strcmp(c->parent_id, parent ? parent : "") != 0) continue;
        }
        out[(*n)++] = i;
    }
    for (int a = 1; a < *n; a++) {
        int v = out[a], b = a - 1;
        while (b >= 0 && g->channels[out[b]].position > g->channels[v].position) {
            out[b + 1] = out[b]; b--;
        }
        out[b + 1] = v;
    }
}

static void add_channel_with_threads(const guild *g, const channel *ch)
{
    if (s_row_count >= MAX_CHANNELS + 64) return;
    s_selectable[s_sel_count++] = s_row_count;
    s_rows[s_row_count++] = (row_t){ false, ch };
    // forum posts get their own post list, never sidebar rows
    if (ch->type == CH_FORUM) return;
    for (int i = 0; i < g->channel_count; i++) {
        const channel *c = &g->channels[i];
        if (!c->hidden && ch_is_thread(c->type) && c->parent_id[0] &&
            strcmp(c->parent_id, ch->id) == 0 && s_row_count < MAX_CHANNELS + 64) {
            s_selectable[s_sel_count++] = s_row_count;
            s_rows[s_row_count++] = (row_t){ false, c };
        }
    }
}

// numeric compare of snowflake ids; an empty id sorts smallest
static int snowflake_cmp(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) return la < lb ? -1 : 1;
    return strcmp(a, b);
}

static void build_rows(const guild *g, bool home)
{
    static int      c_guild = -0x7fff;
    static bool     c_home;
    static unsigned c_rev = 0xFFFFFFFFu, c_fold = 0xFFFFFFFFu;
    folder_load();
    unsigned rev = store_msg_rev();
    if (s_guild == c_guild && home == c_home && rev == c_rev && s_cat_foldgen == c_fold)
        return;
    c_guild = s_guild; c_home = home; c_rev = rev; c_fold = s_cat_foldgen;

    s_row_count = 0; s_sel_count = 0;
    if (home) {
        int dn = 0;
        channel *dms = store_dms(&dn);
        if (dn > MAX_DMS) dn = MAX_DMS;
        // newest conversation on top
        int order[MAX_DMS];
        for (int i = 0; i < dn; i++) order[i] = i;
        for (int i = 1; i < dn; i++) {
            int v = order[i], j = i - 1;
            while (j >= 0 &&
                   snowflake_cmp(dms[order[j]].last_message_id, dms[v].last_message_id) < 0) {
                order[j + 1] = order[j]; j--;
            }
            order[j + 1] = v;
        }
        for (int i = 0; i < dn; i++) {
            s_selectable[s_sel_count++] = s_row_count;
            s_rows[s_row_count++] = (row_t){ false, &dms[order[i]] };
        }
        return;
    }
    if (!g) return;
    int idx[MAX_CHANNELS], n;

    // uncategorized channels first (parent "" = no category)
    collect_sorted(g, "", 0, idx, &n);
    for (int i = 0; i < n; i++)
        add_channel_with_threads(g, &g->channels[idx[i]]);
    int cats[MAX_CHANNELS], cn;
    collect_sorted(g, NULL, 1, cats, &cn);
    for (int c = 0; c < cn; c++) {
        const channel *cat = &g->channels[cats[c]];
        int ch[MAX_CHANNELS], chn;
        collect_sorted(g, cat->id, 0, ch, &chn);
        if (chn == 0 || s_row_count>=MAX_CHANNELS+64) continue;
        s_rows[s_row_count++] = (row_t){ true, cat };
        if (cat_collapsed(cat->id)) continue;
        for (int i = 0; i < chn; i++)
            add_channel_with_threads(g, &g->channels[ch[i]]);
    }
}


// Small RAM-only conversation cache. Caller holds the store lock.
static void recent_save(void){
    int n=0;message *ms=store_messages(&n);const char *cid=store_open_channel();
    if(!cid[0]||n<=0||store_msg_loading())return;
    int k=0;for(int i=0;i<RECENT_CACHE_SLOTS;i++){
        if(!strcmp(s_recent[i].cid,cid)){k=i;break;}
        if(s_recent[i].use<s_recent[k].use)k=i;
    }
    if(!s_recent[k].msgs)s_recent[k].msgs=malloc(sizeof(message)*RECENT_CACHE_COUNT);
    if(!s_recent[k].msgs)return;
    if(n>RECENT_CACHE_COUNT){ms+=n-RECENT_CACHE_COUNT;n=RECENT_CACHE_COUNT;}
    memcpy(s_recent[k].msgs,ms,n*sizeof(message));s_recent[k].n=n;s_recent[k].use=++s_recent_clock;
    snprintf(s_recent[k].cid,24,"%s",cid);
}
static int recent_restore(const char *cid){
    for(int i=0;i<RECENT_CACHE_SLOTS;i++)if(s_recent[i].msgs&&!strcmp(s_recent[i].cid,cid)){
        s_recent[i].use=++s_recent_clock;
        for(int j=0;j<s_recent[i].n;j++)store_push_message(&s_recent[i].msgs[j]);
        return s_recent[i].n;
    }
    return 0;
}
static int fetch_worker(SceSize args,void *argp){
    (void)args;(void)argp;
    for(;;){
        char cid[24],around[24],ack[24],token[128],ca[256];unsigned gen;
        store_lock();
        if(!s_fetch_pending){s_fetch_running=false;store_unlock();break;}
        s_fetch_pending=false;gen=s_fetch_generation;
        snprintf(cid,sizeof cid,"%s",s_fetch_cid);snprintf(around,sizeof around,"%s",s_fetch_around);
        snprintf(ack,sizeof ack,"%s",s_ack_newest);snprintf(token,sizeof token,"%s",s_token);snprintf(ca,sizeof ca,"%s",s_cacert);
        store_unlock();
        int http=discord_get_messages(cid,around[0]?around:NULL,token,ca,gen);
        store_lock();
        bool current=gen==store_open_generation()&&!strcmp(cid,store_open_channel());
        if(current){
            s_fetch_http=http;store_set_msg_loading(false);store_touch();
            int mc=0;message *ms=store_messages(&mc);
            if(mc>0&&!around[0])snprintf(ack,sizeof ack,"%s",ms[mc-1].id);
            if(http==200&&ack[0]&&!around[0])store_ack_read(cid,ack);
            if(around[0])ack[0]=0;
        }
        bool pending=s_fetch_pending;
        store_unlock();
        console_logf("[chat] fetch HTTP=%d current=%d",http,current);
        if(current&&!pending&&http==200&&ack[0])discord_ack_message(cid,ack,token,ca);
    }
    return sceKernelExitDeleteThread(0);
}

static int older_worker(SceSize args, void *argp)
{
    (void)args; (void)argp;
    char before[24],cid[24];unsigned gen;
    store_lock();gen=s_older_generation;snprintf(cid,sizeof cid,"%s",s_older_cid);
    snprintf(before,sizeof before,"%s",store_open_generation()==gen?store_oldest_message_id():"");store_unlock();
    int added = before[0]
        ? discord_get_messages_before(cid, before, s_token, s_cacert,gen) : 0;
    store_lock();if(gen==store_open_generation()){
        if(added>0)snprintf(s_restore_anchor,sizeof s_restore_anchor,"%s",before);
        else if(added==0)s_history_done=true;
    }store_unlock();
    console_dbgf("[ui] load older <%s -> +%d", before, added);
    s_loading_older = false;
    return sceKernelExitDeleteThread(0);
}

static void maybe_load_older(void)
{
    if (s_loading_older || s_history_done || s_msg_scroll > 2 || store_msg_loading())
        return;
    if (s_want_unread || s_pin_anchor[0]) return;
    // only when the list genuinely overflows
    if (s_prev_max < 80) return;
    store_lock();
    int mc = 0; store_messages(&mc);
    const char *oc = store_open_channel();
    bool can = (mc > 4 && mc < MAX_MESSAGES && oc[0]);
    char cid[24] = "";
    if (can) snprintf(cid, sizeof(cid), "%s", oc);
    store_unlock();
    if (!can) return;
    s_loading_older = true;
    store_lock();s_older_generation=store_open_generation();snprintf(s_older_cid,sizeof s_older_cid,"%s",cid);store_unlock();
    SceUID th = sceKernelCreateThread("cl_older", older_worker, 0x60,
                                      0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if(th<0||sceKernelStartThread(th,0,NULL)<0){if(th>=0)sceKernelDeleteThread(th);s_loading_older=false;}
}

static void open_forum(const channel *c);
static struct { char cid[24], mid[24]; } s_markq[120];
static int s_markn;
static int s_markread_btn[4];
static int markread_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    for (int i = 0; i < s_markn; i++)
        discord_ack_message(s_markq[i].cid, s_markq[i].mid, s_token, s_cacert);
    return sceKernelExitDeleteThread(0);
}
static void mark_guild_read(void)
{
    if (s_guild < 0) return;
    s_markn = 0;
    store_lock();
    int gc = 0; guild *gs = store_guilds(&gc);
    if (s_guild < gc) {
        guild *g = &gs[s_guild];
        for (int i = 0; i < g->channel_count && s_markn < 120; i++) {
            channel *c = &g->channels[i];
            if (c->unread && c->last_message_id[0]) {
                snprintf(s_markq[s_markn].cid, 24, "%s", c->id);
                snprintf(s_markq[s_markn].mid, 24, "%s", c->last_message_id);
                s_markn++;
                store_mark_read(c->id);  // optimistic local clear
            }
        }
    }
    store_unlock();
    store_touch();
    if (s_markn > 0) {
        SceUID th = sceKernelCreateThread("cl_markrd", markread_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
        if (th >= 0) sceKernelStartThread(th, 0, NULL);
    }
}

// last-open view; empty guild id = DM/home
#define LASTVIEW_PATH "ux0:data/discord/settings/lastview.txt"
static void save_last_view(const char *gid, const char *cid)
{
    if (!cid || !cid[0]) return;
    char buf[64];
    int n = snprintf(buf, sizeof buf, "%s,%s", gid ? gid : "", cid);
    SceUID fd = sceIoOpen(LASTVIEW_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) return;
    if (n > 0) sceIoWrite(fd, buf, (size_t)n);
    sceIoClose(fd);
}
static bool load_last_view(char *gid, size_t gcap, char *cid, size_t ccap)
{
    SceUID fd = sceIoOpen(LASTVIEW_PATH, SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    char buf[64];
    int r = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (r <= 0) return false;
    buf[r] = '\0';
    for (int i = r - 1; i >= 0 && (buf[i] == '\n' || buf[i] == '\r' || buf[i] == ' '); i--)
        buf[i] = '\0';
    char *comma = strchr(buf, ',');
    if (!comma) return false;
    *comma = '\0';
    snprintf(gid, gcap, "%s", buf);  // may be empty (DM/home)
    snprintf(cid, ccap, "%s", comma + 1);
    return cid[0] != '\0';
}

static void set_toast(const char *msg);

static void open_channel(const channel *c)
{
    if(!c)return;
    channel snapshot;
    store_lock();snapshot=*c;store_unlock();c=&snapshot;
    if (c->type == CH_VOICE) {
#if VOICE_JOIN_ENABLE
        if (voice_active() && strcmp(voice_channel_id(), c->id) == 0) {s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;}
        else if (voice_join(s_cur_guild_id, c->id, s_token, s_cacert) < 0)
            set_toast(TR("Voice join failed. See log.txt.","Falha ao entrar na chamada. Veja log.txt."));
#else
        set_toast(TR("Voice needs Discord's E2EE (DAVE) and is disabled in this build.","Voz desativada nesta versão (DAVE)."));
#endif
        return;
    }
    s_open_ch=*c;s_have_open=true;
    snprintf(s_open_gid,sizeof s_open_gid,"%s",(c->type==CH_DM||c->type==CH_GROUP_DM)?"":s_cur_guild_id);
    if (c->type == CH_FORUM) { open_forum(c); return; }
    s_forum_view = false;
    store_lock();
    s_fetch_pending=false;recent_save();store_set_open_channel(c->id);store_clear_messages();
    int cached=s_jump_to[0]?0:recent_restore(c->id);
    store_set_msg_loading(true);s_fetch_http=0;
    // capture the last-read id before marking read
    snprintf(s_unread_boundary, sizeof(s_unread_boundary), "%s", c->last_read_id);
    char around[24]=""; // only explicit reply/pin jumps use around
    store_unlock();
    save_last_view(s_open_gid,c->id);
    s_msg_scroll = 0;
    s_want_unread=false;s_want_bottom=true;
    s_history_done = false; s_restore_anchor[0] = '\0'; s_pin_anchor[0] = '\0';

    if (s_jump_to[0]) {
        snprintf(around,sizeof around,"%s",s_jump_to);
        snprintf(s_pin_anchor, sizeof(s_pin_anchor), "%s", s_jump_to);
        s_want_unread = false; s_want_bottom = false;
        s_jump_to[0] = '\0';
    }

    store_lock();
    snprintf(s_fetch_cid,sizeof s_fetch_cid,"%s",c->id);snprintf(s_fetch_around,sizeof s_fetch_around,"%s",around);snprintf(s_ack_newest,sizeof s_ack_newest,"%s",c->last_message_id);s_fetch_generation=store_open_generation();s_fetch_pending=true;
    bool start=!s_fetch_running;if(start)s_fetch_running=true;
    store_unlock();
    if(start){
        SceUID th=sceKernelCreateThread("gw_fetch",fetch_worker,0x60,0x100000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
        if(th<0||sceKernelStartThread(th,0,NULL)<0){if(th>=0)sceKernelDeleteThread(th);store_lock();s_fetch_running=s_fetch_pending=false;store_set_msg_loading(false);s_fetch_http=-1;store_touch();store_unlock();}
    }
    if(s_open_gid[0])gateway_request_members(s_open_gid,c->id);
    if(cached)console_logf("[chat] restored %d cached messages",cached);
    console_dbgf("[ui] open #%s", c->name);
}

static const channel *selected_channel(void)
{
    if (s_chan_sel < 0 || s_chan_sel >= s_sel_count) return NULL;
    return s_rows[s_selectable[s_chan_sel]].ch;
}

static void restore_last_view(void)
{
    char gid[24] = "", cid[24] = "";
    if (!load_last_view(gid, sizeof gid, cid, sizeof cid) || !cid[0]) return;

    channel target; bool found = false;
    store_lock();
    int gc = 0; guild *gs = store_guilds(&gc);
    const guild *g = NULL;
    if (gid[0]) {
        int gi = -1;
        for (int i = 0; i < gc; i++) if (strcmp(gs[i].id, gid) == 0) { gi = i; break; }
        if (gi < 0) { store_unlock(); return; }
        s_guild = gi; g = &gs[gi];
    } else {
        s_guild = -1;
    }
    build_rows(g, s_guild < 0);
    for (int i = 0; i < s_sel_count; i++) {
        const channel *ch = s_rows[s_selectable[i]].ch;
        if (ch && strcmp(ch->id, cid) == 0) { s_chan_sel = i; target = *ch; found = true; break; }
    }
    store_unlock();

    if (found) {
        s_side_scroll = 0;
        s_pending_open = false;  // skip the default #general open
        open_channel(&target);
    }
    console_dbgf("[ui] restore last view g=%s c=%s -> %s", gid[0] ? gid : "(dm)", cid,
                 found ? "opened" : "not found");
}

// Reopen the last channel on launch when the Open To pref is set.
void browser_apply_open_pref(void)
{
    if (g_settings.open_last == 1) restore_last_view();  // no-ops if nothing saved
}

// back out of a thread to its parent (forum -> post list, text -> channel);
// no-op if the current view isn't a thread
static void thread_go_back(void)
{
    if (!s_have_open || !ch_is_thread(s_open_ch.type) || !s_open_ch.parent_id[0]) return;
    channel pc; bool found = false;
    store_lock();
    channel *par = store_find_channel(s_open_ch.parent_id);
    if (par) { pc = *par; found = true; }
    store_unlock();
    if (found) open_channel(&pc);  // branches to open_forum() for forums
}


void browser_init(const char *token, const char *cacert_path)
{
    icon_reset(); // account/session boundary; called outside GXM scene
    audio_player_close();
    s_call_panel=false;s_call_hang_armed=0;s_call_compact_rect[2]=0;s_call_controls=false;s_pad_options=false;s_call_control=0;
    g_msg_x = SIDE_X + (s_channels_collapsed ? 0 : SIDE_W);
    store_lock();s_fetch_pending=false;store_set_open_channel("");store_clear_messages();store_set_msg_loading(false);
    for(int i=0;i<RECENT_CACHE_SLOTS;i++){free(s_recent[i].msgs);memset(&s_recent[i],0,sizeof s_recent[i]);}
    s_have_open=false;s_open_gid[0]=0;s_discover_open=false;
    snprintf(s_token,sizeof s_token,"%s",token);snprintf(s_cacert,sizeof s_cacert,"%s",cacert_path);store_unlock();
    s_compose_active=false;s_compose_reply[0]=0;
    s_inbox_mode=0;notification_reset();memset(&s_preview,0,sizeof s_preview);s_preview_until=0;s_fav_user[0]=0;s_fav_n=0;
    s_friend_edit=0;s_friends_open=false;s_friends_n=0;s_group_mode=s_group_sel=s_group_count=0;s_friend_query[0]=s_friend_add_name[0]=0;
    fp_uid[0]=0;memset(&fp,0,sizeof fp);s_cat_foldgen++;rail_n=rail_fn=0;
    s_restored = false;  // re-run the last-view restore for this login
}

static void compose_with(const char *initial)
{
    // target the channel actually being viewed, not the sidebar selection
    const char *cid = s_have_open ? s_open_ch.id : NULL;
    if (!cid || !cid[0]) return;
    if (s_compose_active) return;  // already typing
    if(__atomic_load_n(&s_send_busy,__ATOMIC_ACQUIRE)){set_toast(TR("Sending previous message...","Enviando a mensagem anterior..."));return;}

    snprintf(s_compose_cid, sizeof(s_compose_cid), "%s", cid);
    snprintf(s_compose_reply, sizeof(s_compose_reply), "%s", s_reply_to);
    if (inlinekbd_open(initial ? initial : "")){s_compose_active=true;inlinekbd_enable_formatting();}
    else set_toast(TR("Keyboard unavailable. Try again or check log.txt.","Teclado indisponível. Tente novamente."));
}
static void compose_message(void) {
    bool same=s_have_open&&!strcmp(s_open_ch.id,s_draft_cid)&&!strcmp(store_me_id(),s_draft_uid)&&s_draft[0];
    if(same)snprintf(s_reply_to,sizeof s_reply_to,"%s",s_draft_reply);
    compose_with(same?s_draft:"");
}

// Keep REST calls off the render thread. The job owns a snapshot of the
// message, reply target and session, so a subsequent edit cannot change it.
typedef struct {char cid[24],reply[24],token[128],ca[256],text[8001];} send_job;
static int send_message_worker(SceSize sz,void *arg)
{
    (void)sz;
    send_job *j=*(send_job**)arg;
    int rc=j->reply[0]?discord_send_reply(j->cid,j->text,j->reply,j->token,j->ca):discord_send_message(j->cid,j->text,j->token,j->ca);
    console_dbgf("[ui] send -> %d",rc);
    volatile char *wipe=j->token;for(unsigned i=0;i<sizeof j->token;i++)wipe[i]=0;
    free(j);
    __atomic_store_n(&s_send_result,rc,__ATOMIC_RELAXED);
    __atomic_store_n(&s_send_done,1,__ATOMIC_RELEASE);
    __atomic_store_n(&s_send_busy,0,__ATOMIC_RELEASE);
    return sceKernelExitDeleteThread(0);
}
static int submit_message(const char *text)
{
    send_job *j=calloc(1,sizeof *j);
    if(!j)return 0;
    snprintf(j->cid,sizeof j->cid,"%s",s_compose_cid);
    snprintf(j->reply,sizeof j->reply,"%s",s_compose_reply);
    snprintf(j->token,sizeof j->token,"%s",s_token);
    snprintf(j->ca,sizeof j->ca,"%s",s_cacert);
    snprintf(j->text,sizeof j->text,"%s",text);
    SceUID th=sceKernelCreateThread("cl_send",send_message_worker,0x60,0x100000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(th<0){free(j);return 0;}
    __atomic_store_n(&s_send_busy,1,__ATOMIC_RELEASE);
    if(sceKernelStartThread(th,sizeof j,&j)<0){sceKernelDeleteThread(th);free(j);__atomic_store_n(&s_send_busy,0,__ATOMIC_RELEASE);return 0;}
    return 1;
}
void browser_ime_pump(void)
{
    if(s_gain_dirty){static unsigned long long last=0;unsigned long long t=now_ms();if(t-last>=500){settings_save();s_gain_dirty=false;last=t;}}
    if(__atomic_exchange_n(&s_send_done,0,__ATOMIC_ACQ_REL)){
        int rc=__atomic_load_n(&s_send_result,__ATOMIC_RELAXED);
        if(rc<200||rc>=300)set_toast(TR("Message not sent. Draft preserved.","Mensagem não enviada. Rascunho preservado."));
        else s_draft[0]=s_draft_cid[0]=s_draft_uid[0]=s_draft_reply[0]=0;
    }
    if(s_friend_edit){
        int rc=inlinekbd_pump();
        if(rc){
            int mode=s_friend_edit;s_friend_edit=0;
            if(rc==1){
                const char *v=inlinekbd_text();
                if(mode==1){snprintf(s_friend_query,sizeof s_friend_query,"%s",v);s_friends_scroll=0;}
                else{snprintf(s_friend_add_name,sizeof s_friend_add_name,"%s",v);__atomic_store_n(&s_friend_result_ready,0,__ATOMIC_RELEASE);refresh_known();}
            }
        }
        return;
    }
    if(!s_compose_active){
        if(inlinekbd_active())inlinekbd_pump(); // drain orphaned keyboard state
        return;
    }
    int r=inlinekbd_pump();
    if(!r)return;
    s_compose_active=false; // release modal ownership before handing off network work
    if(r==1){
        const char *text=inlinekbd_text();
        if(text&&*text){
            snprintf(s_draft,sizeof s_draft,"%s",text);snprintf(s_draft_cid,sizeof s_draft_cid,"%s",s_compose_cid);snprintf(s_draft_uid,sizeof s_draft_uid,"%s",store_me_id());snprintf(s_draft_reply,sizeof s_draft_reply,"%s",s_compose_reply);
            if(submit_message(text))s_reply_to[0]=0;
            else set_toast(TR("Could not start send.","Não foi possível iniciar o envio."));
        }
    }
    s_compose_reply[0]=0;
}

static int s_uploading;  // an upload is in flight
static int          s_attach_open;  // attachment source sheet
#define ATTACH_COUNT 5
static int          s_attach_r[ATTACH_COUNT][4];
static int s_attach_sel;  // [0]=library [1]=camera hit rects
// an upload carries either a file path (photo library) or an in-memory
// bytes/len buffer (camera JPEG)
struct upload { char cid[24]; char path[1024],filename[64],token[128],ca[256]; unsigned char *bytes; int len; };
static int upload_thread(SceSize sz, void *p)
{
    (void)sz;
    struct upload *u = *(struct upload **)p;
    int code;
    if (u->bytes) {
        code = discord_send_bytes(u->cid, "", u->bytes, u->len,u->filename[0]?u->filename:"camera.jpg",
                                  u->token,u->ca);
        free(u->bytes);
    } else {
        code = discord_send_file(u->cid, "", u->path,u->token,u->ca);
    }
    console_dbgf("[ui] upload -> %d", code);
    memset(u->token,0,sizeof u->token);free(u);
    __atomic_store_n(&s_uploading,0,__ATOMIC_RELEASE);
    return sceKernelExitDeleteThread(0);
}
static void start_upload(struct upload *u)
{
    snprintf(u->token,sizeof u->token,"%s",s_token);snprintf(u->ca,sizeof u->ca,"%s",s_cacert);
    __atomic_store_n(&s_uploading,1,__ATOMIC_RELEASE);
    SceUID th = sceKernelCreateThread("cl_upload", upload_thread, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if(th>=0&&sceKernelStartThread(th,sizeof u,&u)>=0)return;
    if(th>=0)sceKernelDeleteThread(th);free(u->bytes);memset(u->token,0,sizeof u->token);free(u);__atomic_store_n(&s_uploading,0,__ATOMIC_RELEASE);
}
// runs on the render thread: the system dialog drives its own loop, then the
// upload is handed to a worker
static void attach_photo(void)
{
    const char *cid = s_have_open ? s_open_ch.id : NULL;
    if (!cid || !cid[0] || __atomic_load_n(&s_uploading,__ATOMIC_ACQUIRE)) return;
    char path[1024];
    if (!photo_pick(path, sizeof(path))) return;  // cancelled / unavailable
    struct upload *u = calloc(1, sizeof(*u));
    if (!u) return;
    snprintf(u->cid, sizeof(u->cid), "%s", cid);
    snprintf(u->path, sizeof(u->path), "%s", path);
    start_upload(u);
}

/* Exclusive video picker/upload. No thumbnails or full-file buffers.
 * The picker reads only the standard local media directories. */
#define VIDEO_LIST_MAX 128
#define VIDEO_ROWS 7
typedef struct {char path[512];SceOff size;} video_item;
static video_item s_videos[VIDEO_LIST_MAX];
static int s_video_n,s_video_sel,s_video_scroll,s_video_scanned;
static int s_video_mode,s_video_pct,s_video_http; /* 0 off, 1 picker, 2 sending, 3 success, 4 failure */
static char s_video_name[256],s_video_cid[24];
static int s_video_total,s_video_sent;
static int s_dl_cancel,s_dl_index,s_dl_count,s_dl_received,s_dl_total,s_dl_saved,s_dl_failed;
bool browser_video_modal_active(void){return __atomic_load_n(&s_video_mode,__ATOMIC_ACQUIRE)!=0;}
static void video_mode_set(int mode){__atomic_store_n(&s_video_mode,mode,__ATOMIC_RELEASE);}
static const char *video_basename(const char *p){const char *b=strrchr(p,'/');return b?b+1:p;}
static void video_scan(const char *root,int depth){
    if(depth>4||s_video_n>=VIDEO_LIST_MAX||s_video_scanned>=4096)return;
    SceUID fd=sceIoDopen(root);if(fd<0)return;
    SceIoDirent ent;
    while(s_video_n<VIDEO_LIST_MAX&&s_video_scanned<4096){
        memset(&ent,0,sizeof ent);if(sceIoDread(fd,&ent)<=0)break;s_video_scanned++;
        ent.d_name[sizeof ent.d_name-1]=0;
        if(!ent.d_name[0]||!strcmp(ent.d_name,".")||!strcmp(ent.d_name,"..")||strpbrk(ent.d_name,"/:\\"))continue;
        char full[512];int n=snprintf(full,sizeof full,"%s/%s",root,ent.d_name);if(n<0||n>=(int)sizeof full)continue;
        if(SCE_S_ISDIR(ent.d_stat.st_mode)){video_scan(full,depth+1);continue;}
        if(!SCE_S_ISREG(ent.d_stat.st_mode))continue;
        size_t len=strlen(ent.d_name);
        if(len<4||strcasecmp(ent.d_name+len-4,".mp4")||ent.d_stat.st_size<=0)continue;
        video_item *v=&s_videos[s_video_n++];snprintf(v->path,sizeof v->path,"%s",full);v->size=ent.d_stat.st_size;
    }
    sceIoDclose(fd);
}
static void video_modal_close(void){
    imagecache_pause(false);video_mode_set(0);
    memset(s_videos,0,sizeof s_videos);s_video_n=0;s_video_name[0]=0;s_video_cid[0]=0;
}
static void video_upload_progress(int sent,int total){
    int pct=total>0?(int)((long long)sent*100/total):0;if(pct>100)pct=100;
    __atomic_store_n(&s_video_sent,sent,__ATOMIC_RELAXED);
    __atomic_store_n(&s_video_total,total,__ATOMIC_RELAXED);
    __atomic_store_n(&s_video_pct,pct,__ATOMIC_RELEASE);
}
static int video_upload_worker(SceSize sz,void *p){
    (void)sz;struct upload *u=*(struct upload**)p;
    int rc=discord_send_video(u->cid,u->path,u->token,u->ca,video_upload_progress);
    memset(u->token,0,sizeof u->token);free(u);
    __atomic_store_n(&s_video_http,rc,__ATOMIC_RELAXED);
    __atomic_store_n(&s_uploading,0,__ATOMIC_RELEASE);
    video_mode_set(rc>=200&&rc<300?3:4);
    return sceKernelExitDeleteThread(0);
}
static void video_upload_start(void){
    if(s_video_sel<0||s_video_sel>=s_video_n||__atomic_load_n(&s_uploading,__ATOMIC_ACQUIRE))return;
    video_item *v=&s_videos[s_video_sel];
    snprintf(s_video_name,sizeof s_video_name,"%s",video_basename(v->path));
    __atomic_store_n(&s_video_http,-1,__ATOMIC_RELAXED);
    if(v->size>DISCORD_VIDEO_UPLOAD_LIMIT){__atomic_store_n(&s_video_http,-2,__ATOMIC_RELAXED);video_mode_set(4);return;}
    struct upload *u=calloc(1,sizeof *u);if(!u){video_mode_set(4);return;}
    snprintf(u->cid,sizeof u->cid,"%s",s_video_cid);
    snprintf(u->path,sizeof u->path,"%s",v->path);
    snprintf(u->token,sizeof u->token,"%s",s_token);snprintf(u->ca,sizeof u->ca,"%s",s_cacert);
    video_upload_progress(0,(int)v->size);
    __atomic_store_n(&s_uploading,1,__ATOMIC_RELEASE);video_mode_set(2);
    SceUID t=sceKernelCreateThread("vd_video_upload",video_upload_worker,0x60,0x40000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(t>=0&&sceKernelStartThread(t,sizeof u,&u)>=0)return;
    if(t>=0)sceKernelDeleteThread(t);memset(u->token,0,sizeof u->token);free(u);
    __atomic_store_n(&s_uploading,0,__ATOMIC_RELEASE);video_mode_set(4);
}
typedef struct {char cid[24],mid[24],aid[24],token[128],ca[256];} download_job;
static int download_progress(int index,int count,int received,int total){
    __atomic_store_n(&s_dl_index,index,__ATOMIC_RELAXED);
    __atomic_store_n(&s_dl_count,count,__ATOMIC_RELAXED);
    __atomic_store_n(&s_dl_received,received,__ATOMIC_RELAXED);
    __atomic_store_n(&s_dl_total,total,__ATOMIC_RELEASE);
    return !__atomic_load_n(&s_dl_cancel,__ATOMIC_ACQUIRE);
}
static int download_worker(SceSize sz,void *arg){
    (void)sz;download_job *j=*(download_job**)arg;int failed=0;
    int saved=j->aid[0]?discord_download_one(j->cid,j->mid,j->aid,j->token,j->ca,download_progress,&failed):discord_download_attachments(j->cid,j->mid,j->token,j->ca,download_progress,&failed);
    mbedtls_platform_zeroize(j->token,sizeof j->token);free(j);
    __atomic_store_n(&s_dl_saved,saved,__ATOMIC_RELAXED);__atomic_store_n(&s_dl_failed,failed,__ATOMIC_RELAXED);
    video_mode_set(6);return sceKernelExitDeleteThread(0);
}
static void start_selected_download(const char *cid,const char *mid,const char *aid){
    if(browser_video_modal_active()||!download_id(cid)||!download_id(mid))return;
    download_job *j=calloc(1,sizeof *j);if(!j)return;
    snprintf(j->cid,sizeof j->cid,"%s",cid);snprintf(j->mid,sizeof j->mid,"%s",mid);
    if(aid)snprintf(j->aid,sizeof j->aid,"%s",aid);
    snprintf(j->token,sizeof j->token,"%s",s_token);snprintf(j->ca,sizeof j->ca,"%s",s_cacert);
    __atomic_store_n(&s_dl_cancel,0,__ATOMIC_RELEASE);download_progress(0,0,0,0);
    audio_player_close();imagecache_pause(true);video_mode_set(5);
    SceUID t=sceKernelCreateThread("tpc_download",download_worker,0x60,0x40000,0,0,NULL);
    if(t>=0&&sceKernelStartThread(t,sizeof j,&j)>=0)return;
    if(t>=0)sceKernelDeleteThread(t);
    mbedtls_platform_zeroize(j->token,sizeof j->token);free(j);
    __atomic_store_n(&s_dl_saved,-1,__ATOMIC_RELAXED);__atomic_store_n(&s_dl_failed,0,__ATOMIC_RELAXED);video_mode_set(6);
}

static void start_message_download(const char *cid,const char *mid){start_selected_download(cid,mid,NULL);}
static void open_attachment(const char *cid,const char *mid,const message_attachment *a){
    if(!a->kind){start_selected_download(cid,mid,a->id);return;}
    message_attachment media=*a;
    int refreshed=discord_refresh_attachment(cid,mid,a->id,s_token,s_cacert,&media);
    if(!refreshed)media=*a;
    console_logf("[media] open kind=%d refresh=%d",media.kind,refreshed);
    if(media.kind==2){
        audio_player_close();
        int rc=media.original[0]?video_play_attachment(media.original,s_cacert,1):-2;
        if(rc==-403||rc==-404){
            if(discord_refresh_attachment(cid,mid,a->id,s_token,s_cacert,&media))rc=video_play_attachment(media.original,s_cacert,1);
        }
        if(rc==1)start_selected_download(cid,mid,a->id);
        else if(rc<0){char b[96];snprintf(b,sizeof b,TR("Video failed (%d). Download original.","Falha no vídeo (%d). Baixe o original."),rc);set_toast(b);}
        return;
    }
    snprintf(s_lightbox_cid,24,"%s",cid);snprintf(s_lightbox_mid,24,"%s",mid);snprintf(s_lightbox_aid,24,"%s",a->id);
    snprintf(s_lightbox_url,sizeof s_lightbox_url,"%s",media.preview[0]?media.preview:media.original);
    s_lightbox_zoom=1;s_lightbox_open=true;
}
static void lightbox_save(void){
    if(s_lightbox_aid[0]){s_lightbox_open=false;start_selected_download(s_lightbox_cid,s_lightbox_mid,s_lightbox_aid);}
}

static void attach_video(void){
    if(!s_have_open||!s_open_ch.id[0]||__atomic_load_n(&s_uploading,__ATOMIC_ACQUIRE))return;
    audio_player_close();
    s_video_n=s_video_sel=s_video_scroll=s_video_scanned=0;
    snprintf(s_video_cid,sizeof s_video_cid,"%s",s_open_ch.id);
    imagecache_pause(true);
    video_scan("ux0:video",0);video_scan("ux0:picture",0);video_scan("ux0:data/discord/media",0);
    video_mode_set(1);
}
void browser_video_modal_input(unsigned pressed,int tap_x,int tap_y,bool tap){
    int mode=__atomic_load_n(&s_video_mode,__ATOMIC_ACQUIRE);
    if(mode==5){if((pressed&SCE_CTRL_CIRCLE)||(tap&&tap_y>=440))__atomic_store_n(&s_dl_cancel,1,__ATOMIC_RELEASE);return;}
    if(mode==6){if((pressed&(SCE_CTRL_CROSS|SCE_CTRL_CIRCLE))||(tap&&tap_y>=440))video_modal_close();return;}
    if(mode==2)return; /* No interaction, including cancel, until HTTP completes. */
    if(mode==3||mode==4){
        if((pressed&(SCE_CTRL_CROSS|SCE_CTRL_CIRCLE))||(tap&&tap_y>=440))video_modal_close();
        return;
    }
    if(mode!=1)return;
    if(pressed&SCE_CTRL_CIRCLE){video_modal_close();return;}
    if(pressed&SCE_CTRL_UP){if(s_video_sel>0)s_video_sel--;}
    if(pressed&SCE_CTRL_DOWN){if(s_video_sel+1<s_video_n)s_video_sel++;}
    if(pressed&SCE_CTRL_LTRIGGER){s_video_sel-=VIDEO_ROWS;if(s_video_sel<0)s_video_sel=0;}
    if(pressed&SCE_CTRL_RTRIGGER){s_video_sel+=VIDEO_ROWS;if(s_video_sel>=s_video_n)s_video_sel=s_video_n?s_video_n-1:0;}
    if(s_video_sel<s_video_scroll)s_video_scroll=s_video_sel;
    if(s_video_sel>=s_video_scroll+VIDEO_ROWS)s_video_scroll=s_video_sel-VIDEO_ROWS+1;
    if(tap&&tap_y>=100&&tap_y<100+VIDEO_ROWS*48&&tap_x>=40&&tap_x<920){
        int i=s_video_scroll+(tap_y-100)/48;if(i<s_video_n)s_video_sel=i;
        return;
    }
    if(tap&&tap_y>=458&&tap_x<320){video_modal_close();return;}
    if((pressed&SCE_CTRL_CROSS)||(tap&&tap_y>=458&&tap_x>=640))video_upload_start();
}
void browser_video_modal_draw(void){
    int mode=__atomic_load_n(&s_video_mode,__ATOMIC_ACQUIRE);
    ui_rect(0,0,SCREEN_W,SCREEN_H,COL_CHAT);
    if(mode==5||mode==6){
        ui_text_bold(40,36,FS_TITLE,COL_TEXT_BRIGHT,TR("Download attachments","Baixar anexos"));
        ui_text_clip(40,80,FS_SMALL,COL_TEXT_MUTED,TPC_DOWNLOAD_DIR "/",880);
        char detail[160];
        if(mode==5){
            int total=__atomic_load_n(&s_dl_total,__ATOMIC_ACQUIRE),received=__atomic_load_n(&s_dl_received,__ATOMIC_RELAXED);
            int index=__atomic_load_n(&s_dl_index,__ATOMIC_RELAXED),count=__atomic_load_n(&s_dl_count,__ATOMIC_RELAXED);
            int pct=total>0?(int)((long long)received*100/total):0;if(pct>100)pct=100;
            if(count)snprintf(detail,sizeof detail,TR("File %d/%d | %d%% | %.1f / %.1f MiB","Arquivo %d/%d | %d%% | %.1f / %.1f MiB"),index,count,pct,(double)received/1048576.0,(double)total/1048576.0);
            else snprintf(detail,sizeof detail,"%s",TR("Fetching original attachments...","Buscando anexos originais..."));
            ui_text_clip(120,220,FS_BODY,COL_TEXT_BRIGHT,detail,720);
            ui_rounded_rect(120,272,720,22,11,COL_ELEVATED);
            if(pct>0)ui_rounded_rect(120,272,720*pct/100,22,11,COL_BLURPLE);
            ui_text_wrapped(120,326,FS_SMALL,COL_TEXT_MUTED,TR("Saved files stay in Downloads. Cancellation may wait for the network.","Arquivos concluídos ficam em Downloads. Cancelar pode aguardar a rede."),720,FS_SMALL+6);
        }else{
            int saved=__atomic_load_n(&s_dl_saved,__ATOMIC_RELAXED),failed=__atomic_load_n(&s_dl_failed,__ATOMIC_RELAXED);
            if(saved>=0)snprintf(detail,sizeof detail,TR("Saved: %d | Not saved: %d","Salvos: %d | Não salvos: %d"),saved,failed);
            else snprintf(detail,sizeof detail,TR("Download failed (code %d).","Falha no download (código %d)."),saved);
            ui_text_wrapped(120,260,FS_BODY,saved>0&&!failed?COL_GREEN:COL_RED,detail,720,FS_BODY+6);
        }
        ui_rounded_rect(320,444,320,62,10,COL_BLURPLE);
        ui_text_bold_clip(340,462,FS_BODY,COL_WHITE,mode==6?TR("Return to chat (X)","Voltar ao chat (X)"):__atomic_load_n(&s_dl_cancel,__ATOMIC_ACQUIRE)?TR("Cancelling...","Cancelando..."):TR("Cancel (O)","Cancelar (O)"),280);
        return;
    }
    if(mode==1){
        ui_text_bold(40,25,FS_TITLE,COL_TEXT_BRIGHT,TR("Video library","Galeria de vídeos"));
        ui_text_clip(40,62,FS_SMALL,COL_TEXT_MUTED,TR("MP4 only - up to 20 MB","Apenas MP4 - até 20 MB"),880);
        if(!s_video_n)ui_text_wrapped(40,138,FS_BODY,COL_TEXT_MUTED,TR("No MP4 videos found in the local gallery.","Nenhum vídeo MP4 encontrado na galeria local."),880,FS_BODY+6);
        for(int row=0;row<VIDEO_ROWS&&s_video_scroll+row<s_video_n;row++){
            int i=s_video_scroll+row,y=100+row*48;video_item *v=&s_videos[i];
            ui_rounded_rect(40,y,880,43,8,i==s_video_sel?COL_SELECTED:COL_ELEVATED);
            pi_draw(PI_MONITOR,64,y+21,22,COL_TEXT_BRIGHT);
            ui_text_clip(86,y+10,FS_SMALL,COL_TEXT_BRIGHT,video_basename(v->path),650);
            char size[48];snprintf(size,sizeof size,"%.1f MB",(double)v->size/1000000.0);
            ui_text_clip(768,y+10,FS_SMALL,v->size>DISCORD_VIDEO_UPLOAD_LIMIT?COL_RED:COL_TEXT_MUTED,size,140);
        }
        ui_rounded_rect(40,458,240,52,8,COL_ELEVATED);ui_text_bold_clip(56,472,FS_BODY,COL_TEXT_BRIGHT,TR("Back (O)","Voltar (O)"),208);
        ui_rounded_rect(680,458,240,52,8,s_video_n?COL_BLURPLE:COL_ELEVATED);
        ui_text_bold_clip(696,472,FS_BODY,COL_WHITE,TR("Send video (X)","Enviar vídeo (X)"),208);
        return;
    }
    ui_text_bold(40,36,FS_TITLE,COL_TEXT_BRIGHT,TR("Video upload","Envio de vídeo"));
    pi_draw(PI_MONITOR,480,142,64,COL_BLURPLE);
    ui_text_clip(120,210,FS_BODY,COL_TEXT_BRIGHT,s_video_name,720);
    if(mode==2){
        int pct=__atomic_load_n(&s_video_pct,__ATOMIC_ACQUIRE);
        int sent=__atomic_load_n(&s_video_sent,__ATOMIC_RELAXED),total=__atomic_load_n(&s_video_total,__ATOMIC_RELAXED);
        char progress[96];snprintf(progress,sizeof progress,"%d%%   %.1f / %.1f MB",pct,(double)sent/1000000.0,(double)total/1000000.0);
        ui_rounded_rect(120,272,720,22,11,COL_ELEVATED);
        if(pct>0)ui_rounded_rect(120,272,720*pct/100,22,11,COL_BLURPLE);
        ui_text(120,310,FS_BODY,COL_TEXT_BRIGHT,progress);
        ui_text_wrapped(120,360,FS_BODY,COL_TEXT_MUTED,pct>=100?TR("Waiting for server confirmation...","Aguardando confirmação do servidor..."):TR("Uploading video. Navigation is paused.","Enviando vídeo. Navegação suspensa."),720,FS_BODY+6);
    }else{
        int rc=__atomic_load_n(&s_video_http,__ATOMIC_RELAXED);char detail[120];
        if(mode==3)snprintf(detail,sizeof detail,"%s",TR("Video sent successfully.","Vídeo enviado com sucesso."));
        else if(rc==-2||rc==413)snprintf(detail,sizeof detail,"%s",TR("Video exceeds the upload limit.","Vídeo excede o limite de envio."));
        else if(rc>0)snprintf(detail,sizeof detail,TR("Upload failed (HTTP %d).","Falha no envio (HTTP %d)."),rc);
        else snprintf(detail,sizeof detail,"%s",TR("Upload failed. Check the connection and try again.","Falha no envio. Confira a conexão e tente novamente."));
        ui_text_wrapped(120,292,FS_BODY,mode==3?COL_GREEN:COL_RED,detail,720,FS_BODY+6);
        ui_rounded_rect(320,444,320,62,10,COL_BLURPLE);
        ui_text_bold_clip(340,462,FS_BODY,COL_WHITE,TR("Return to chat (X)","Voltar ao chat (X)"),280);
    }
}

static void attach_camera(void)
{
    const char *cid = s_have_open ? s_open_ch.id : NULL;
    if (!cid || !cid[0] || __atomic_load_n(&s_uploading,__ATOMIC_ACQUIRE)) return;
    unsigned char *buf = NULL; int len = 0;
    if (!camera_capture(&buf, &len)) return;  // cancelled / unavailable
    struct upload *u = calloc(1, sizeof(*u));
    if (!u) { free(buf); return; }
    snprintf(u->cid, sizeof(u->cid), "%s", cid);
    u->bytes = buf; u->len = len;
    start_upload(u);
}

static void attach_recording(void){
    if(!s_have_open||__atomic_load_n(&s_uploading,__ATOMIC_ACQUIRE))return;
    if(voice_active()||voice_mic_test_active()){set_toast(TR("Leave the call or stop the microphone test first","Saia da chamada ou pare o teste do microfone primeiro"));return;}
    char cid[24];snprintf(cid,sizeof cid,"%s",s_open_ch.id);unsigned char *buf=NULL;int len=0;
    if(!record_voice_attachment(&buf,&len))return;
    struct upload *u=calloc(1,sizeof *u);if(!u){free(buf);return;}
    snprintf(u->cid,sizeof u->cid,"%s",cid);snprintf(u->filename,sizeof u->filename,"voice.wav");u->bytes=buf;u->len=len;start_upload(u);
}

typedef struct {char cid[24],token[128],ca[256],question[201],answers[5][56];int count,hours,multi;} poll_job;
static int s_poll_busy,s_poll_result;
static int poll_send_worker(SceSize n,void *arg){
    (void)n;poll_job j;memcpy(&j,arg,sizeof j);
    int rc=discord_create_poll(j.cid,j.question,j.answers,j.count,j.hours,j.multi,j.token,j.ca);
    memset(j.token,0,sizeof j.token);__atomic_store_n(&s_poll_result,rc?rc:-1,__ATOMIC_RELEASE);__atomic_store_n(&s_poll_busy,0,__ATOMIC_RELEASE);return sceKernelExitDeleteThread(0);
}
static void attach_poll(void){
    if(!s_have_open||__atomic_load_n(&s_poll_busy,__ATOMIC_ACQUIRE))return;
    poll_job j={0};snprintf(j.cid,sizeof j.cid,"%s",s_open_ch.id);snprintf(j.token,sizeof j.token,"%s",s_token);snprintf(j.ca,sizeof j.ca,"%s",s_cacert);
    if(!ime_get_text(TR("Poll question","Pergunta da enquete"),"",j.question,sizeof j.question)||!j.question[0])return;
    for(int i=0;i<5;i++){char label[96];snprintf(label,sizeof label,i<2?TR("Option %d","Opção %d"):TR("Option %d (empty to finish)","Opção %d (vazia para concluir)"),i+1);if(!ime_get_text(label,"",j.answers[i],sizeof j.answers[i]))return;if(!j.answers[i][0]){if(i<2)return;break;}j.count++;}
    char hours[8];if(!ime_get_text(TR("Duration in hours (1-168)","Duração em horas (1-168)"),"24",hours,sizeof hours))return;j.hours=atoi(hours);if(j.hours<1||j.hours>168){set_toast(TR("Invalid duration","Duração inválida"));return;}
    char multi[4];if(!ime_get_text(TR("Multiple answers? 0=no, 1=yes","Múltiplas respostas? 0=não, 1=sim"),"0",multi,sizeof multi))return;j.multi=!strcmp(multi,"1");
    SceUID th=sceKernelCreateThread("cl_poll_create",poll_send_worker,0x60,0x40000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(th<0){set_toast(TR("Could not start poll","Não foi possível criar enquete"));return;}
    __atomic_store_n(&s_poll_busy,1,__ATOMIC_RELEASE);
    if(sceKernelStartThread(th,sizeof j,&j)<0){sceKernelDeleteThread(th);__atomic_store_n(&s_poll_busy,0,__ATOMIC_RELEASE);set_toast(TR("Could not start poll","Não foi possível criar enquete"));}
}
static void attachment_pick(int i){s_attach_open=0;if(i==0)attach_photo();else if(i==1)attach_camera();else if(i==2)attach_recording();else if(i==3)attach_poll();else if(i==4)attach_video();}

struct act { int kind; char cid[24], mid[24], text[1200], emoji[64]; int arg; };
static int act_thread(SceSize sz, void *p)
{
    (void)sz;
    struct act *a = *(struct act **)p;
    switch (a->kind) {
    case 0: {int rc=discord_react(a->cid,a->mid,a->emoji,a->arg!=0,s_token,s_cacert);console_logf("[action] reaction HTTP=%d",rc);__atomic_store_n(&s_act_result,rc,__ATOMIC_RELAXED);__atomic_store_n(&s_act_done,1,__ATOMIC_RELEASE);break;}
    case 1: discord_send_reply(a->cid, a->text, a->mid, s_token, s_cacert); break;
    case 2: discord_edit_message(a->cid, a->mid, a->text, s_token, s_cacert); break;
    case 3: if (discord_delete_message_api(a->cid, a->mid, s_token, s_cacert) < 300) {
                store_lock(); store_delete_message(a->mid); store_unlock(); }
            break;
    case 4: discord_poll_vote(a->cid, a->mid, a->arg, s_token, s_cacert); break;
    case 5: discord_create_thread(a->cid, a->mid, a->text, s_token, s_cacert); break;
    // forward: cid = destination channel, emoji = source channel, mid = message
    case 6: {int rc=discord_forward_message(a->cid,a->emoji,a->mid,s_token,s_cacert);console_logf("[action] forward HTTP=%d",rc);__atomic_store_n(&s_act_result,rc,__ATOMIC_RELAXED);__atomic_store_n(&s_act_done,2,__ATOMIC_RELEASE);break;}
    case 7: discord_crosspost(a->cid, a->mid, s_token, s_cacert); break;
    case 8: discord_pin_message(a->cid, a->mid, a->arg, s_token, s_cacert); break;
    }
    free(a);
    return sceKernelExitDeleteThread(0);
}
static void spawn_act(struct act *a)
{
    SceUID th = sceKernelCreateThread("cl_act", act_thread, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0 && sceKernelStartThread(th, sizeof(a), &a)>=0)return;
    if(th>=0)sceKernelDeleteThread(th);free(a);set_toast(TR("Could not start action.","Não foi possível iniciar a ação."));
}

// tap-to-vote on a poll: optimistically update the local counts, then PUT the
// vote off-thread
static void poll_vote(const char *mid, int answer_id)
{
    char cid[24] = "";
    int send = answer_id;
    store_lock();
    int mc = 0; message *ms = store_messages(&mc);
    for (int i = 0; i < mc; i++) {
        if (strcmp(ms[i].id, mid) != 0 || !ms[i].has_poll) continue;
        message *m = &ms[i];
        int cur = -1, tap = -1;
        for (int a = 0; a < m->poll_answer_count; a++) {
            if (m->poll_answers[a].me) cur = a;
            if (m->poll_answers[a].id == answer_id) tap = a;
        }
        if (tap < 0) break;
        if (cur == tap) {  // tapping your choice clears the vote
            m->poll_answers[tap].me = false; m->poll_answers[tap].count--; m->poll_total--;
            send = -1;
        } else {
            if (cur >= 0) { m->poll_answers[cur].me = false;
                            m->poll_answers[cur].count--; m->poll_total--; }
            m->poll_answers[tap].me = true; m->poll_answers[tap].count++; m->poll_total++;
        }
        break;
    }
    snprintf(cid, sizeof(cid), "%s", store_open_channel());
    store_unlock();
    if (!cid[0]) return;
    struct act *a = calloc(1, sizeof(*a));
    if (!a) return;
    a->kind = 4; a->arg = send;
    snprintf(a->cid, sizeof(a->cid), "%s", cid);
    snprintf(a->mid, sizeof(a->mid), "%s", mid);
    spawn_act(a);
}

// toggle your reaction on a message: adjust the local count, then PUT/DELETE
// off-thread; emoji is the name (unicode) or "name:id" (custom)
static void toggle_reaction(const char *mid, const char *emoji, bool had_me)
{
    char cid[24] = "";
    store_lock();
    int mc = 0; message *ms = store_messages(&mc);
    for (int i = 0; i < mc && !cid[0]; i++) {
        if (strcmp(ms[i].id, mid) != 0) continue;
        for (int r = 0; r < ms[i].reaction_count; r++) {
            reaction *rc = &ms[i].reactions[r];
            char key[80];
            if (rc->emoji_id[0]) snprintf(key, sizeof(key), "%s:%s", rc->name, rc->emoji_id);
            else                 snprintf(key, sizeof(key), "%s", rc->name);
            if (strcmp(key, emoji) == 0) {
                rc->me = !had_me;
                rc->count += had_me ? -1 : 1;
                if (rc->count <= 0) {  // last reactor left -> drop the pill
                    memmove(rc, rc + 1, sizeof(reaction) * (ms[i].reaction_count - r - 1));
                    ms[i].reaction_count--;
                }
                break;
            }
        }
        snprintf(cid, sizeof(cid), "%s", store_open_channel());
    }
    store_touch();  // reaction change may reflow the block
    store_unlock();
    if (!cid[0]) return;
    struct act *a = calloc(1, sizeof(*a));
    if (!a) return;
    a->kind = 0; a->arg = had_me ? 0 : 1;  // remove if we already reacted
    snprintf(a->cid, sizeof(a->cid), "%s", cid);
    snprintf(a->mid, sizeof(a->mid), "%s", mid);
    snprintf(a->emoji, sizeof(a->emoji), "%s", emoji);
    spawn_act(a);
}

static int prof_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    char id[24]; snprintf(id, sizeof(id), "%s", s_prof_id);
    char gid[24]; snprintf(gid, sizeof(gid), "%s", s_prof_guild);
    char bio[256] = ""; unsigned accent = 0;
    discord_profile_extra extra; extra.n_guilds = 0; extra.n_roles = 0;
    discord_get_user_profile(id, gid, s_token, s_cacert, bio, sizeof(bio), &accent, &extra);
    // resolve role and mutual-guild ids to names via the store
    char roles[8][40]; unsigned rolecols[8]; int nroles = 0;
    char mutuals[8][96]; int nmut = 0;
    store_lock();
    for (int i = 0; i < extra.n_roles && nroles < 8; i++) {
        const char *rn = store_role_name(extra.role_ids[i]);
        if (rn && rn[0] && strcmp(rn, "@everyone") != 0) {
            rolecols[nroles] = store_role_color(extra.role_ids[i]);
            snprintf(roles[nroles++], 40, "%s", rn);
        }
    }
    for (int i = 0; i < extra.n_guilds && nmut < 8; i++) {
        guild *gg = store_find_guild(extra.guild_ids[i]);
        if (gg) snprintf(mutuals[nmut++], 96, "%s", gg->name);
    }
    store_unlock();
    // only apply if the popout still shows the same user
    if (s_prof_open && strcmp(id, s_prof_id) == 0) {
        snprintf(s_prof_bio, sizeof(s_prof_bio), "%s", bio);
        s_prof_accent = accent;
        snprintf(s_prof_banner, sizeof(s_prof_banner), "%s", extra.banner);
        for (int i = 0; i < nroles; i++) { snprintf(s_prof_roles[i], 40, "%s", roles[i]);
                                           s_prof_role_colors[i] = rolecols[i]; }
        s_prof_nroles = nroles;
        s_prof_n_role_ids = 0;
        for (int i = 0; i < extra.n_roles && s_prof_n_role_ids < 24; i++)
            snprintf(s_prof_role_ids[s_prof_n_role_ids++], 24, "%s", extra.role_ids[i]);
        for (int i = 0; i < nmut; i++) snprintf(s_prof_mutuals[i], 96, "%s", mutuals[i]);
        s_prof_nmut = nmut;
    }
    s_prof_loading = false;
    return sceKernelExitDeleteThread(0);
}

// block / unblock the profile's user (optimistic store update + off-thread REST)
struct blk { char id[24]; int block; };
static int block_worker(SceSize sz, void *p)
{
    (void)sz;
    struct blk *b = *(struct blk **)p;
    int code = b->block ? discord_friend_block(b->id, s_token, s_cacert)
                        : discord_friend_remove(b->id, s_token, s_cacert);
    console_dbgf("[ui] block %s -> %d", b->block ? "add" : "remove", code);
    free(b);
    return sceKernelExitDeleteThread(0);
}
// edit the personal note on the profile's user (IME -> PUT /users/@me/notes)
typedef struct {char uid[24],me[24],text[256],token[128],ca[256];} note_job;
static int s_note_busy,s_note_result;
static int note_worker(SceSize sz,void *arg){
    (void)sz;note_job j;memcpy(&j,arg,sizeof j);int rc=discord_set_note(j.uid,j.text,j.token,j.ca);
    if(rc>=200&&rc<300){store_lock();if(!strcmp(j.me,store_me_id()))store_set_note(j.uid,j.text);store_unlock();store_touch();}
    memset(j.token,0,sizeof j.token);__atomic_store_n(&s_note_result,rc?rc:-1,__ATOMIC_RELEASE);__atomic_store_n(&s_note_busy,0,__ATOMIC_RELEASE);return sceKernelExitDeleteThread(0);
}
static void profile_edit_note(void){
    if(!s_prof_id[0]||__atomic_load_n(&s_note_busy,__ATOMIC_ACQUIRE))return;
    note_job j={0};snprintf(j.uid,24,"%s",s_prof_id);snprintf(j.token,sizeof j.token,"%s",s_token);snprintf(j.ca,sizeof j.ca,"%s",s_cacert);
    char cur[256]="";store_lock();const char *nt=store_get_note(j.uid);if(nt)snprintf(cur,sizeof cur,"%s",nt);snprintf(j.me,24,"%s",store_me_id());store_unlock();
    if(!ime_get_text(TR("Note","Nota"),cur,j.text,sizeof j.text))return;
    SceUID th=sceKernelCreateThread("cl_note",note_worker,0x60,0x40000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);if(th<0)return;
    __atomic_store_n(&s_note_busy,1,__ATOMIC_RELEASE);if(sceKernelStartThread(th,sizeof j,&j)<0){sceKernelDeleteThread(th);__atomic_store_n(&s_note_busy,0,__ATOMIC_RELEASE);}
}
static void profile_toggle_block(void)
{
    if (!s_prof_id[0]) return;
    store_lock();
    bool blocked = store_is_blocked(s_prof_id);
    store_set_blocked(s_prof_id, !blocked);  // optimistic: hide/show now
    store_unlock();
    store_touch();
    struct blk *b = calloc(1, sizeof(*b));
    if (!b) return;
    snprintf(b->id, sizeof(b->id), "%s", s_prof_id);
    b->block = !blocked;
    SceUID th = sceKernelCreateThread("cl_block", block_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, sizeof(b), &b); else free(b);
}

// add-a-server modal (Create My Own / Join a Server)
static int  s_addserver_open;
static int  s_as_create_r[4], s_as_join_r[4],s_as_folder_r[3][4];  // modal button hit rects
static char s_join_code[64], s_new_guild_name[96];

// transient bottom-of-pane toast (e.g. join errors); set from any thread
static char    s_toast[160];
static int64_t s_toast_until;
static void folder_edit_local(int mode){
    folder_load();char gid[24]="",fid[32]="",name[96]="";unsigned color=0x5865f2;
    store_lock();int n=0;guild *gs=store_guilds(&n);if(s_guild>=0&&s_guild<n){snprintf(gid,24,"%s",gs[s_guild].id);const guild_folder_entry *e=effective_folder(gid);if(e){snprintf(fid,32,"%s",e->folder_id);snprintf(name,96,"%s",e->name);color=e->color;}}store_unlock();
    if(!gid[0]){set_toast(TR("Select a server first","Selecione um servidor primeiro"));return;}
    if(mode==2){folder_override(gid,"","",color);folder_save();return;}
    if(mode==1&&!fid[0]){set_toast(TR("Server has no folder","Servidor sem pasta"));return;}
    char next[96];if(!ime_get_text(mode==1?TR("Rename folder (local)","Renomear pasta (local)"):TR("Folder name (create or move)","Nome da pasta (criar ou mover)"),mode==1?name:"",next,sizeof next)||!next[0])return;
    if(mode==1){store_lock();for(int i=0;i<n;i++){const guild_folder_entry *e=effective_folder(gs[i].id);if(e&&!strcmp(e->folder_id,fid))folder_override(gs[i].id,fid,next,color);}store_unlock();}
    else{fid[0]=0;store_lock();for(int i=0;i<n;i++){const guild_folder_entry *e=effective_folder(gs[i].id);if(e&&e->folder_id[0]&&!strcasecmp(e->name,next)){snprintf(fid,32,"%s",e->folder_id);color=e->color;break;}}store_unlock();if(!fid[0]){unsigned h=2166136261u;for(const unsigned char *p=(const unsigned char*)next;*p;p++)h=(h^*p)*16777619u;snprintf(fid,32,"local-%08x",h);}folder_override(gid,fid,next,color);if(!folder_open(fid))folder_toggle(fid);}
    folder_save();
}
void browser_notify(const char *msg){set_toast(msg);}
static void set_toast(const char *msg)
{
    snprintf(s_toast, sizeof(s_toast), "%s", msg ? msg : "");
    s_toast_until = now_ms() + 5000;
}

// true while something on screen still animates (composer, menu, toast, typing
// dots); GIFs and new images are reported separately via imagecache_*
bool browser_wants_redraw(void)
{
    if(audio_player_visible())return true;
    char incoming[24];if(voice_incoming(incoming))return true;
    if(s_preview_until&&now_ms()<s_preview_until)return true;
    if(s_gain_dirty||__atomic_load_n(&s_send_done,__ATOMIC_ACQUIRE))return true;
    if(s_inbox_mode||s_friends_open||s_discover_open||s_settings_open||s_compose_active||voice_active()||voice_mic_test_active()||s_call_panel||s_pad_options)return true;
    store_lock();bool loading=store_msg_loading();store_unlock();if(loading)return true;
    if (s_menu)           return true;
    if (s_toast[0] && now_ms() < s_toast_until) return true;
    bool typing = false;
    store_lock();
    if (store_open_channel()[0] &&
        strcmp(store_typing_channel(), store_open_channel()) == 0 &&
        now_ms() - store_typing_at() < 9000) typing = true;
    store_unlock();
    return typing;
}

static int join_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    int code = discord_join_invite(s_join_code, s_token, s_cacert);
    console_dbgf("[ui] join invite '%s' -> %d", s_join_code, code);
    if (code == DISCORD_JOIN_CAPTCHA)
        set_toast(TR("Discord needs a captcha to join this server. Accept the invite from the official Discord app.","O Discord exige CAPTCHA. Aceite o convite no aplicativo oficial."));
    else if (code >= 200 && code < 300)
        set_toast(TR("Joined!","Entrou no servidor!"));
    else
        set_toast(TR("Couldn't join this server.","Não foi possível entrar no servidor."));
    return sceKernelExitDeleteThread(0);
}

static int srv_leave_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    int code = discord_leave_guild(s_srv_act_gid, s_token, s_cacert);
    console_dbgf("[ui] leave guild %s -> %d", s_srv_act_gid, code);
    if (code >= 200 && code < 300) {
        store_lock(); store_remove_guild(s_srv_act_gid); store_unlock();
        set_toast(TR("Left the server.","Você saiu do servidor."));
    } else set_toast(TR("Couldn't leave the server.","Não foi possível sair do servidor."));
    return sceKernelExitDeleteThread(0);
}
static int s_srv_mute_want;
static int srv_mute_worker(SceSize sz, void *p)
{
    (void)sz; (void)p; int muted = s_srv_mute_want;
    int code = discord_set_guild_muted(s_srv_act_gid, muted, s_token, s_cacert);
    set_toast(code >= 200 && code < 300 ? (muted ? TR("Server muted.","Servidor silenciado.") : TR("Server unmuted.","Servidor reativado."))
                                        : TR("Couldn't change mute.","Falha ao alterar o silêncio."));
    return sceKernelExitDeleteThread(0);
}
static int srv_invite_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    char code[40] = "";
    int rc = discord_create_invite(s_srv_act_cid, code, sizeof(code), s_token, s_cacert);
    if (rc == 200 && code[0]) { char msg[80]; snprintf(msg, sizeof(msg), TR("Invite created: discord.gg/%s","Convite criado: discord.gg/%s"), code);
        set_toast(msg); }
    else set_toast(TR("Couldn't create an invite (need Create Invite permission).","Sem permissão para criar convite."));
    return sceKernelExitDeleteThread(0);
}
static void srv_spawn(int (*fn)(SceSize, void *))
{
    SceUID th = sceKernelCreateThread("cl_srv", fn, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
}

// ISO8601 UTC timestamp `seconds` in the future (for member timeouts)
static void iso_utc_in(int seconds, char *out, size_t cap)
{
    SceDateTime dt; sceRtcGetCurrentClockUtc(&dt);
    SceRtcTick tick; sceRtcGetTick(&dt, &tick);
    tick.tick += (SceULong64)seconds * 1000000ULL;
    sceRtcSetTick(&dt, &tick);
    snprintf(out, cap, "%04u-%02u-%02uT%02u:%02u:%02u.000Z",
             dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
}
// moderation worker (kick/ban/timeout); target and action set before spawning
static int mod_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    int code = -1;
    if (s_mod_action == 1) code = discord_kick_member(s_mod_gid, s_mod_uid, s_token, s_cacert);
    else if (s_mod_action == 2) code = discord_ban_member(s_mod_gid, s_mod_uid, s_token, s_cacert);
    else if (s_mod_action == 3) { char iso[40]; iso_utc_in(300, iso, sizeof(iso));
        code = discord_timeout_member(s_mod_gid, s_mod_uid, iso, s_token, s_cacert); }
    const char *ok = s_mod_action == 1 ? TR("Member kicked.","Membro expulso.") :
                     s_mod_action == 2 ? TR("Member banned.","Membro banido.") : TR("Member timed out (5 min).","Membro suspenso (5 min).");
    set_toast(code >= 200 && code < 300 ? ok : TR("Action failed (check your permissions).","Falha na ação. Verifique as permissões."));
    return sceKernelExitDeleteThread(0);
}

static int prof_has_role(const char *rid)
{
    for (int i = 0; i < s_prof_n_role_ids; i++)
        if (strcmp(s_prof_role_ids[i], rid) == 0) return 1;
    return 0;
}
static int rolepick_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    int code = discord_member_role(s_rp_gid, s_rp_uid, s_rp_rid, s_rp_add, s_token, s_cacert);
    set_toast(code >= 200 && code < 300 ? (s_rp_add ? TR("Role added.","Cargo adicionado.") : TR("Role removed.","Cargo removido."))
                                        : TR("Couldn't change role (check permissions).","Não foi possível alterar o cargo."));
    return sceKernelExitDeleteThread(0);
}
// open (or create) a DM with s_msg_uid, then ask the UI thread to navigate to it
static int msg_open_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    char cid[24] = "";
    store_lock();
    int dn = 0; channel *dms = store_dms(&dn);
    for (int i = 0; i < dn; i++)
        if (strcmp(dms[i].recipient_id, s_msg_uid) == 0) { snprintf(cid, 24, "%s", dms[i].id); break; }
    store_unlock();
    if (!cid[0]) {
        discord_open_dm(s_msg_uid, cid, sizeof(cid), s_token, s_cacert);
        if (cid[0]) { store_lock(); store_add_dm(cid, s_msg_name, CH_DM, s_msg_av, s_msg_uid, ""); store_unlock(); }
    }
    if (cid[0]) {
        snprintf(s_open_dm_id, 24, "%s", cid);
        snprintf(s_open_dm_rid, 24, "%s", s_msg_uid);
        snprintf(s_open_dm_name, sizeof(s_open_dm_name), "%s", s_msg_name);
        snprintf(s_open_dm_av, 40, "%s", s_msg_av);
        s_open_dm_pending = 1;  // UI thread opens it next frame
    } else set_toast(TR("Couldn't open a DM.","Não foi possível abrir a conversa."));
    return sceKernelExitDeleteThread(0);
}

// Discord permission bits for gating actions
#define PERM_CREATE_INVITE   (1ull << 0)
#define PERM_MANAGE_MESSAGES (1ull << 13)
#define PERM_KICK          (1ull << 1)
#define PERM_BAN           (1ull << 2)
#define PERM_MANAGE_ROLES  (1ull << 28)
#define PERM_MODERATE      (1ull << 40)

// first visible text channel of a guild (for creating an invite)
static const char *first_text_channel(const guild *g)
{
    if (!g) return NULL;
    for (int i = 0; i < g->channel_count; i++)
        if (is_text_channel(g->channels[i].type) && !g->channels[i].hidden)
            return g->channels[i].id;
    return NULL;
}
static int create_guild_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    int code = discord_create_guild(s_new_guild_name, s_token, s_cacert);
    console_dbgf("[ui] create guild '%s' -> %d", s_new_guild_name, code);
    return sceKernelExitDeleteThread(0);
}
// "Join a Server": parse the trailing invite code and POST it
static void add_server_join(void)
{
    char in[128];
    if (!ime_get_text(TR("Invite link or code","Link ou código do convite"), "", in, sizeof(in)) || !in[0]) return;
    const char *code = in, *slash = in;
    for (const char *q = in; *q; q++) if (*q == '/') slash = q + 1;
    if (slash != in) code = slash;
    char clean[64]; int k = 0;
    for (const char *q = code; *q && k < 63 && *q != '?' && *q != '#' && *q != ' '; q++)
        clean[k++] = *q;
    clean[k] = '\0';
    if (!clean[0]) return;
    snprintf(s_join_code, sizeof(s_join_code), "%s", clean);
    SceUID th = sceKernelCreateThread("cl_join", join_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
}
// "Create My Own": name a new server, POST /guilds
static void add_server_create(void)
{
    char name[96];
    if (!ime_get_text(TR("Server name","Nome do servidor"), "", name, sizeof(name)) || !name[0]) return;
    snprintf(s_new_guild_name, sizeof(s_new_guild_name), "%s", name);
    SceUID th = sceKernelCreateThread("cl_mkguild", create_guild_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
}

#define MAX_FWD 80
static int  s_forward_open;
static char s_fwd_src_cid[24], s_fwd_src_mid[24];
static int  s_fwd_scroll, s_fwd_max, s_fwd_n;
static char s_fwd_id[MAX_FWD][24], s_fwd_name[MAX_FWD][80];
static int  s_fwd_is_dm[MAX_FWD];
static int  s_fwd_hit_y0[MAX_FWD], s_fwd_hit_y1[MAX_FWD];
static void open_forward(const char *src_cid, const char *src_mid)
{
    snprintf(s_fwd_src_cid, sizeof(s_fwd_src_cid), "%s", src_cid);
    snprintf(s_fwd_src_mid, sizeof(s_fwd_src_mid), "%s", src_mid);
    s_fwd_n = 0; s_fwd_scroll = 0; s_picker_sel=0;
    store_lock();
    // DMs first, then the current guild's visible text channels
    int dn = 0; channel *dms = store_dms(&dn);
    for (int i = 0; i < dn && s_fwd_n < MAX_FWD; i++) {
        snprintf(s_fwd_id[s_fwd_n], 24, "%s", dms[i].id);
        snprintf(s_fwd_name[s_fwd_n], 80, "%s", dms[i].name);
        s_fwd_is_dm[s_fwd_n] = 1; s_fwd_n++;
    }
    guild *g = store_find_guild(s_cur_guild_id);
    if (g) for (int i = 0; i < g->channel_count && s_fwd_n < MAX_FWD; i++) {
        channel *c = &g->channels[i];
        if (c->hidden || c->type == CH_CATEGORY || c->type == CH_VOICE) continue;
        if (!is_listed_channel(c->type)) continue;
        snprintf(s_fwd_id[s_fwd_n], 24, "%s", c->id);
        snprintf(s_fwd_name[s_fwd_n], 80, "%s", c->name);
        s_fwd_is_dm[s_fwd_n] = 0; s_fwd_n++;
    }
    store_unlock();
    s_forward_open = 1;
}
static void forward_to(int idx)
{
    if (idx < 0 || idx >= s_fwd_n) return;
    struct act *a = calloc(1, sizeof(*a));
    if (a) {
        a->kind = 6;
        snprintf(a->cid, 24, "%s", s_fwd_id[idx]);  // destination
        snprintf(a->emoji, sizeof(a->emoji), "%s", s_fwd_src_cid);  // source ch
        snprintf(a->mid, 24, "%s", s_fwd_src_mid);
        spawn_act(a);
    }
    s_forward_open = 0;
}

// a discord.gg link renders as a tile (icon, name, splash, counts, Join/Go);
// invite metadata is fetched async and cached by code
#define MAX_INV_CACHE 16
struct inv_entry { char code[40]; discord_invite info; volatile int state; };  // 0 empty 1 fetching 2 done 3 fail
static struct inv_entry s_invites[MAX_INV_CACHE];
struct inv_req { char code[40]; };
static int inv_worker(SceSize sz, void *p)
{
    (void)sz;
    struct inv_req *r = *(struct inv_req **)p;
    discord_invite info;
    int http = discord_get_invite(r->code, &info, s_token, s_cacert);
    for (int i = 0; i < MAX_INV_CACHE; i++)
        if (s_invites[i].state == 1 && strcmp(s_invites[i].code, r->code) == 0) {
            if (http == 200) { s_invites[i].info = info; s_invites[i].state = 2; }
            else s_invites[i].state = 3;
            break;
        }
    free(r);
    return sceKernelExitDeleteThread(0);
}
static struct inv_entry *inv_get(const char *code)
{
    for (int i = 0; i < MAX_INV_CACHE; i++)
        if (s_invites[i].state && strcmp(s_invites[i].code, code) == 0) return &s_invites[i];
    for (int i = 0; i < MAX_INV_CACHE; i++)
        if (s_invites[i].state == 0) {
            snprintf(s_invites[i].code, sizeof(s_invites[i].code), "%s", code);
            s_invites[i].state = 1;
            struct inv_req *r = calloc(1, sizeof(*r));
            if (r) {
                snprintf(r->code, sizeof(r->code), "%s", code);
                SceUID th = sceKernelCreateThread("cl_inv", inv_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
                if (th >= 0) sceKernelStartThread(th, sizeof(r), &r);
                else { free(r); s_invites[i].state = 0; }
            }
            return &s_invites[i];
        }
    return NULL;
}

// the "@" button opens this picker; choosing a member opens the IME prefilled
// with a <@id> mention
#define MAX_MENTION 200
static int  s_mention_open, s_mention_scroll, s_mention_max, s_mention_n;
static char s_mention_id[MAX_MENTION][24], s_mention_name[MAX_MENTION][64];
static char s_mention_av[MAX_MENTION][40];
static int  s_mention_hit_y0[MAX_MENTION], s_mention_hit_y1[MAX_MENTION];
static void open_mention_picker(void)
{
    s_mention_n = 0; s_mention_scroll = 0; s_picker_sel=0;
    store_lock();
    int mc = 0; member_row *ms = store_members(&mc);
    for (int i = 0; i < mc && s_mention_n < MAX_MENTION; i++) {
        if (ms[i].is_group || !ms[i].id[0]) continue;
        snprintf(s_mention_id[s_mention_n], 24, "%s", ms[i].id);
        snprintf(s_mention_name[s_mention_n], 64, "%s", ms[i].text);
        snprintf(s_mention_av[s_mention_n], 40, "%s", ms[i].avatar);
        s_mention_n++;
    }
    if(!s_mention_n&&s_have_open&&s_open_ch.type==CH_DM&&s_open_ch.recipient_id[0]){
        snprintf(s_mention_id[0],24,"%s",s_open_ch.recipient_id);
        snprintf(s_mention_name[0],64,"%s",s_open_ch.name);
        snprintf(s_mention_av[0],40,"%s",s_open_ch.avatar);s_mention_n=1;
    }
    store_unlock();
    s_mention_open = 1;
}
static void mention_pick(int idx)
{
    if (idx < 0 || idx >= s_mention_n) return;
    s_mention_open = 0;
    char init[40];
    snprintf(init, sizeof(init), "<@%s> ", s_mention_id[idx]);
    compose_with(init);
}

// open the profile popout for a message author (name/avatar shown immediately,
// bio/accent fetched in the background)
static void open_profile(const char *id, const char *name, const char *avatar)
{
    if (!id || !id[0]) return;
    snprintf(s_prof_id, sizeof(s_prof_id), "%s", id);
    snprintf(s_prof_name, sizeof(s_prof_name), "%s", name ? name : "");
    snprintf(s_prof_avatar, sizeof(s_prof_avatar), "%s", avatar ? avatar : "");
    snprintf(s_prof_guild, sizeof(s_prof_guild), "%s", s_cur_guild_id);
    s_prof_bio[0] = '\0'; s_prof_banner[0]=0; s_prof_accent = 0;
    s_prof_nroles = 0; s_prof_nmut = 0; s_prof_mod_arm = 0;
    s_modal_kind=0;s_prof_open = true; s_prof_loading = true;
    SceUID th = sceKernelCreateThread("cl_prof", prof_worker, 0x60, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL); else s_prof_loading = false;
}

static int me_prof_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    char bio[256] = ""; unsigned accent = 0;
    discord_profile_extra ex; ex.n_guilds = 0; ex.n_roles = 0; ex.banner[0] = '\0';
    discord_get_user_profile(store_me_id(), "", s_token, s_cacert,
                             bio, sizeof(bio), &accent, &ex);
    snprintf(s_me_bio, sizeof(s_me_bio), "%s", bio);
    s_me_accent = accent;
    snprintf(s_me_banner, sizeof(s_me_banner), "%s", ex.banner);
    s_me_loading = false;
    return sceKernelExitDeleteThread(0);
}
static void open_settings(void)
{
    s_settings_open = true;
    settings_select_page(0);
    s_set_scroll=0;
    if(s_me_loading)return;
    s_me_bio[0] = '\0'; s_me_accent = 0; s_me_loading = true;
    SceUID th = sceKernelCreateThread("cl_me", me_prof_worker, 0x60, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if(th>=0&&sceKernelStartThread(th,0,NULL)>=0)return;
    if(th>=0)sceKernelDeleteThread(th);s_me_loading=false;
}
// account edits: change display name / avatar (PATCH /users/@me)
static char s_new_name[96], s_new_avatar_path[1024];
static int set_name_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    console_dbgf("[ui] set name -> %d", discord_set_global_name(s_new_name, s_token, s_cacert));
    return sceKernelExitDeleteThread(0);
}
static int set_avatar_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    console_dbgf("[ui] set avatar -> %d", discord_set_avatar(s_new_avatar_path, s_token, s_cacert));
    return sceKernelExitDeleteThread(0);
}
static void settings_edit_name(void)
{
    char n[96];
    if (!ime_get_text(TR("Display name","Nome de exibição"), store_me_name(), n, sizeof(n)) || !n[0]) return;
    snprintf(s_new_name, sizeof(s_new_name), "%s", n);
    SceUID th = sceKernelCreateThread("cl_setname", set_name_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
}
static void settings_change_avatar(void)
{
    char path[1024];
    if (!photo_pick(path, sizeof(path))) return;  // hardware-only dialog
    snprintf(s_new_avatar_path, sizeof(s_new_avatar_path), "%s", path);
    SceUID th = sceKernelCreateThread("cl_setav", set_avatar_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
}
// main.c polls this each frame; returns true once, then clears the request
bool browser_wants_logout(void)
{
    if (!s_logout_req) return false;
    s_logout_req = false;
    return true;
}

static int       s_accounts_open;
static account_t s_accounts[ACCOUNTS_MAX];
static int       s_accounts_n;
static int       s_acc_hit_y0[ACCOUNTS_MAX], s_acc_hit_y1[ACCOUNTS_MAX];
static int       s_acc_add_r[4];
static char      s_switch_tok[128];  // set -> main switches to this token
static int       s_add_account_req;  // set -> main starts a fresh QR login
bool browser_pending_switch(char *out, size_t out_cap)
{
    if (!s_switch_tok[0]) return false;
    snprintf(out, out_cap, "%s", s_switch_tok);
    s_switch_tok[0] = '\0';
    return true;
}
bool browser_wants_add_account(void)
{
    if (!s_add_account_req) return false;
    s_add_account_req = false;
    return true;
}
static void open_accounts(void)
{
    s_accounts_n = accounts_load(s_accounts, ACCOUNTS_MAX);
    s_accounts_open = 1;
}
static void accounts_pick(int idx)
{
    if (idx < 0 || idx >= s_accounts_n) return;
    // ignore a tap on the currently-active account
    if (store_me_id()[0] && strcmp(s_accounts[idx].id, store_me_id()) == 0) {
        s_accounts_open = 0; s_settings_open = 0; return;
    }
    snprintf(s_switch_tok, sizeof(s_switch_tok), "%s", s_accounts[idx].token);
    s_accounts_open = 0; s_settings_open = 0;
}
static int forum_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    channel tmp[MAX_FORUM];
    int n = discord_get_active_threads(s_forum_gid, s_forum_id, tmp, MAX_FORUM,
                                       s_token, s_cacert);
    if (n < 0) n = 0;
    if (s_forum_view) { for (int i = 0; i < n; i++) s_forum[i] = tmp[i];
                        s_forum_n = n; }
    s_forum_loading = false;
    return sceKernelExitDeleteThread(0);
}
static void open_forum(const channel *c)
{
    store_lock();recent_save();store_set_open_channel(c->id);store_clear_messages();store_set_msg_loading(false);s_fetch_pending=false;store_unlock();
    s_forum_view = true; s_forum_n = 0; s_forum_scroll = 0; s_forum_loading = true;
    s_forum_status[0] = '\0';
    snprintf(s_forum_id, sizeof(s_forum_id), "%s", c->id);
    snprintf(s_forum_gid, sizeof(s_forum_gid), "%s", s_cur_guild_id);
    if (s_forum_loading) {
        SceUID th = sceKernelCreateThread("cl_forum", forum_worker, 0x60, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
        if (th >= 0) sceKernelStartThread(th, 0, NULL); else s_forum_loading = false;
    }
}

// open the New Post form (fetches the forum's tags first)
static void new_forum_post(void)
{
    if (!s_forum_id[0]) return;
    s_np_title[0] = '\0'; s_np_content[0] = '\0'; s_np_tagsel = -1;
    s_forum_status[0] = '\0';
    int nt = discord_get_forum_tags(s_forum_id, s_np_tag_ids, s_np_tag_names,
                                    MAX_FTAGS, s_token, s_cacert);
    s_np_ntags = nt > 0 ? nt : 0;
    s_np_tag_required = (s_np_ntags > 0);  // forums with tags usually require one
    s_np_open = true;
}

// submit the New Post form: validate, POST, refresh on success
static void np_submit(void)
{
    if (!s_np_title[0]) { snprintf(s_forum_status, sizeof(s_forum_status), TR("Enter a title","Digite um título")); return; }
    if (s_np_tag_required && s_np_tagsel < 0) {
        snprintf(s_forum_status, sizeof(s_forum_status), TR("Pick a tag","Escolha uma etiqueta")); return; }
    const char *tag = (s_np_tagsel >= 0) ? s_np_tag_ids[s_np_tagsel] : NULL;
    int code = discord_create_forum_post(s_forum_id, s_np_title, s_np_content, tag,
                                         s_token, s_cacert);
    console_dbgf("[ui] new forum post -> %d", code);
    if (code >= 200 && code < 300) {
        s_np_open = false;
        snprintf(s_forum_status, sizeof(s_forum_status), TR("Post created","Publicação criada"));
        s_forum_n = 0; s_forum_loading = true;  // refresh the post list
        SceUID th = sceKernelCreateThread("cl_forum", forum_worker, 0x60, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
        if (th >= 0) sceKernelStartThread(th, 0, NULL); else s_forum_loading = false;
    } else {
        snprintf(s_forum_status, sizeof(s_forum_status), TR("Failed (%d)","Falhou (%d)"), code);
    }
}

// presence rank for online-first ordering (1 online, 2 idle, 3 dnd, else offline)
static int friend_prank(int st) { return st == 1 ? 0 : st == 2 ? 1 : st == 3 ? 2 : 3; }
// group: incoming requests first, then friends, then outgoing
static int friend_group(int type) { return type == 3 ? 0 : type == 1 ? 1 : 2; }
static int friends_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    static discord_relationship tmp[FRIEND_PAGE_MAX];
    int n = discord_get_relationships(tmp, FRIEND_PAGE_MAX, s_token, s_cacert);
    if(n<0){__atomic_store_n(&s_friend_load_error,1,__ATOMIC_RELEASE);__atomic_store_n(&s_friends_loading,false,__ATOMIC_RELEASE);return sceKernelExitDeleteThread(0);}
    __atomic_store_n(&s_friend_load_error,0,__ATOMIC_RELEASE);
    // sort: group (incoming/friends/outgoing), then online-first, then name
    store_lock();
    for (int i = 1; i < n; i++) {
        discord_relationship key = tmp[i];
        int kg = friend_group(key.type), kr = friend_prank(store_member_status(key.id));
        int j = i - 1;
        while (j >= 0) {
            int jg = friend_group(tmp[j].type), jr = friend_prank(store_member_status(tmp[j].id));
            if (jg < kg) break;
            if (jg == kg && (jr < kr || (jr == kr && strcasecmp(tmp[j].name, key.name) <= 0))) break;
            tmp[j + 1] = tmp[j]; j--;
        }
        tmp[j + 1] = key;
    }
    memcpy(s_friends,tmp,n*sizeof *tmp);s_friends_n=n;
    store_unlock();
    __atomic_store_n(&s_friends_loading,false,__ATOMIC_RELEASE);
    return sceKernelExitDeleteThread(0);
}
static void open_friends(void)
{
    s_group_mode=0;
    s_friends_open=true;s_friend_tab=0;s_friend_filter=0;s_friend_query[0]=0;s_friends_scroll=0;
    refresh_friends();
}
static void refresh_friends(void)
{
    if(__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE))return;
    __atomic_store_n(&s_friend_result_ready,0,__ATOMIC_RELEASE);__atomic_store_n(&s_friends_loading,true,__ATOMIC_RELEASE);
    SceUID th = sceKernelCreateThread("cl_friends", friends_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if(th>=0&&sceKernelStartThread(th,0,NULL)>=0)return;
    if(th>=0)sceKernelDeleteThread(th);__atomic_store_n(&s_friends_loading,false,__ATOMIC_RELEASE);
}
// friend-request actions run off-thread, then refetch the list
struct friend_act { int kind; char id[24]; char username[80]; };  // 0 accept 1 remove 2 add
static int friend_act_worker(SceSize sz, void *p)
{
    (void)sz;
    struct friend_act *a = *(struct friend_act **)p;
    int code = -1;
    if (a->kind == 0)      code = discord_friend_accept(a->id, s_token, s_cacert);
    else if (a->kind == 1) code = discord_friend_remove(a->id, s_token, s_cacert);
    else if (a->kind == 2) code = discord_friend_add(a->username, s_token, s_cacert);
    else if (a->kind == 3) code = discord_friend_accept(a->id,s_token,s_cacert);
    console_dbgf("[ui] friend act %d -> %d", a->kind, code);
    if(a->kind>=2){__atomic_store_n(&s_friend_result,code,__ATOMIC_RELAXED);__atomic_store_n(&s_friend_result_ready,1,__ATOMIC_RELEASE);}
    free(a);
    // refresh the list; keep last known rows if the refresh fails
    static discord_relationship tmp[FRIEND_PAGE_MAX];
    int n = discord_get_relationships(tmp, FRIEND_PAGE_MAX, s_token, s_cacert);
    if(n<0){__atomic_store_n(&s_friends_loading,false,__ATOMIC_RELEASE);return sceKernelExitDeleteThread(0);}
    store_lock();
    for (int i = 1; i < n; i++) {
        discord_relationship key = tmp[i];
        int kg = friend_group(key.type), kr = friend_prank(store_member_status(key.id));
        int j = i - 1;
        while (j >= 0) {
            int jg = friend_group(tmp[j].type), jr = friend_prank(store_member_status(tmp[j].id));
            if (jg < kg) break;
            if (jg == kg && (jr < kr || (jr == kr && strcasecmp(tmp[j].name, key.name) <= 0))) break;
            tmp[j + 1] = tmp[j]; j--;
        }
        tmp[j + 1] = key;
    }
    memcpy(s_friends,tmp,n*sizeof *tmp);s_friends_n=n;
    store_unlock();
    __atomic_store_n(&s_friends_loading,false,__ATOMIC_RELEASE);
    return sceKernelExitDeleteThread(0);
}
static void friend_act(int kind, const char *id, const char *username)
{
    if(__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE))return;
    struct friend_act *a = calloc(1, sizeof(*a));
    if (!a) return;
    a->kind = kind;
    if (id) snprintf(a->id, sizeof(a->id), "%s", id);
    if (username) snprintf(a->username, sizeof(a->username), "%s", username);
    __atomic_store_n(&s_friends_loading,true,__ATOMIC_RELEASE);
    SceUID th = sceKernelCreateThread("cl_friendact", friend_act_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if(th>=0&&sceKernelStartThread(th,sizeof a,&a)>=0)return;
    if(th>=0)sceKernelDeleteThread(th);free(a);__atomic_store_n(&s_friends_loading,false,__ATOMIC_RELEASE);
}
typedef struct{char ids[9][24],me[24],token[128],ca[256],name[80];int count;} group_job;
static int group_worker(SceSize sz,void *arg){
    (void)sz;group_job j;memcpy(&j,arg,sizeof j);char cid[24]="";int rc=discord_create_group_dm(j.ids,j.count,cid,sizeof cid,j.token,j.ca);
    memset(j.token,0,sizeof j.token);if(rc>=200&&rc<300&&cid[0]){store_lock();if(!strcmp(j.me,store_me_id())){if(!store_find_channel(cid))store_add_dm(cid,j.name,CH_GROUP_DM,"","","");snprintf(s_group_open_id,24,"%s",cid);snprintf(s_group_owner,24,"%s",j.me);}store_unlock();store_touch();}
    __atomic_store_n(&s_group_result,cid[0]?rc:(rc>=200&&rc<300?-1:rc?rc:-1),__ATOMIC_RELEASE);__atomic_store_n(&s_group_busy,0,__ATOMIC_RELEASE);return sceKernelExitDeleteThread(0);
}
static void group_start(void){if(__atomic_load_n(&s_group_busy,__ATOMIC_ACQUIRE)||__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE))return;s_group_mode=1;s_group_sel=s_group_count=0;}
static int group_friend_count(void){int n=0;for(int i=0;i<s_friends_n;i++)if(s_friends[i].type==1)n++;return n;}
static int group_friend_at(int idx){for(int i=0;i<s_friends_n;i++)if(s_friends[i].type==1&&idx--==0)return i;return -1;}
static int group_selected(const char *id){for(int i=0;i<s_group_count;i++)if(!strcmp(s_group_ids[i],id))return i;return -1;}
static void group_toggle(void){int i=group_friend_at(s_group_sel);if(i<0)return;const char *id=s_friends[i].id;int j=group_selected(id);if(j>=0){memmove(s_group_ids+j,s_group_ids+j+1,(s_group_count-j-1)*sizeof s_group_ids[0]);s_group_count--;}else if(s_group_count<9)snprintf(s_group_ids[s_group_count++],24,"%s",id);}
static void group_submit(void){
    if(s_group_count<2||__atomic_load_n(&s_group_busy,__ATOMIC_ACQUIRE))return;
    group_job j={0};j.count=s_group_count;memcpy(j.ids,s_group_ids,sizeof j.ids);snprintf(j.me,24,"%s",store_me_id());snprintf(j.token,sizeof j.token,"%s",s_token);snprintf(j.ca,sizeof j.ca,"%s",s_cacert);
    for(int k=0;k<j.count;k++)for(int i=0;i<s_friends_n;i++)if(!strcmp(s_friends[i].id,j.ids[k])){size_t n=strlen(j.name);snprintf(j.name+n,sizeof j.name-n,"%s%s",n?", ":"",s_friends[i].name);break;}
    SceUID th=sceKernelCreateThread("cl_group",group_worker,0x60,0x40000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);if(th<0)return;__atomic_store_n(&s_group_busy,1,__ATOMIC_RELEASE);
    if(sceKernelStartThread(th,sizeof j,&j)<0){sceKernelDeleteThread(th);__atomic_store_n(&s_group_busy,0,__ATOMIC_RELEASE);}
}
static void group_input(unsigned pressed){if(pressed&SCE_CTRL_CIRCLE){s_group_mode=0;return;}if(__atomic_load_n(&s_group_busy,__ATOMIC_ACQUIRE))return;int n=group_friend_count();if((pressed&SCE_CTRL_UP)&&s_group_sel>0)s_group_sel--;if((pressed&SCE_CTRL_DOWN)&&s_group_sel+1<n)s_group_sel++;if(pressed&SCE_CTRL_CROSS)group_toggle();if(pressed&SCE_CTRL_START)group_submit();}
static void group_draw(void){
    ui_rect(0,0,SCREEN_W,SCREEN_H,COL_CHAT);ui_text_bold(24,20,FS_TITLE,COL_TEXT_BRIGHT,TR("New private group","Novo grupo privado"));
    char count[96];snprintf(count,sizeof count,TR("Select 2-9 friends (%d selected)","Selecione de 2 a 9 amigos (%d selecionados)"),s_group_count);ui_text(24,62,FS_SMALL,COL_TEXT_MUTED,count);
    int n=group_friend_count(),first=s_group_sel/7*7;
    for(int i=first;i<n&&i<first+7;i++){int idx=group_friend_at(i),y=96+(i-first)*52;discord_relationship *f=&s_friends[idx];int marked=group_selected(f->id)>=0;ui_rounded_rect(24,y,912,46,8,i==s_group_sel?COL_SELECTED:COL_ELEVATED);ui_text_bold_clip(44,y+12,FS_BODY,COL_TEXT_BRIGHT,f->name,820);ui_text(890,y+12,FS_BODY,marked?COL_GREEN:COL_TEXT_MUTED,marked?"[X]":"[ ]");}
    ui_rounded_rect(680,470,256,48,8,s_group_count>=2?COL_BLURPLE:COL_ELEVATED);ui_text_bold_clip(696,484,FS_BODY,COL_WHITE,__atomic_load_n(&s_group_busy,__ATOMIC_ACQUIRE)?TR("Creating...","Criando..."):TR("Create (START)","Criar (START)"),224);ui_text_clip(24,484,FS_SMALL,COL_TEXT_MUTED,TR("X: select | Circle: back","X: selecionar | Círculo: voltar"),630);
}
static void friend_edit(int mode){
    if(inlinekbd_active())return;
    if(inlinekbd_open_login(mode==1?s_friend_query:s_friend_add_name,false,mode==1?100:72))s_friend_edit=mode;
    else set_toast(TR("Keyboard unavailable","Teclado indisponível"));
}
static void refresh_known(void){
    s_known_n=0;s_known_scroll=0;
    const char *q=s_friend_add_name;while(*q==' '||*q=='@')q++;
    store_lock();s_known_n=store_search_known_users(q,s_known,24);store_unlock();
}
static void add_friend_prompt(void){s_friend_tab=1;refresh_known();__atomic_store_n(&s_friend_result_ready,0,__ATOMIC_RELEASE);}
static int friend_match(const discord_relationship *f,const char *q){
    if(*q&&!istrstr(f->name,q)&&!istrstr(f->username,q))return 0;
    if(s_friend_filter==1)return f->type==1&&store_member_status(f->id)>0;
    if(s_friend_filter==2)return f->type==1;
    if(s_friend_filter==3)return f->type==3||f->type==4;
    return 1;
}
static void friend_submit(void){
    if(__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE))return;
    char *u=s_friend_add_name;
    while(*u==' '||*u=='@')u++;
    if(!*u)return;
    __atomic_store_n(&s_friend_result_ready,0,__ATOMIC_RELEASE);
    friend_act(2,NULL,u);
}
// ask before removing a friend / cancelling / ignoring a request
static void confirm_friend_remove(int idx)
{
    if (idx < 0 || idx >= s_friends_n) return;
    int t = s_friends[idx].type; const char *nm = s_friends[idx].name;
    if (t == 4)      { snprintf(s_confirm_msg, sizeof(s_confirm_msg), TR("Cancel your friend request to %s?","Cancelar pedido de amizade para %s?"), nm);
                       snprintf(s_confirm_yes, sizeof(s_confirm_yes), TR("Cancel Request","Cancelar pedido")); }
    else if (t == 3) { snprintf(s_confirm_msg, sizeof(s_confirm_msg), TR("Ignore the friend request from %s?","Ignorar pedido de amizade de %s?"), nm);
                       snprintf(s_confirm_yes, sizeof(s_confirm_yes), TR("Ignore","Ignorar")); }
    else             { snprintf(s_confirm_msg, sizeof(s_confirm_msg), TR("Remove %s from your friends?","Remover %s dos seus amigos?"), nm);
                       snprintf(s_confirm_yes, sizeof(s_confirm_yes), TR("Remove","Remover")); }
    snprintf(s_confirm_fid, sizeof(s_confirm_fid), "%s", s_friends[idx].id);
    s_confirm_open = 1;
}
// tapping a friend opens the existing DM if any, else their profile
static void open_friend(const discord_relationship *f)
{
    channel dm; bool have = false;
    store_lock();
    int dn = 0; channel *dms = store_dms(&dn);
    for (int i = 0; i < dn; i++)
        if (strcmp(dms[i].recipient_id, f->id) == 0) { dm = dms[i]; have = true; break; }
    store_unlock();
    s_friends_open = false;
    if (have) { s_guild = -1; open_channel(&dm); }
    else open_profile(f->id, f->name, f->avatar);
}

static int search_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    static message tmp[MAX_SEARCH];
    int n = discord_search_messages(s_search_is_guild, s_search_gid, s_search_q, tmp, MAX_SEARCH,
                                    s_token, s_cacert);
    if (n < 0) n = 0;
    if (s_search_open) { for (int i = 0; i < n; i++) s_search_res[i] = tmp[i];
                         s_search_n = n; }
    s_search_loading = false;
    return sceKernelExitDeleteThread(0);
}
// case-insensitive substring match (ASCII)
static bool istrstr(const char *hay, const char *needle)
{
    if (!needle[0]) return false;
    for (; *hay; hay++) {
        const char *h = hay, *n = needle;
        while (*h && *n) {
            char a = *h, b = *n;
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            h++; n++;
        }
        if (!*n) return true;
    }
    return false;
}
// matching users for the query: loaded guild members + DM recipients,
// deduped by user id
static bool suser_have(const char *id)
{
    if (!id || !id[0]) return false;
    for (int i = 0; i < s_suser_n; i++)
        if (strcmp(s_susers[i].id, id) == 0) return true;
    return false;
}
static void collect_search_users(const char *q)
{
    s_suser_n = 0;
    store_lock();
    int mc = 0; member_row *mr = store_members(&mc);
    for (int i = 0; i < mc && s_suser_n < MAX_SUSERS; i++) {
        if (mr[i].is_group || suser_have(mr[i].id)) continue;
        if (istrstr(mr[i].text, q)) {
            suser *u = &s_susers[s_suser_n++];
            snprintf(u->id, 24, "%s", mr[i].id);
            snprintf(u->name, 80, "%s", mr[i].text);
            snprintf(u->avatar, 40, "%s", mr[i].avatar);
        }
    }
    int dn = 0; channel *dms = store_dms(&dn);
    for (int i = 0; i < dn && s_suser_n < MAX_SUSERS; i++) {
        if (suser_have(dms[i].recipient_id)) continue;
        if (istrstr(dms[i].name, q)) {
            suser *u = &s_susers[s_suser_n++];
            snprintf(u->id, 24, "%s", dms[i].recipient_id);
            snprintf(u->name, 80, "%s", dms[i].name);
            snprintf(u->avatar, 40, "%s", dms[i].avatar);
        }
    }
    store_unlock();
}
static void open_search(void)
{
    if(!s_have_open||s_search_loading)return;
    char q[128];
    if (!ime_get_text(TR("Search messages","Buscar mensagens"), "", q, sizeof(q)) || !q[0]) return;
    snprintf(s_search_q, sizeof(s_search_q), "%s", q);
    s_search_is_guild=s_open_gid[0]!=0;
    snprintf(s_search_gid,sizeof s_search_gid,"%s",s_search_is_guild?s_open_gid:s_open_ch.id);
    collect_search_users(q);
    s_search_sel=0;s_search_open = true; s_search_n = 0; s_search_loading = true; s_search_scroll = 0;
    SceUID th = sceKernelCreateThread("cl_search", search_worker, 0x60, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL); else s_search_loading = false;
}
static void jump_to_message(const char *cid, const char *mid)
{
    channel pc; bool found = false;
    store_lock();
    channel *c = store_find_channel(cid);
    if (c) { pc = *c; found = true; }
    store_unlock();
    if (!found) return;
    snprintf(s_jump_to, sizeof(s_jump_to), "%s", mid);
    open_channel(&pc);
}

static void preview_pump(void){store_notice n;store_lock();int got=store_notice_take(&n);store_unlock();if(got){s_preview=n;s_preview_until=now_ms()+6000;}}
static void draw_preview(void){if(!s_preview_until||now_ms()>=s_preview_until)return;int x=SCREEN_W-330,y=58;ui_rounded_rect(x,y,320,80,10,COL_ELEVATED);ui_rect(x+2,y+10,3,60,COL_BLURPLE);ui_text_bold_clip(x+14,y+9,FS_SMALL,COL_TEXT_BRIGHT,s_preview.author,270);pi_draw(PI_X,x+300,y+18,18,COL_TEXT_MUTED);ui_text_clip(x+14,y+34,FS_SMALL,COL_TEXT_MUTED,s_preview.preview,292);ui_text_clip(x+14,y+58,FS_TINY,COL_BLURPLE,TR("Tap to open message","Toque para abrir a mensagem"),292);}
static void preview_open(void){char cid[24],mid[24];snprintf(cid,24,"%s",s_preview.cid);snprintf(mid,24,"%s",s_preview.mid);s_preview_until=0;channel copy;bool found=false;store_lock();int n=0;guild *gs=store_guilds(&n);for(int i=0;i<n&&!found;i++)for(int j=0;j<gs[i].channel_count;j++){channel *c=&gs[i].channels[j];if(!c->hidden&&!strcmp(c->id,cid)){copy=*c;found=true;s_guild=i;snprintf(s_cur_guild_id,24,"%s",gs[i].id);break;}}if(!found){channel *c=store_find_channel(cid);if(c&&!c->hidden&&(c->type==CH_DM||c->type==CH_GROUP_DM)){copy=*c;found=true;s_guild=-1;s_cur_guild_id[0]=0;}}store_unlock();if(found){s_pending_open=false;s_side_scroll=0;snprintf(s_jump_to,24,"%s",mid);open_channel(&copy);}}

// Local per-account favorites and read-state inbox. Snapshot only visible
// channel metadata; no extra REST traffic, no cache of private message text.
typedef struct {char id[24],name[80],server[96];int mentions;bool unread;} inbox_row;
static inbox_row inbox_rows[512];static int inbox_n,inbox_sel;
static unsigned long long inbox_refresh;
static void favorites_path(char out[128]){snprintf(out,128,"ux0:data/discord/account/favorites/%s.bin",s_fav_user);}
static void favorites_load(void){
    const char *uid=store_me_id();if(!uid||!*uid||strspn(uid,"0123456789")!=strlen(uid)||!strcmp(uid,s_fav_user))return;
    snprintf(s_fav_user,sizeof s_fav_user,"%s",uid);s_fav_n=0;char path[128];favorites_path(path);
    SceUID fd=sceIoOpen(path,SCE_O_RDONLY,0);if(fd<0)return;
    int n=sceIoRead(fd,s_fav_ids,sizeof s_fav_ids);sceIoClose(fd);
    if(n<0||n%(int)sizeof s_fav_ids[0])return;
    s_fav_n=n/sizeof s_fav_ids[0];for(int i=0;i<s_fav_n;i++)s_fav_ids[i][23]=0;
}
static bool favorite_has(const char *id){for(int i=0;i<s_fav_n;i++)if(!strcmp(s_fav_ids[i],id))return true;return false;}
static void favorites_toggle(const char *cid){
    favorites_load();if(!s_fav_user[0]||!cid||!*cid)return;
    int i=0;for(;i<s_fav_n;i++)if(!strcmp(cid,s_fav_ids[i]))break;
    if(i<s_fav_n){memmove(s_fav_ids+i,s_fav_ids+i+1,(s_fav_n-i-1)*sizeof s_fav_ids[0]);s_fav_n--;set_toast(TR("Removed from favorites","Removido dos favoritos"));}
    else if(s_fav_n<MAX_FAV){snprintf(s_fav_ids[s_fav_n++],24,"%s",cid);set_toast(TR("Added to favorites","Adicionado aos favoritos"));}
    char path[128],tmp[144];favorites_path(path);snprintf(tmp,sizeof tmp,"%s.tmp",path);
    SceUID fd=sceIoOpen(tmp,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0600);
    if(fd>=0){int bytes=s_fav_n*sizeof s_fav_ids[0];int n=sceIoWrite(fd,s_fav_ids,bytes);sceIoSyncByFd(fd,0);sceIoClose(fd);if(n==bytes&&sceIoRename(tmp,path)>=0)sceIoSync("ux0:",0);}
    inbox_refresh=0;
}
static void inbox_add(const channel *c,const char *server){
    if(c->hidden||c->type==CH_CATEGORY||c->type==CH_VOICE||inbox_n>=512)return;
    if(s_inbox_mode==2?!favorite_has(c->id):s_inbox_filter?c->mentions<=0:!c->unread&&c->mentions<=0)return;
    inbox_row *r=&inbox_rows[inbox_n++];snprintf(r->id,24,"%s",c->id);snprintf(r->name,80,"%s",c->name);snprintf(r->server,96,"%s",server);r->mentions=c->mentions;r->unread=c->unread;
}
static void inbox_scan(void){
    favorites_load();unsigned long long now=now_ms();if(inbox_refresh&&now-inbox_refresh<500)return;
    inbox_refresh=now;inbox_n=0;store_lock();int n=0;channel *dm=store_dms(&n);
    if(s_inbox_mode!=3)for(int i=0;i<n;i++)inbox_add(&dm[i],TR("Direct messages","Mensagens diretas"));
    guild *gs=store_guilds(&n);for(int i=0;i<n&&inbox_n<512;i++){if(s_inbox_mode==3&&strcmp(gs[i].id,s_inbox_guild))continue;for(int j=0;j<gs[i].channel_count&&inbox_n<512;j++)inbox_add(&gs[i].channels[j],gs[i].name);}
    store_unlock();if(inbox_sel>=inbox_n)inbox_sel=inbox_n>0?inbox_n-1:0;
    int visible=s_inbox_mode==1?3:6;int max=inbox_n>visible?inbox_n-visible:0;if(s_inbox_scroll>max)s_inbox_scroll=max;if(s_inbox_scroll<0)s_inbox_scroll=0;
}
static void inbox_open(int mode){notification_reset();s_inbox_mode=mode;s_inbox_filter=mode==3;snprintf(s_inbox_guild,sizeof s_inbox_guild,"%s",mode==3?s_cur_guild_id:"");s_inbox_scroll=inbox_sel=0;inbox_refresh=0;inbox_scan();}
static void inbox_go(int index){
    if(index<0||index>=inbox_n)return;char id[24];snprintf(id,sizeof id,"%s",inbox_rows[index].id);
    channel copy;bool found=false;int gi=-1;store_lock();int n=0;guild *gs=store_guilds(&n);
    for(int i=0;i<n&&!found;i++)for(int j=0;j<gs[i].channel_count;j++)if(!strcmp(gs[i].channels[j].id,id)&&!gs[i].channels[j].hidden){copy=gs[i].channels[j];gi=i;found=true;break;}
    if(!found){channel *c=store_find_channel(id);if(c&&!c->hidden&&(c->type==CH_DM||c->type==CH_GROUP_DM)){copy=*c;found=true;}}
    if(found){s_guild=gi;snprintf(s_cur_guild_id,sizeof s_cur_guild_id,"%s",gi>=0?gs[gi].id:"");}
    store_unlock();if(found){s_inbox_mode=0;s_pending_open=false;s_side_scroll=0;open_channel(&copy);}
}
static void inbox_input(unsigned p){
    if(p&(SCE_CTRL_CIRCLE|SCE_CTRL_RTRIGGER)){s_inbox_mode=0;return;}if((p&SCE_CTRL_TRIANGLE)&&s_inbox_mode!=3){s_inbox_filter=!s_inbox_filter;inbox_refresh=0;inbox_scan();}
    if((p&SCE_CTRL_UP)&&inbox_sel>0)inbox_sel--;if((p&SCE_CTRL_DOWN)&&inbox_sel+1<inbox_n)inbox_sel++;
    if(inbox_sel<s_inbox_scroll)s_inbox_scroll=inbox_sel;if(inbox_sel>=s_inbox_scroll+6)s_inbox_scroll=inbox_sel-5;
    if(p&SCE_CTRL_CROSS)inbox_go(inbox_sel);
    if((p&SCE_CTRL_SQUARE)&&inbox_sel<inbox_n)favorites_toggle(inbox_rows[inbox_sel].id);
}
static void inbox_touch(int x,int y,int dy,bool tap){
    if(tap&&y<60&&x>=900){s_inbox_mode=0;return;}
    if(tap&&y>=60&&y<108){if(s_inbox_mode==1){s_inbox_filter=x>=480;inbox_refresh=0;inbox_scan();}return;}
    if(!tap){if(dy>8)s_inbox_scroll--;if(dy<-8)s_inbox_scroll++;int max=inbox_n>6?inbox_n-6:0;if(s_inbox_scroll<0)s_inbox_scroll=0;if(s_inbox_scroll>max)s_inbox_scroll=max;return;}
    if(y>=112&&y<508){int i=s_inbox_scroll+(y-112)/66;if(i>=inbox_n)return;if(x>850)favorites_toggle(inbox_rows[i].id);else inbox_go(i);}
}
static void draw_inbox(void){
    inbox_scan();ui_rect(0,0,SCREEN_W,SCREEN_H,COL_CHAT);ui_rect(0,0,SCREEN_W,60,COL_TOPBAR);
    ui_text_bold(24,14,FS_TITLE,COL_TEXT_BRIGHT,s_inbox_mode==3?TR("Server mentions","Menções do servidor"):s_inbox_mode==1?TR("Inbox","Notificações"):TR("Favorites","Favoritos"));pi_draw(PI_X,930,30,26,COL_TEXT_MUTED);
    if(s_inbox_mode==1){ui_rounded_rect(20,65,448,40,8,s_inbox_filter?COL_ELEVATED:COL_BLURPLE);ui_rounded_rect(492,65,448,40,8,s_inbox_filter?COL_BLURPLE:COL_ELEVATED);ui_text(36,72,FS_BODY,COL_WHITE,TR("Unread","Não lidas"));ui_text(508,72,FS_BODY,COL_WHITE,TR("Mentions","Menções"));}
    else if(s_inbox_mode==3)ui_text_clip(24,72,FS_SMALL,COL_TEXT_MUTED,TR("Channels with unread mentions; X opens channel","Canais com menções não lidas; X abre o canal"),912);
    else ui_text_clip(24,72,FS_SMALL,COL_TEXT_MUTED,TR("Use the star in a conversation to add a favorite.","Use a estrela na conversa para adicionar um favorito."),912);
    if(!inbox_n)ui_text(24,138,FS_BODY,COL_TEXT_MUTED,TR("Nothing here yet","Nada por aqui ainda"));
    for(int j=0;j<6;j++){int i=s_inbox_scroll+j;if(i>=inbox_n)break;inbox_row *r=&inbox_rows[i];int y=112+j*66;
        ui_rounded_rect(20,y,920,60,9,i==inbox_sel?COL_SELECTED:COL_ELEVATED);ui_text_bold_clip(36,y+4,FS_BODY,COL_TEXT_BRIGHT,r->name,710);ui_text_clip(36,y+31,FS_SMALL,COL_TEXT_MUTED,r->server,700);
        if(r->mentions>0){char b[16];snprintf(b,sizeof b,"%d",r->mentions);ui_text_bold(790,y+18,FS_BODY,COL_RED,b);}
        pi_draw(favorite_has(r->id)?PI_STAR_FILL:PI_STAR,888,y+30,24,favorite_has(r->id)?COL_BLURPLE:COL_TEXT_MUTED);
    }
    ui_text_clip(24,514,FS_TINY,COL_TEXT_MUTED,TR("X: open  Square: favorite  Circle: close","X: abrir  Quadrado: favorito  Círculo: fechar"),912);
}


#define ND_W 344
#define ND_X (SCREEN_W-ND_W)
#define ND_TOP 94
#define ND_ROW 46
#define NF_TOP 282
#define NF_BOT (SCREEN_H-28)
typedef struct {member_row m;char activity[128];} nd_friend;
static nd_friend nd_f[MAX_FRIENDS];
static int nd_n,nd_online,nd_scroll,nd_sel,nd_focus;
static int nd_y[MAX_FRIENDS],nd_h[MAX_FRIENDS];
static char nd_exp[24];
static unsigned long long nd_at;
static void notification_reset(void){nd_n=nd_online=nd_scroll=nd_sel=nd_focus=0;nd_exp[0]=0;nd_at=0;}
static void nd_scan(void){
    unsigned long long now=now_ms();if(nd_at&&now-nd_at<750)return;nd_at=now;
    char selected[24]="";if(nd_sel<nd_n)snprintf(selected,sizeof selected,"%s",nd_f[nd_sel].m.id);
    nd_n=nd_online=0;store_lock();int n=0;member_row *fr=store_friends(&n);
    static int status[MAX_FRIENDS];if(n>MAX_FRIENDS)n=MAX_FRIENDS;
    for(int i=0;i<n;i++)status[i]=store_member_status(fr[i].id);
    for(int pass=0;pass<2;pass++)for(int i=0;i<n;i++){
        int st=status[i];if((st>0)!=(pass==0))continue;
        nd_friend *f=&nd_f[nd_n++];f->m=fr[i];f->m.status=st;
        const char *act=st>0?store_member_activity(fr[i].id):NULL;
        snprintf(f->activity,sizeof f->activity,"%s",act?act:"");if(st>0)nd_online++;
    }
    store_unlock();if(nd_sel>=nd_n)nd_sel=nd_n?nd_n-1:0;
    for(int i=0;i<nd_n;i++)if(selected[0]&&!strcmp(selected,nd_f[i].m.id)){nd_sel=i;break;}
    if(nd_scroll>=nd_n)nd_scroll=nd_n?nd_n-1:0;
}
static int nd_height(int i){return !strcmp(nd_exp,nd_f[i].m.id)?122:48;}
static void nd_follow(void){
    if(nd_sel<nd_scroll)nd_scroll=nd_sel;
    while(nd_scroll<nd_sel){int y=NF_TOP;for(int i=nd_scroll;i<=nd_sel;i++)y+=nd_height(i);if(y<=NF_BOT)break;nd_scroll++;}
}
static void nd_expand(int i){
    if(i<0||i>=nd_n)return;nd_sel=i;
    if(!strcmp(nd_exp,nd_f[i].m.id))nd_exp[0]=0;else snprintf(nd_exp,sizeof nd_exp,"%s",nd_f[i].m.id);
    nd_follow();
}
static void nd_profile(int i){
    if(i<0||i>=nd_n)return;member_row m=nd_f[i].m;s_inbox_mode=0;open_profile(m.id,m.text,m.avatar);
}
static void notification_input(unsigned p){
    if(p&(SCE_CTRL_RTRIGGER|SCE_CTRL_CIRCLE)){s_inbox_mode=0;return;}
    if(p&(SCE_CTRL_START|SCE_CTRL_SELECT)){s_inbox_mode=0;open_friends();return;}
    inbox_scan();nd_scan();
    if(p&SCE_CTRL_TRIANGLE){s_inbox_filter=!s_inbox_filter;inbox_refresh=0;inbox_sel=s_inbox_scroll=0;inbox_scan();}
    if(p&SCE_CTRL_DOWN){if(nd_focus){if(nd_sel+1<nd_n)nd_sel++;}else if(inbox_sel+1<inbox_n)inbox_sel++;else nd_focus=1;}
    if(p&SCE_CTRL_UP){if(nd_focus){if(nd_sel>0)nd_sel--;else nd_focus=0;}else if(inbox_sel>0)inbox_sel--;}
    if(inbox_sel<s_inbox_scroll)s_inbox_scroll=inbox_sel;if(inbox_sel>=s_inbox_scroll+3)s_inbox_scroll=inbox_sel-2;
    nd_follow();
    if(p&SCE_CTRL_CROSS){if(nd_focus)nd_expand(nd_sel);else inbox_go(inbox_sel);}
    if(p&SCE_CTRL_SQUARE){if(nd_focus)nd_profile(nd_sel);else if(inbox_sel<inbox_n)favorites_toggle(inbox_rows[inbox_sel].id);}
}
static void notification_touch(int x,int y,int dy,bool tap){
    if(x<ND_X){if(tap)s_inbox_mode=0;return;}
    if(!tap){
        if(y<NF_TOP){int max=inbox_n>3?inbox_n-3:0;if(dy>8)s_inbox_scroll--;if(dy<-8)s_inbox_scroll++;if(s_inbox_scroll<0)s_inbox_scroll=0;if(s_inbox_scroll>max)s_inbox_scroll=max;inbox_sel=s_inbox_scroll;}
        else{if(dy>8&&nd_scroll>0)nd_scroll--;if(dy<-8&&nd_scroll+1<nd_n)nd_scroll++;nd_sel=nd_scroll;}return;
    }
    if(y<48&&x>SCREEN_W-48){s_inbox_mode=0;return;}
    if(y>=50&&y<88){s_inbox_filter=x>=ND_X+ND_W/2;inbox_sel=s_inbox_scroll=0;inbox_refresh=0;inbox_scan();return;}
    if(y>=ND_TOP&&y<ND_TOP+3*ND_ROW){int i=s_inbox_scroll+(y-ND_TOP)/ND_ROW;inbox_go(i);return;}
    if(y>=236&&y<NF_TOP){if(x>=SCREEN_W-114){s_inbox_mode=0;open_friends();}else nd_focus=1;return;}
    for(int i=0;i<nd_n;i++)if(nd_h[i]&&y>=nd_y[i]&&y<nd_y[i]+nd_h[i]){
        nd_focus=1;nd_sel=i;
        if(!strcmp(nd_exp,nd_f[i].m.id)&&y>=nd_y[i]+94)nd_profile(i);else nd_expand(i);return;
    }
}
static void draw_notification_panel(void){
    inbox_scan();nd_scan();
    int x=ND_X;ui_rect(x-2,0,2,SCREEN_H,COL_DIVIDER);ui_rect(x,0,ND_W,SCREEN_H,COL_SIDEBAR);
    ui_text_bold(x+12,12,FS_HEADER,COL_TEXT_BRIGHT,TR("Inbox","Notificações"));pi_draw(PI_X,SCREEN_W-24,25,22,COL_TEXT_MUTED);
    int w=(ND_W-30)/2;
    ui_rounded_rect(x+10,50,w,36,7,s_inbox_filter?COL_ELEVATED:COL_BLURPLE);
    ui_rounded_rect(x+20+w,50,w,36,7,s_inbox_filter?COL_BLURPLE:COL_ELEVATED);
    ui_text_clip(x+19,59,FS_SMALL,COL_WHITE,TR("Unread","Não lidas"),w-18);
    ui_text_clip(x+29+w,59,FS_SMALL,COL_WHITE,TR("Mentions","Menções"),w-18);
    if(!inbox_n)ui_text_clip(x+12,115,FS_SMALL,COL_TEXT_MUTED,TR("No notifications","Sem notificações"),ND_W-24);
    for(int j=0;j<3;j++){int i=s_inbox_scroll+j;if(i>=inbox_n)break;int y=ND_TOP+j*ND_ROW;inbox_row *r=&inbox_rows[i];
        ui_rounded_rect(x+8,y,ND_W-16,42,7,!nd_focus&&i==inbox_sel?COL_SELECTED:COL_ELEVATED);
        ui_text_bold_clip(x+16,y+2,FS_SMALL,COL_TEXT_BRIGHT,r->name,ND_W-65);
        ui_text_clip(x+16,y+22,FS_TINY,COL_TEXT_MUTED,r->server,ND_W-65);
        if(r->mentions){char b[16];snprintf(b,sizeof b,"%d",r->mentions);ui_text_bold(x+ND_W-44,y+10,FS_SMALL,COL_RED,b);}
    }
    ui_rect(x,235,ND_W,1,COL_DIVIDER);char title[64];snprintf(title,sizeof title,TR("Friends - %d online","Amigos - %d online"),nd_online);
    ui_text_bold_clip(x+12,248,FS_SMALL,COL_TEXT_BRIGHT,title,ND_W-130);
    ui_rounded_rect(SCREEN_W-114,242,104,32,7,COL_ELEVATED);ui_text_clip(SCREEN_W-106,249,FS_TINY,COL_TEXT_BRIGHT,TR("Manage","Gerenciar"),88);
    memset(nd_h,0,sizeof nd_h);int y=NF_TOP;
    for(int i=nd_scroll;i<nd_n;i++){nd_friend *f=&nd_f[i];int h=nd_height(i);if(y+h>NF_BOT)break;nd_y[i]=y;nd_h[i]=h;
        unsigned bg=nd_focus&&i==nd_sel?COL_SELECTED:COL_ELEVATED;
        ui_rounded_rect(x+8,y,ND_W-16,h-4,7,bg);char url[160]="";
        if(f->m.avatar[0])snprintf(url,sizeof url,"https://cdn.discordapp.com/avatars/%s/%s.png?size=64",f->m.id,f->m.avatar);
        draw_avatar(x+30,y+21,16,url,f->m.text,COL_BLURPLE);draw_status_dot(x+42,y+33,f->m.status>0?f->m.status:0,bg);
        ui_text_bold_clip(x+53,y+3,FS_SMALL,COL_TEXT_BRIGHT,f->m.text,ND_W-91);
        const char *status=f->m.status==1?TR("Online","Online"):f->m.status==2?TR("Idle","Ausente"):f->m.status==3?TR("Do not disturb","Não perturbe"):TR("Offline","Offline");
        ui_text_clip(x+53,y+24,FS_TINY,COL_TEXT_MUTED,f->activity[0]?f->activity:status,ND_W-91);
        pi_draw(PI_CARET_RIGHT,SCREEN_W-25,y+22,16,COL_TEXT_MUTED);
        if(h>48){
            ui_text_clip(x+18,y+48,FS_SMALL,COL_TEXT_MUTED,status,ND_W-36);
            ui_text_clip(x+18,y+69,FS_SMALL,COL_TEXT_BRIGHT,f->activity[0]?f->activity:TR("No shared activity","Sem atividade compartilhada"),ND_W-36);
            ui_text_bold_clip(x+18,y+96,FS_SMALL,COL_BLURPLE,TR("View profile","Ver perfil"),ND_W-36);
        }y+=h;
    }
    if(!nd_n)ui_text_clip(x+12,NF_TOP+10,FS_SMALL,COL_TEXT_MUTED,TR("No friends","Sem amigos"),ND_W-24);
    ui_text_clip(x+12,SCREEN_H-22,FS_TINY,COL_TEXT_MUTED,TR("R / O: close   SELECT: friends","R / O: fechar   SELECT: amigos"),ND_W-24);
}

// fetch the open channel's threads (via /threads/search) for the Threads modal
static int thr_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    channel tmp[MAX_THR];
    int n = discord_get_active_threads("", s_thr_cid, tmp, MAX_THR, s_token, s_cacert);
    if (n < 0) n = 0;
    if (s_thr_open) { for (int i = 0; i < n; i++) s_thr[i] = tmp[i]; s_thr_n = n; }
    s_thr_loading = false;
    return sceKernelExitDeleteThread(0);
}
static void open_threads(void)
{
    if (!s_have_open || !s_open_ch.id[0]) return;
    if (s_thr_loading) { s_thr_open = true; return; }
    snprintf(s_thr_cid, sizeof(s_thr_cid), "%s", s_open_ch.id);
    s_thr_sel=0;s_thr_open = true; s_thr_n = 0; s_thr_loading = true;
    SceUID th = sceKernelCreateThread("cl_thr", thr_worker, 0x60, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL); else s_thr_loading = false;
}

static int pins_worker(SceSize sz, void *p)
{
    (void)sz; (void)p;
    static message tmp[MAX_PINS];
    int n = discord_get_pins(s_pins_cid, tmp, MAX_PINS, s_token, s_cacert);
    if (n < 0) n = 0;
    if (s_pins_open) { for (int i = 0; i < n; i++) s_pins[i] = tmp[i];
                       s_pins_count = n; }
    s_pins_loading = false;
    return sceKernelExitDeleteThread(0);
}
static void open_pins(void)
{
    const channel *c = selected_channel();
    if (!c) return;
    if (s_pins_loading) { s_pins_open = true; return; }  // fetch already running
    snprintf(s_pins_cid, sizeof(s_pins_cid), "%s", c->id);
    s_pin_sel=0;s_pins_open = true; s_pins_count = 0; s_pins_loading = true;
    SceUID th = sceKernelCreateThread("cl_pins", pins_worker, 0x60, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL); else s_pins_loading = false;
}

// edit your bio via the on-screen keyboard, then PATCH it;
// updates the shown bio on success
static void edit_bio(void)
{
    char buf[256];
    if (ime_get_text(TR("Bio","Biografia"), s_me_bio, buf, sizeof(buf))) {
        int code = discord_set_bio(buf, s_token, s_cacert);
        if (code >= 200 && code < 300) snprintf(s_me_bio, sizeof(s_me_bio), "%s", buf);
        console_dbgf("[ui] set bio -> %d", code);
    }
}

static void store_msg_content(const char *mid, char *out, size_t cap)
{
    out[0] = '\0';
    store_lock();
    int mc = 0; message *ms = store_messages(&mc);
    for (int i = 0; i < mc; i++)
        if (strcmp(ms[i].id, mid) == 0) { snprintf(out, cap, "%s", ms[i].content); break; }
    store_unlock();
}

// quick reactions row (shown first); tap the last cell to expand to the full grid
static const char *k_react[6] = {
    "\xF0\x9F\x91\x8D", "\xE2\x9D\xA4\xEF\xB8\x8F", "\xF0\x9F\x98\x82",
    "\xF0\x9F\x98\xAE", "\xF0\x9F\x98\xA2", "\xF0\x9F\x99\x8F"
};
static int s_emoji_scroll;  // full-grid scroll offset (px)

// full reaction picker set (common emoji, drawn as a scrollable grid)
static const char *k_emoji[] = {
    "\xF0\x9F\x98\x80", "\xF0\x9F\x98\x83", "\xF0\x9F\x98\x84", "\xF0\x9F\x98\x81", "\xF0\x9F\x98\x86", "\xF0\x9F\x98\x85",
    "\xF0\x9F\x98\x82", "\xF0\x9F\xA4\xA3", "\xF0\x9F\x98\x8A", "\xF0\x9F\x98\x87", "\xF0\x9F\x99\x82", "\xF0\x9F\x99\x83",
    "\xF0\x9F\x98\x89", "\xF0\x9F\x98\x8C", "\xF0\x9F\x98\x8D", "\xF0\x9F\xA5\xB0", "\xF0\x9F\x98\x98", "\xF0\x9F\x98\x8B",
    "\xF0\x9F\x98\x9B", "\xF0\x9F\x98\x9C", "\xF0\x9F\xA4\xAA", "\xF0\x9F\x98\x8E", "\xF0\x9F\xA4\xA9", "\xF0\x9F\xA5\xB3",
    "\xF0\x9F\x98\x8F", "\xF0\x9F\x98\x92", "\xF0\x9F\x98\x9E", "\xF0\x9F\x98\x94", "\xF0\x9F\x98\x9F", "\xF0\x9F\x98\x95",
    "\xF0\x9F\x99\x81", "\xF0\x9F\x98\xA3", "\xF0\x9F\x98\x96", "\xF0\x9F\x98\xAB", "\xF0\x9F\x98\xA9", "\xF0\x9F\xA5\xBA",
    "\xF0\x9F\x98\xA2", "\xF0\x9F\x98\xAD", "\xF0\x9F\x98\xA4", "\xF0\x9F\x98\xA0", "\xF0\x9F\x98\xA1", "\xF0\x9F\xA4\xAC",
    "\xF0\x9F\xA4\xAF", "\xF0\x9F\x98\xB3", "\xF0\x9F\xA5\xB5", "\xF0\x9F\xA5\xB6", "\xF0\x9F\x98\xB1", "\xF0\x9F\x98\xA8",
    "\xF0\x9F\x98\xB0", "\xF0\x9F\x98\xA5", "\xF0\x9F\xA4\x97", "\xF0\x9F\xA4\x94", "\xF0\x9F\xA4\xAD", "\xF0\x9F\xA4\xAB",
    "\xF0\x9F\xA4\xA5", "\xF0\x9F\x98\xB6", "\xF0\x9F\x98\x90", "\xF0\x9F\x98\x91", "\xF0\x9F\x98\xAC", "\xF0\x9F\x99\x84",
    "\xF0\x9F\x98\xAF", "\xF0\x9F\x98\xA6", "\xF0\x9F\x98\xAE", "\xF0\x9F\x98\xB2", "\xF0\x9F\xA5\xB1", "\xF0\x9F\x98\xB4",
    "\xF0\x9F\xA4\xA4", "\xF0\x9F\x98\xAA", "\xF0\x9F\x98\xB5", "\xF0\x9F\xA4\x90", "\xF0\x9F\xA5\xB4", "\xF0\x9F\xA4\xA2",
    "\xF0\x9F\xA4\xAE", "\xF0\x9F\xA4\xA7", "\xF0\x9F\x98\xB7", "\xF0\x9F\xA4\x92", "\xF0\x9F\xA4\x95", "\xF0\x9F\x91\x8D",
    "\xF0\x9F\x91\x8E", "\xF0\x9F\x91\x8C", "\xE2\x9C\x8C\xEF\xB8\x8F", "\xF0\x9F\xA4\x9E", "\xF0\x9F\xA4\x9F", "\xF0\x9F\xA4\x98",
    "\xF0\x9F\xA4\x99", "\xF0\x9F\x91\x88", "\xF0\x9F\x91\x89", "\xF0\x9F\x91\x86", "\xF0\x9F\x91\x87", "\xE2\x9C\x8B",
    "\xF0\x9F\xA4\x9A", "\xF0\x9F\x96\x96", "\xF0\x9F\x91\x8B", "\xF0\x9F\xA4\x9D", "\xF0\x9F\x99\x8F", "\xF0\x9F\x92\xAA",
    "\xE2\x9D\xA4\xEF\xB8\x8F", "\xF0\x9F\xA7\xA1", "\xF0\x9F\x92\x9B", "\xF0\x9F\x92\x9A", "\xF0\x9F\x92\x99", "\xF0\x9F\x92\x9C",
    "\xF0\x9F\x96\xA4", "\xF0\x9F\xA4\x8D", "\xF0\x9F\xA4\x8E", "\xF0\x9F\x92\x94", "\xF0\x9F\x92\x95", "\xF0\x9F\x92\x9E",
    "\xF0\x9F\x92\x93", "\xF0\x9F\x92\x97", "\xF0\x9F\x92\x96", "\xF0\x9F\x92\x98", "\xF0\x9F\x92\x9D", "\xF0\x9F\x94\xA5",
    "\xE2\xAD\x90", "\xF0\x9F\x8C\x9F", "\xE2\x9C\xA8", "\xE2\x9A\xA1", "\xF0\x9F\x92\xAF", "\xE2\x9C\x85",
    "\xE2\x9D\x8C", "\xE2\x9D\x93", "\xE2\x9D\x97", "\xF0\x9F\x8E\x89", "\xF0\x9F\x8E\x8A", "\xF0\x9F\x8E\x81",
    "\xF0\x9F\x91\x80", "\xF0\x9F\x92\x80", "\xF0\x9F\xA4\xA1", "\xF0\x9F\x91\xBB", "\xF0\x9F\x92\xA9",
};
#define K_EMOJI_N ((int)(sizeof(k_emoji) / sizeof(k_emoji[0])))
#define EMOJI_COLS 9
#define EMOJI_CELL 54
#define EMOJI_VISROWS 6

// perform action row `sel` of the open menu
static void open_forward(const char *src_cid, const char *src_mid);
// action-menu items in display order; draw_action_menu builds s_menu_acts[]
// and menu_do dispatches on it
enum { ACT_REACT, ACT_REPLY, ACT_THREAD, ACT_FORWARD, ACT_PIN, ACT_COPY, ACT_COPYLINK,
       ACT_PUBLISH, ACT_EDIT, ACT_DELETE, ACT_AUDIO, ACT_DOWNLOAD, ACT_BOT };
static int s_menu_acts[14];
static int menu_has_download(void){int found=0,n=0;store_lock();message *ms=store_messages(&n);for(int i=0;i<n;i++)if(!strcmp(ms[i].id,s_act_msg)){found=ms[i].has_attachments;break;}store_unlock();return found;}
static int menu_audio_attachment(char *url,char *name){int found=0,n=0;store_lock();message *ms=store_messages(&n);for(int i=0;i<n;i++)if(!strcmp(ms[i].id,s_act_msg)&&ms[i].has_audio){if(url)snprintf(url,600,"%s",ms[i].video_url);if(name)snprintf(name,96,"%s",ms[i].file_name);found=1;break;}store_unlock();return found;}
static bot_components s_bot;
static char s_bot_mid[24],s_bot_cid[24],s_bot_gid[24];
static int s_bot_index=-1,s_bot_scroll;
static unsigned s_bot_selected;
static int s_bot_busy;
typedef struct {bot_components bot;char mid[24],cid[24],gid[24],session[64],token[128],ca[256];int index;unsigned selected;} bot_job;
static int bot_menu_available(void){
 int n=0,found=0;store_lock();message *ms=store_messages(&n);for(int i=0;i<n;i++)if(!strcmp(ms[i].id,s_act_msg)){found=ms[i].bot.count>0;break;}store_unlock();return found;
}
static void bot_menu_open(void){
 int n=0,found=0;store_lock();message *ms=store_messages(&n);for(int i=0;i<n;i++)if(!strcmp(ms[i].id,s_act_msg)&&ms[i].bot.count){s_bot=ms[i].bot;snprintf(s_bot_mid,sizeof s_bot_mid,"%s",ms[i].id);snprintf(s_bot_cid,sizeof s_bot_cid,"%s",ms[i].channel_id[0]?ms[i].channel_id:s_open_ch.id);found=1;break;}store_unlock();
 if(!found){s_menu=0;set_toast(TR("Controls unavailable; refresh the channel","Controles indisponiveis; atualize o canal"));return;}snprintf(s_bot_gid,sizeof s_bot_gid,"%s",s_cur_guild_id);
 s_bot_index=-1;s_bot_scroll=0;s_menu=4;s_menu_sel=0;s_menu_rows=s_bot.count;
}
static int bot_worker(SceSize sz,void *p){
 (void)sz;bot_job *j=*(bot_job**)p;int rc=discord_component_submit(j->cid,j->gid,j->mid,&j->bot,j->index,j->selected,j->session,j->token,j->ca);
 console_logf("[bot] interaction HTTP=%d",rc);volatile char *v=j->token;for(unsigned k=0;k<sizeof j->token;k++)v[k]=0;free(j);
 __atomic_store_n(&s_act_result,rc,__ATOMIC_RELAXED);__atomic_store_n(&s_act_done,3,__ATOMIC_RELEASE);__atomic_store_n(&s_bot_busy,0,__ATOMIC_RELEASE);return sceKernelExitDeleteThread(0);
}
static void bot_send(int index,unsigned selected){
 if(__atomic_exchange_n(&s_bot_busy,1,__ATOMIC_ACQ_REL)){set_toast(TR("Interaction busy","Interacao ocupada"));return;}
 bot_job *j=calloc(1,sizeof *j);if(!j)goto fail;
 int n=0,ok=0;store_lock();message *ms=store_messages(&n);
 for(int k=0;k<n;k++)if(!strcmp(ms[k].id,s_bot_mid)&&!strcmp(store_open_channel(),s_bot_cid)&&!memcmp(&ms[k].bot,&s_bot,sizeof s_bot)){ok=1;break;}
 store_unlock();
 if(!ok||!gateway_session_copy(j->session,sizeof j->session)){free(j);goto fail;}
 j->bot=s_bot;j->index=index;j->selected=selected;snprintf(j->mid,sizeof j->mid,"%s",s_bot_mid);snprintf(j->cid,sizeof j->cid,"%s",s_bot_cid);snprintf(j->gid,sizeof j->gid,"%s",s_bot_gid);snprintf(j->token,sizeof j->token,"%s",s_token);snprintf(j->ca,sizeof j->ca,"%s",s_cacert);
 SceUID th=sceKernelCreateThread("cl_bot_click",bot_worker,0x60,0x40000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
 if(th>=0&&sceKernelStartThread(th,sizeof j,&j)>=0){s_menu=0;set_toast(TR("Interaction processing","Interacao em processamento"));return;}
 if(th>=0)sceKernelDeleteThread(th);volatile char *v=j->token;for(unsigned k=0;k<sizeof j->token;k++)v[k]=0;free(j);
fail:__atomic_store_n(&s_bot_busy,0,__ATOMIC_RELEASE);set_toast(TR("Interaction unavailable; reopen controls","Interacao indisponivel; reabra os controles"));
}
static void bot_menu_pick(int index){
 if(index<0||index>=s_menu_rows)return;
 if(s_bot_index<0){bot_control *c=&s_bot.controls[index];if(c->disabled)return;
  if(c->type==2){if(c->style==5){int rc=clipboard_set_utf8(c->url);s_menu=0;set_toast(rc>=0?TR("Link copied","Link copiado"):TR("Copy failed","Falha ao copiar"));}else bot_send(index,0);return;}
  s_bot_index=index;s_bot_selected=0;for(int k=0;k<c->count;k++)if(s_bot.values[c->first+k].selected)s_bot_selected|=1u<<k;
  s_menu_sel=0;s_bot_scroll=0;s_menu_rows=c->count+1;return;
 }
 bot_control *c=&s_bot.controls[s_bot_index];
 if(index==c->count){int n=__builtin_popcount(s_bot_selected);if(n>=c->min&&n<=c->max)bot_send(s_bot_index,s_bot_selected);else set_toast(TR("Select the required number of options","Selecione a quantidade exigida"));return;}
 unsigned bit=1u<<index;
 if(c->max==1)s_bot_selected=(s_bot_selected&bit)?0:bit;
 else if(s_bot_selected&bit)s_bot_selected&=~bit;
 else if(__builtin_popcount(s_bot_selected)<c->max)s_bot_selected|=bit;
}
static int bot_controls_height(const message *m){
 return m->bot.count*44+(m->bot.unsupported?28:0);
}
static void draw_bot_controls(int x,int y,int w,const message *m){
 if(w<32)return;
 for(int k=0;k<m->bot.count;k++){
  const bot_control *c=&m->bot.controls[k];int yy=y+k*44;
  unsigned col=c->disabled?COL_ELEVATED:c->type==3?COL_ELEVATED:c->style==3?COL_GREEN:c->style==4?COL_RED:c->style==1?COL_BLURPLE:COL_SIDEBAR;
  ui_rounded_rect(x,yy,w,38,6,col);
  ui_text_clip(x+10,yy+9,FS_SMALL,c->disabled?COL_TEXT_MUTED:COL_TEXT_BRIGHT,c->label,w-42);
  if(c->type==3||c->style==5)ui_text(x+w-22,yy+8,FS_SMALL,COL_TEXT_MUTED,">");
  if(!c->disabled&&yy+38>s_bot_pane_top&&yy<s_bot_pane_bot&&s_bot_hit_n<48){
   bot_hit *h=&s_bot_hits[s_bot_hit_n++];h->x0=x;h->x1=x+w;h->y0=yy>s_bot_pane_top?yy:s_bot_pane_top;h->y1=yy+38<s_bot_pane_bot?yy+38:s_bot_pane_bot;h->index=k;snprintf(h->mid,sizeof h->mid,"%s",m->id);
  }
 }
 if(m->bot.unsupported)ui_text_clip(x,y+m->bot.count*44+2,FS_TINY,COL_TEXT_MUTED,TR("Some bot components are not supported","Alguns componentes do bot ainda nao sao suportados"),w);
}
static void draw_bot_menu(void){
 if(s_menu_sel<s_bot_scroll)s_bot_scroll=s_menu_sel;
 if(s_menu_sel>=s_bot_scroll+10)s_bot_scroll=s_menu_sel-9;
 int x=170,y=38,w=620,h=42+10*44+8;
 s_menu_rx=x;s_menu_ry=y;s_menu_rw=w;s_menu_rh=h;s_menu_rowh=44;
 ui_rounded_rect(x,y,w,h,12,COL_ELEVATED);
 ui_text_bold_clip(x+16,y+10,FS_HEADER,COL_TEXT_BRIGHT,s_bot_index<0?TR("Bot controls","Controles do bot"):TR("Select options and confirm","Selecione as opcoes e confirme"),w-32);
 for(int row=0;row<10;row++){int k=s_bot_scroll+row;if(k>=s_menu_rows)break;int yy=y+42+row*44;char label[160];unsigned color=COL_TEXT;
  if(s_bot_index<0){bot_control *c=&s_bot.controls[k];snprintf(label,sizeof label,"%s%s",c->label,c->disabled?" [off]":c->type==3?" >":c->style==5?" [link]":"");if(c->disabled)color=COL_TEXT_MUTED;}
  else{bot_control *c=&s_bot.controls[s_bot_index];if(k==c->count)snprintf(label,sizeof label,"%s",TR("Confirm selection","Confirmar selecao"));else snprintf(label,sizeof label,"[%c] %s",s_bot_selected&(1u<<k)?'x':' ',s_bot.values[c->first+k].label);}
  ui_rounded_rect(x+8,yy,w-16,40,6,k==s_menu_sel?COL_SELECTED:COL_SIDEBAR);ui_text_clip(x+18,yy+9,FS_BODY,color,label,w-36);
 }
}

static void menu_do(int sel)
{
    // target the channel being viewed (thread/forum post != sidebar selection)
    const char *cid = s_have_open ? s_open_ch.id : NULL;
    if (!cid || !cid[0] || !s_act_msg[0]) { s_menu = 0; return; }
    if (sel < 0 || sel >= s_menu_rows) { s_menu = 0; return; }
    switch (s_menu_acts[sel]) {
    case ACT_BOT:bot_menu_open();return;
    case ACT_DOWNLOAD:s_menu=0;start_message_download(cid,s_act_msg);return;
    case ACT_AUDIO:{char url[600],name[96];s_menu=0;if(menu_audio_attachment(url,name)&&!audio_player_open(url,name,s_cacert))set_toast(TR("Audio unavailable","Áudio indisponível"));return;}
    case ACT_REACT: s_emoji_compose=false; s_menu = 2; s_menu_sel = 0; return;  // emoji picker
    case ACT_REPLY:
        snprintf(s_reply_to, sizeof(s_reply_to), "%s", s_act_msg);
        s_menu = 0; compose_message(); return;
    case ACT_THREAD: {
        char name[96];
        if (ime_get_text(TR("Thread name","Nome do tópico"), "", name, sizeof(name)) && name[0]) {
            struct act *a = calloc(1, sizeof(*a)); if (a) {
                a->kind = 5; snprintf(a->cid, 24, "%s", cid);
                snprintf(a->mid, 24, "%s", s_act_msg);
                snprintf(a->text, sizeof(a->text), "%s", name); spawn_act(a); }
        }
        s_menu = 0; return; }
    case ACT_FORWARD: {
        char mid[24]; snprintf(mid, sizeof(mid), "%s", s_act_msg);
        s_menu = 0; open_forward(cid, mid); return; }
    case ACT_COPY: {
        char buf[2048]; store_msg_content(s_act_msg, buf, sizeof(buf));
        int r = buf[0] ? clipboard_set_utf8(buf) : -1;
        set_toast(r == 0 ? TR("Copied to clipboard.","Copiado.") : TR("Nothing to copy.","Nada para copiar."));
        s_menu = 0; return; }
    case ACT_COPYLINK: {
        char url[160];
        snprintf(url, sizeof(url), "https://discord.com/channels/%s/%s/%s",
                 s_cur_guild_id[0] ? s_cur_guild_id : "@me", cid, s_act_msg);
        int r = clipboard_set_utf8(url);
        set_toast(r == 0 ? TR("Message link copied.","Link copiado.") : TR("Couldn't copy link.","Não foi possível copiar o link."));
        s_menu = 0; return; }
    case ACT_PUBLISH: {
        struct act *a = calloc(1, sizeof(*a)); if (a) {
            a->kind = 7; snprintf(a->cid, 24, "%s", cid);
            snprintf(a->mid, 24, "%s", s_act_msg); spawn_act(a); }
        s_menu = 0; return; }
    case ACT_PIN: {
        struct act *a = calloc(1, sizeof(*a)); if (a) {
            a->kind = 8; a->arg = 1; snprintf(a->cid, 24, "%s", cid);
            snprintf(a->mid, 24, "%s", s_act_msg); spawn_act(a); }
        set_toast(TR("Message pinned.","Mensagem fixada."));
        s_menu = 0; return; }
    case ACT_EDIT: {
        char cur[1024]; store_msg_content(s_act_msg, cur, sizeof(cur));
        char text[1024];
        if (ime_get_text(TR("Edit message","Editar mensagem"), cur, text, sizeof(text))) {
            struct act *a = calloc(1, sizeof(*a)); if (a) {
                a->kind = 2; snprintf(a->cid, 24, "%s", cid);
                snprintf(a->mid, 24, "%s", s_act_msg);
                snprintf(a->text, sizeof(a->text), "%s", text); spawn_act(a); }
        }
        s_menu = 0; return; }
    case ACT_DELETE: {
        struct act *a = calloc(1, sizeof(*a)); if (a) {
            a->kind = 3; snprintf(a->cid, 24, "%s", cid);
            snprintf(a->mid, 24, "%s", s_act_msg); spawn_act(a); }
        s_menu = 0; return; }
    }
    s_menu = 0;
}

static int emoji_recent[12],emoji_recent_n;
static int emoji_index(int index){if(index<emoji_recent_n)return emoji_recent[index];int k=index-emoji_recent_n;for(int i=0;i<K_EMOJI_N;i++){bool seen=false;for(int j=0;j<emoji_recent_n;j++)if(emoji_recent[j]==i)seen=true;if(!seen&&k--==0)return i;}return 0;}
static void emoji_remember(int idx){int k=0;for(;k<emoji_recent_n;k++)if(emoji_recent[k]==idx)break;if(k==emoji_recent_n){if(emoji_recent_n<12)emoji_recent_n++;else k=11;}memmove(emoji_recent+1,emoji_recent,k*sizeof *emoji_recent);emoji_recent[0]=idx;}
static void menu_react(int idx)
{
    const channel *c = s_have_open?&s_open_ch:NULL;
    const char *e = NULL;
    if (s_menu == 2 && idx >= 0 && idx < 6)               e = k_react[idx];
    else if(s_menu==3&&idx>=0&&idx<K_EMOJI_N){int i=emoji_index(idx);e=k_emoji[i];emoji_remember(i);}
    if(s_emoji_compose){s_menu=0;s_emoji_compose=false;if(e)compose_with(e);return;}
    if (c && s_act_msg[0] && e) {
        struct act *a = calloc(1, sizeof(*a)); if (a) {
            a->kind = 0; a->arg = 1; snprintf(a->cid, 24, "%s", c->id);
            snprintf(a->mid, 24, "%s", s_act_msg);
            snprintf(a->emoji, sizeof(a->emoji), "%s", e); spawn_act(a); }
    }
    s_menu = 0;
}

/* PlayStation-style Options card: one selected action, X confirms, O backs out.
 * No PS-button interception or DualSense-only controls. */
static bool pad_has_call_option(void){
    return voice_active()||(s_have_open&&(s_open_ch.type==CH_DM||s_open_ch.type==CH_GROUP_DM));
}
static int pad_options_count(void){return (pad_has_call_option()?5:4)+(s_have_open?2:0);}
static int pad_option_action(int row){return row+(pad_has_call_option()?0:1);}
static void pad_options_open(void){s_pad_options=true;s_pad_option_sel=0;}
static void pad_options_activate(int row){
    if(row<0||row>=pad_options_count())return;
    int action=pad_option_action(row);s_pad_options=false;
    if(action==0){
        if(voice_active()){s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;}
        else if(voice_join_private(s_open_ch.id,s_token,s_cacert)<0)
            set_toast(TR("Private call unavailable","Chamada privada indisponível"));
        else{s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;s_want_bottom=true;}
    }else if(action==1)open_settings();
    else if(action==2)open_friends();
    else if(action==3)inbox_open(1);
    else if(action==4)s_channels_collapsed=!s_channels_collapsed;
    else if(action==5){s_attach_open=1;s_attach_sel=0;}
    else if(action==6&&s_have_open){channel c=s_open_ch;open_channel(&c);set_toast(TR("Refreshing conversation","Atualizando conversa"));}
}
static int bg_handoff_armed,bg_handoff_requested;
bool browser_wants_background_voice(void){int r=bg_handoff_requested;bg_handoff_requested=0;return !!r;}
static void call_control_activate(int id){
    if(id!=4)bg_handoff_armed=0;
#ifdef TPC_INTEGRATED_BG
    if(id==4){if(!party_installer_enabled()){set_toast(TR("Enable experimental background calls in Settings","Ative chamadas experimentais em Configurações"));return;}if(!voice_media_ready()){set_toast(TR("Wait for encrypted audio","Aguarde audio criptografado"));return;}if(bg_handoff_armed){bg_handoff_requested=1;bg_handoff_armed=0;}else{bg_handoff_armed=1;set_toast(TR("Confirm: transfer current session; PTT stays muted","Confirme: transferir sessao atual; PTT fica silenciado"));}return;}
#endif
    if(id==0){
        if(voice_audio_mic_available()&&(!voice_audio_muted()||voice_media_ready()))
            voice_set_muted(!voice_audio_muted());
        s_call_hang_armed=0;
    }else if(id==1){voice_set_deafened(!voice_deafened());s_call_hang_armed=0;}
    else if(id==2){s_call_hang_armed=0;camera_preview_lab();}
    else if(id==3){
        if(s_call_hang_armed){voice_leave();s_call_panel=false;s_call_hang_armed=0;}
        else s_call_hang_armed=1;
    }
}
void browser_input(unsigned pressed, unsigned held, int ly)
{
    if(browser_video_modal_active())return;
    if(audio_player_visible()){char cid[24];if(voice_incoming(cid)||voice_active())audio_player_close();else{audio_player_input(pressed);return;}}
    char incoming[24];if(voice_incoming(incoming)){if(pressed&SCE_CTRL_CROSS){if(voice_accept(incoming,s_token,s_cacert)==0){s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;s_pad_options=false;}else set_toast(TR("Use voice experimental build","Use a versão experimental de voz"));}else if(pressed&SCE_CTRL_CIRCLE)voice_incoming_update(incoming,0);return;}
    if(voice_active()&&g_settings.push_to_talk)pressed&=~SCE_CTRL_SELECT;
    if(s_call_panel&&!voice_active()){s_call_panel=false;s_call_hang_armed=0;bg_handoff_armed=0;}
    if(s_call_panel){
        if((pressed&SCE_CTRL_SELECT)&&!g_settings.push_to_talk&&voice_media_ready()){call_screen_lock_request();return;}
        if(pressed&SCE_CTRL_CIRCLE){if(s_call_zoom[0]){s_call_zoom[0]=0;return;}s_call_hang_armed=0;bg_handoff_armed=0;s_call_panel=false;s_call_controls=false;return;}
        if(pressed&SCE_CTRL_START){s_call_controls=true;s_call_control=0;s_call_hang_armed=0;return;}
        if(pressed&SCE_CTRL_SQUARE){if(!s_call_controls&&s_call_sel>=0&&s_call_sel<s_call_hit_n&&s_call_hit[s_call_sel][0])call_toggle_peer_mute(s_call_sel);else call_control_activate(0);return;}
        if(pressed&SCE_CTRL_TRIANGLE){call_control_activate(1);return;}
        if(pressed&(SCE_CTRL_UP|SCE_CTRL_DOWN|SCE_CTRL_LEFT|SCE_CTRL_RIGHT)){
            s_call_hang_armed=0;
            if(s_call_controls){
                if((pressed&SCE_CTRL_UP)&&s_call_hit_n>0)s_call_controls=false;
                else if((pressed&SCE_CTRL_LEFT)&&s_call_control>0)s_call_control--;
                else if((pressed&SCE_CTRL_RIGHT)&&s_call_control<(
#ifdef TPC_INTEGRATED_BG
                (party_installer_enabled()?4:3)
#else
                3
#endif
                ))s_call_control++;
            }else{
                if(s_call_zoom[0]){s_call_zoom[0]=0;return;}
                if((pressed&SCE_CTRL_LEFT)&&s_call_sel>0)s_call_sel--;
                else if((pressed&SCE_CTRL_RIGHT)&&s_call_sel+1<s_call_hit_n)s_call_sel++;
                else if((pressed&SCE_CTRL_UP)&&s_call_sel>=s_call_cols)s_call_sel-=s_call_cols;
                else if(pressed&SCE_CTRL_DOWN){
                    if(s_call_sel+s_call_cols<s_call_hit_n)s_call_sel+=s_call_cols;
                    else{s_call_controls=true;s_call_control=0;}
                }
            }
            return;
        }
        if(!s_call_controls&&(pressed&SCE_CTRL_LTRIGGER)){call_gain_step(-5);return;}
        if(!s_call_controls&&(pressed&SCE_CTRL_RTRIGGER)){call_gain_step(5);return;}
        if(pressed&SCE_CTRL_CROSS){
            if(s_call_controls)call_control_activate(s_call_control);
            else if(s_call_sel>=0&&s_call_sel<s_call_hit_n){call_zoom_toggle(s_call_sel);}
        }
        return;
    }
    if(s_pad_options){
        if(pressed&(SCE_CTRL_CIRCLE|SCE_CTRL_START)){s_pad_options=false;return;}
        int n=pad_options_count();if(s_pad_option_sel>=n)s_pad_option_sel=n-1;
        if((pressed&SCE_CTRL_UP)&&s_pad_option_sel>0)s_pad_option_sel--;
        else if((pressed&SCE_CTRL_DOWN)&&s_pad_option_sel+1<n)s_pad_option_sel++;
        else if(pressed&SCE_CTRL_CROSS)pad_options_activate(s_pad_option_sel);
        return;
    }
    int nr=__atomic_exchange_n(&s_note_result,0,__ATOMIC_ACQ_REL);if(nr)set_toast(nr>=200&&nr<300?TR("Note synced","Nota sincronizada"):TR("Note not saved; retry","Nota não salva; tente novamente"));
    int gr=__atomic_exchange_n(&s_group_result,0,__ATOMIC_ACQ_REL);if(gr){if(gr>=200&&gr<300&&s_group_open_id[0]&&!strcmp(s_group_owner,store_me_id())){channel c;int ok=0;store_lock();channel *ch=store_find_channel(s_group_open_id);if(ch){c=*ch;ok=1;}store_unlock();if(ok){s_group_mode=0;s_friends_open=false;s_guild=-1;s_pending_open=false;s_cur_guild_id[0]=0;open_channel(&c);}}else set_toast(TR("Group creation failed","Falha ao criar grupo"));s_group_open_id[0]=0;}
    int poll_result=__atomic_exchange_n(&s_poll_result,0,__ATOMIC_ACQ_REL);if(poll_result){char m[96];snprintf(m,sizeof m,"%s (HTTP %d)",poll_result>=200&&poll_result<300?TR("Poll created","Enquete criada"):TR("Poll failed","Falha na enquete"),poll_result);set_toast(m);}
    int completed=__atomic_exchange_n(&s_act_done,0,__ATOMIC_ACQ_REL);
    if(completed){int rc=__atomic_load_n(&s_act_result,__ATOMIC_RELAXED);char msg[96];snprintf(msg,sizeof msg,"%s: %s (HTTP %d)",completed==1?TR("Reaction","Reação"):completed==3?TR("Bot interaction","Interacao do bot"):TR("Forward","Encaminhar"),rc>=200&&rc<300?"OK":TR("failed","falhou"),rc);set_toast(msg);}
    if(s_inbox_mode==1){notification_input(pressed);return;}
    if(s_inbox_mode==2||s_inbox_mode==3){inbox_input(pressed);return;}
    // compose is modal: ignore app buttons while the inline keyboard is up
    if(s_attach_open){if(pressed&SCE_CTRL_CIRCLE)s_attach_open=0;else if(pressed&SCE_CTRL_UP)s_attach_sel=(s_attach_sel+ATTACH_COUNT-1)%ATTACH_COUNT;else if(pressed&SCE_CTRL_DOWN)s_attach_sel=(s_attach_sel+1)%ATTACH_COUNT;else if(pressed&SCE_CTRL_CROSS)attachment_pick(s_attach_sel);return;}
    if(s_addserver_open){int *r[]={s_as_create_r,s_as_join_r,s_as_folder_r[0],s_as_folder_r[1],s_as_folder_r[2]};if(modal_rects(1,r,5,pressed))s_addserver_open=0;return;}
    if (s_compose_active) {
        if (pressed & SCE_CTRL_START) inlinekbd_request_finish(0);
        return;
    }

    // first frame after READY: restore the last view per the Open To pref
    if (!s_restored) { s_restored = true; browser_apply_open_pref(); }

    int gcount = 0;
    store_lock();
    guild *gs = store_guilds(&gcount);
    bool home = (s_guild < 0);
    guild *g = (!home && s_guild < gcount) ? &gs[s_guild] : NULL;
    build_rows(g, home);
    bool ready = store_ready();
    snprintf(s_cur_guild_id, sizeof(s_cur_guild_id), "%s", (!home && g) ? g->id : "");
    store_unlock();

    // a "Send Message" tap resolved its DM off-thread; open it here (UI thread)
    if (s_open_dm_pending) {
        s_open_dm_pending = 0;
        channel dm; memset(&dm, 0, sizeof(dm));
        snprintf(dm.id, sizeof(dm.id), "%s", s_open_dm_id);
        dm.type = CH_DM;
        snprintf(dm.recipient_id, sizeof(dm.recipient_id), "%s", s_open_dm_rid);
        snprintf(dm.name, sizeof(dm.name), "%s", s_open_dm_name);
        snprintf(dm.avatar, sizeof(dm.avatar), "%s", s_open_dm_av);
        s_guild = -1; s_prof_open = false; open_channel(&dm);
    }

    // on view entry, open the default item: a guild's #general (or its first
    // channel), or the first DM
    if (s_pending_open && ready && s_sel_count > 0) {
        int def = -1;
        for (int i = 0; i < s_sel_count; i++) {
            if (s_rows[s_selectable[i]].ch->type != CH_VOICE) { def = i; break; }
        }
        if (!home) {
            for (int i = 0; i < s_sel_count; i++)
                if (s_rows[s_selectable[i]].ch->type != CH_VOICE && strcmp(s_rows[s_selectable[i]].ch->name, "general") == 0) { def = i; break; }
        }
        if (def >= 0) { s_chan_sel = def; open_channel(selected_channel()); }
        s_pending_open = false;
    }

    if(s_forward_open||s_mention_open){
        int n=s_forward_open?s_fwd_n:s_mention_n;
        int *scroll=s_forward_open?&s_fwd_scroll:&s_mention_scroll;
        int step=s_forward_open?30:34;
        if((pressed&SCE_CTRL_UP)&&s_picker_sel>0)s_picker_sel--;
        if((pressed&SCE_CTRL_DOWN)&&s_picker_sel+1<n)s_picker_sel++;
        if(s_picker_sel*step<*scroll)*scroll=s_picker_sel*step;
        if((s_picker_sel+1)*step>*scroll+340)*scroll=(s_picker_sel+1)*step-340;
        if((pressed&SCE_CTRL_CROSS)&&n>0){if(s_forward_open)forward_to(s_picker_sel);else mention_pick(s_picker_sel);}
        if(pressed&SCE_CTRL_CIRCLE){s_forward_open=0;s_mention_open=0;}
        return;
    }
    if(s_discover_open&&!s_addserver_open&&!s_settings_open){
        if(pressed&SCE_CTRL_CIRCLE)s_discover_open=false;
        if(pressed&SCE_CTRL_UP){s_discover_scroll-=105;if(s_discover_scroll<0)s_discover_scroll=0;}
        if(pressed&SCE_CTRL_DOWN)s_discover_scroll+=105;
        if(pressed&SCE_CTRL_TRIANGLE)discover_touch(SCREEN_W-80,20,0,true);
        return;
    }
    if(s_accounts_open){int sel=modal_index(2,s_accounts_n+1,pressed);if(pressed&SCE_CTRL_CIRCLE){s_accounts_open=0;s_modal_kind=0;}else if(pressed&SCE_CTRL_CROSS){if(sel==s_accounts_n){s_add_account_req=1;s_accounts_open=s_settings_open=0;}else accounts_pick(sel);}return;}
    if(s_settings_open&&!s_accounts_open){
        if(pressed&SCE_CTRL_CIRCLE){if(s_settings_page==1)settings_select_page(0);else s_settings_open=false;return;}
        if(pressed&SCE_CTRL_RIGHT)s_settings_content_focus=true;
        if(pressed&SCE_CTRL_LEFT)s_settings_content_focus=false;
        if(s_settings_content_focus){
            if((pressed&SCE_CTRL_UP)&&s_settings_focus>0)s_settings_focus--;
            if((pressed&SCE_CTRL_DOWN)&&s_settings_focus+1<s_setting_n)s_settings_focus++;
            if((pressed&SCE_CTRL_CROSS)&&s_settings_focus<s_setting_n){setting_hit h=s_setting_hits[s_settings_focus];settings_action(h.id,h.x+h.w/2,1);}
            if((pressed&SCE_CTRL_LTRIGGER||pressed&SCE_CTRL_RTRIGGER)&&s_settings_focus<s_setting_n){
                setting_hit h=s_setting_hits[s_settings_focus];if(h.id==SA_MIC_GAIN||h.id==SA_OUT_GAIN){int gain=h.id==SA_MIC_GAIN?g_settings.mic_gain:g_settings.output_gain;gain+=(pressed&SCE_CTRL_RTRIGGER)?5:-5;if(gain<0)gain=0;if(gain>200)gain=200;settings_action(h.id,h.x+(gain*(h.w-1)+100)/200,1);}
            }
        }else{
            int i=settings_nav_index();
            if((pressed&SCE_CTRL_UP)&&i>0)settings_select_page(s_settings_pages[i-1]);
            if((pressed&SCE_CTRL_DOWN)&&i<SETTINGS_PAGE_COUNT-1)settings_select_page(s_settings_pages[i+1]);
            if(pressed&SCE_CTRL_CROSS)s_settings_content_focus=true;
        }
        return;
    }
    if(s_friends_open){
        if(s_group_mode){group_input(pressed);return;}
        if((pressed&SCE_CTRL_START)&&!s_friend_tab){group_start();return;}
        if(s_confirm_open){int *r[]={s_confirm_no_r,s_confirm_yes_r};if(modal_rects(3,r,2,pressed))s_confirm_open=0;return;}
        if(pressed&SCE_CTRL_CIRCLE){if(s_friend_tab)s_friend_tab=0;else s_friends_open=false;}
        else if(pressed&SCE_CTRL_TRIANGLE){if(s_friend_tab)s_friend_tab=0;else add_friend_prompt();}
        else if(pressed&SCE_CTRL_SQUARE)friend_edit(s_friend_tab?2:1);
        else if((pressed&SCE_CTRL_CROSS)&&s_friend_tab)friend_submit();
        if(!s_friend_tab&&(pressed&(SCE_CTRL_LEFT|SCE_CTRL_RIGHT))){s_friend_filter=(s_friend_filter+((pressed&SCE_CTRL_RIGHT)?1:3))%4;s_friends_scroll=0;}
        if(s_friend_tab){if(pressed&SCE_CTRL_UP&&s_known_scroll>0)s_known_scroll-=2;if(pressed&SCE_CTRL_DOWN&&s_known_scroll+4<s_known_n)s_known_scroll+=2;return;}
        if(pressed&SCE_CTRL_UP)s_friends_scroll-=FRIEND_ROW_H;
        if(pressed&SCE_CTRL_DOWN)s_friends_scroll+=FRIEND_ROW_H;
        if(s_friends_scroll<0)s_friends_scroll=0;if(s_friends_scroll>s_friends_max)s_friends_scroll=s_friends_max;
        return;
    }
    if(s_lightbox_open){if(pressed&SCE_CTRL_CIRCLE)s_lightbox_open=false;else if(pressed&SCE_CTRL_TRIANGLE)lightbox_save();else if(pressed&(SCE_CTRL_RTRIGGER|SCE_CTRL_CROSS)){s_lightbox_zoom+=0.5f;if(s_lightbox_zoom>3)s_lightbox_zoom=3;}else if(pressed&SCE_CTRL_LTRIGGER){s_lightbox_zoom-=0.5f;if(s_lightbox_zoom<1)s_lightbox_zoom=1;}return;}
    if(s_rolepick_open){if(pressed&SCE_CTRL_CIRCLE){s_rolepick_open=0;s_modal_kind=0;}else{if(pressed&SCE_CTRL_UP){s_rolepick_scroll-=28;if(s_rolepick_scroll<0)s_rolepick_scroll=0;}if(pressed&SCE_CTRL_DOWN)s_rolepick_scroll+=28;int i=modal_index(4,s_n_rp_hit,pressed&(SCE_CTRL_LEFT|SCE_CTRL_RIGHT));if(i>=0&&(pressed&SCE_CTRL_CROSS))browser_touch(SCREEN_W/2,(s_rp_hit[i].y0+s_rp_hit[i].y1)/2,0,true);}return;}
    if(s_prof_open){int *r[]={s_prof_msg_btn,s_prof_note_r,s_prof_rolesedit_r,s_prof_block_btn,s_prof_kick_btn,s_prof_ban_btn,s_prof_timeout_btn};if(modal_rects(5,r,7,pressed))s_prof_open=false;return;}
    if(s_pins_open){if(pressed&SCE_CTRL_CIRCLE)s_pins_open=false;else{if((pressed&SCE_CTRL_UP)&&s_pin_sel>0)s_pin_sel--;if((pressed&SCE_CTRL_DOWN)&&s_pin_sel+1<s_pins_count)s_pin_sel++;if((pressed&SCE_CTRL_CROSS)&&s_pin_sel<s_pins_count){s_pins_open=false;jump_to_message(s_pins_cid,s_pins[s_pin_sel].id);}}return;}
    if(s_srvinfo_open){int *r[]={s_srvbtn_invite,s_srvbtn_read,s_srvbtn_mute,s_srvbtn_leave};if(modal_rects(6,r,4,pressed))s_srvinfo_open=0;return;}
    if(s_search_open){int n=s_suser_n+s_search_n;if(pressed&SCE_CTRL_CIRCLE){s_search_open=false;return;}if(s_search_sel>=n)s_search_sel=n?n-1:0;
        if((pressed&SCE_CTRL_UP)&&s_search_sel>0)s_search_sel--;if((pressed&SCE_CTRL_DOWN)&&s_search_sel+1<n)s_search_sel++;
        int off=s_search_sel<s_suser_n?18+s_search_sel*32:(s_suser_n?30+s_suser_n*32:0)+18+(s_search_sel-s_suser_n)*48;
        if(off<s_search_scroll)s_search_scroll=off;if(off+48>s_search_scroll+330)s_search_scroll=off+48-330;if(s_search_scroll>s_search_max)s_search_scroll=s_search_max;
        if((pressed&SCE_CTRL_CROSS)&&n){s_search_open=false;if(s_search_sel<s_suser_n){suser *u=&s_susers[s_search_sel];open_profile(u->id,u->name,u->avatar);}else{message *m=&s_search_res[s_search_sel-s_suser_n];jump_to_message(m->channel_id,m->id);}}return;}
    if(s_thr_open){if(pressed&SCE_CTRL_CIRCLE)s_thr_open=false;else{if((pressed&SCE_CTRL_UP)&&s_thr_sel>0)s_thr_sel--;if((pressed&SCE_CTRL_DOWN)&&s_thr_sel+1<s_thr_n)s_thr_sel++;if((pressed&SCE_CTRL_CROSS)&&s_thr_sel<s_thr_n){s_thr_open=false;open_channel(&s_thr[s_thr_sel]);}}return;}
    if(s_np_open){int *r[11]={s_np_title_r,s_np_content_r,s_np_post_r};for(int i=0;i<s_np_ntags&&i<8;i++)r[3+i]=s_np_tag_r[i];if(modal_rects(7,r,3+s_np_ntags,pressed))s_np_open=false;return;}
    s_modal_kind=0;
    // action menu captures input while open
    if (s_menu) {
        if (s_menu == 3) {  // full emoji grid: 2-D nav
            int moved = 0;
            if (pressed & SCE_CTRL_LEFT)  { if (s_menu_sel > 0) { s_menu_sel--; moved = 1; } }
            if (pressed & SCE_CTRL_RIGHT) { if (s_menu_sel < s_menu_rows - 1) { s_menu_sel++; moved = 1; } }
            if (pressed & SCE_CTRL_UP)    { if (s_menu_sel >= EMOJI_COLS) { s_menu_sel -= EMOJI_COLS; moved = 1; } }
            if (pressed & SCE_CTRL_DOWN)  { if (s_menu_sel + EMOJI_COLS < s_menu_rows) { s_menu_sel += EMOJI_COLS; moved = 1; } }
            if (moved) {  // follow selection only on D-pad move
                int selrow = s_menu_sel / EMOJI_COLS;
                if (selrow * EMOJI_CELL < s_emoji_scroll) s_emoji_scroll = selrow * EMOJI_CELL;
                if ((selrow + 1) * EMOJI_CELL > s_emoji_scroll + EMOJI_VISROWS * EMOJI_CELL)
                    s_emoji_scroll = (selrow + 1) * EMOJI_CELL - EMOJI_VISROWS * EMOJI_CELL;
            }
        } else {
            if (pressed & (SCE_CTRL_UP | SCE_CTRL_LEFT))   { if (s_menu_sel > 0) s_menu_sel--; }
            if (pressed & (SCE_CTRL_DOWN | SCE_CTRL_RIGHT)){ if (s_menu_sel < s_menu_rows - 1) s_menu_sel++; }
        }
        if (pressed & SCE_CTRL_CROSS) {
            if (s_menu == 1) menu_do(s_menu_sel);
            else if(s_menu==4)bot_menu_pick(s_menu_sel);
            else if (s_menu == 2 && s_menu_sel == 6) { s_menu = 3; s_emoji_scroll = 0; s_menu_sel = 0; }
            else menu_react(s_menu_sel);
        }
        if (pressed & SCE_CTRL_CIRCLE) {s_menu = 0;s_emoji_compose=false;}
        return;
    }

    // PS-style contextual options; navigation and action shortcuts are exclusive.
    if(pressed&SCE_CTRL_START){pad_options_open();return;}
    if(pressed&SCE_CTRL_SELECT){open_friends();return;}
    if(pressed&SCE_CTRL_CIRCLE){
        if(s_guild>=0){s_guild=-1;s_chan_sel=0;s_side_scroll=0;s_pending_open=true;s_channels_collapsed=false;}
        else if(s_channels_collapsed)s_channels_collapsed=false;
        return;
    }
    // Attachments are available in Options; no shoulder chord competes with navigation.
    // Left/right cycle the server rail (home is -1).
    if(pressed&(SCE_CTRL_LEFT|SCE_CTRL_RIGHT)){
        rail_compute_order(gs,gcount);int at=-1;for(int i=0;i<s_rail_order_n;i++)if(s_rail_order[i]==s_guild)at=i;
        at+=(pressed&SCE_CTRL_RIGHT)?1:-1;if(at>=s_rail_order_n)at=-1;if(at< -1)at=s_rail_order_n-1;
        int next=at<0?-1:s_rail_order[at];
        if(next>=0){store_lock();const guild_folder_entry *e=effective_folder(gs[next].id);char fid[32]="";if(e)snprintf(fid,32,"%s",e->folder_id);store_unlock();if(fid[0]&&!folder_open(fid))folder_toggle(fid);}
        if(next!=s_guild){s_guild=next;s_chan_sel=0;s_side_scroll=0;s_pending_open=true;s_channels_collapsed=false;return;}
    }
    if((pressed&SCE_CTRL_SQUARE)&&s_have_open&&s_nmhit>0){
        msg_hit *hb=&s_mhit[s_nmhit-1];snprintf(s_act_msg,sizeof s_act_msg,"%s",hb->id);
        s_act_own=hb->own;s_menu=1;s_menu_sel=0;s_menu_x=SCREEN_W/2;s_menu_y=SCREEN_H/3;return;
    }
    // L toggles the channel list, R opens notifications.
    if (pressed & SCE_CTRL_LTRIGGER) {s_channels_collapsed = !s_channels_collapsed;return;}
    if (((pressed&SCE_CTRL_RTRIGGER)&&(held&SCE_CTRL_TRIANGLE))||((pressed&SCE_CTRL_TRIANGLE)&&(held&SCE_CTRL_RTRIGGER))){if(s_guild>=0&&s_cur_guild_id[0]){inbox_open(3);return;}}
    if (pressed & SCE_CTRL_RTRIGGER) {if(s_guild>=0){s_members_collapsed=!s_members_collapsed;if(!s_members_collapsed&&s_open_gid[0]&&s_open_ch.id[0])gateway_request_members(s_open_gid,s_open_ch.id);return;}inbox_open(1);return;}

    if (pressed & SCE_CTRL_UP)   { if (s_chan_sel > 0) s_chan_sel--; }
    if (pressed & SCE_CTRL_DOWN) { if (s_chan_sel < s_sel_count - 1) s_chan_sel++; }

    if (pressed & SCE_CTRL_CROSS) {open_channel(selected_channel());return;}
    if (pressed & SCE_CTRL_TRIANGLE) {compose_message();return;}

    // left stick scrolls messages
    if (ly > 40 || ly < -40) { s_msg_scroll += ly / 12; s_want_unread = false; s_pin_anchor[0] = '\0'; }
    if (s_msg_scroll < 0) s_msg_scroll = 0;

    maybe_load_older();

    // scroll the selected channel into view when the selection changes
    static int s_follow_sel = -1;
    if (s_chan_sel != s_follow_sel) {
        s_follow_sel = s_chan_sel;
        bool home = (s_guild < 0);
        int top=LIST_TOP(home),view_h=sidebar_bottom()-top;
        int sel_row = (s_chan_sel < s_sel_count) ? s_selectable[s_chan_sel] : 0;
        int sy = sidebar_row_y(sel_row, home);
        int rowh = (sel_row < s_row_count) ? sidebar_rowh(sel_row, home) : 26;
        if (sy < s_side_scroll)                 s_side_scroll = sy;
        if (sy + rowh > s_side_scroll + view_h) s_side_scroll = sy + rowh - view_h;
        if (s_side_scroll < 0)                  s_side_scroll = 0;
    }
}

void browser_touch(int x, int y, int dy, bool tap)
{
    if(browser_video_modal_active())return;
    if(audio_player_visible()){audio_player_touch(x,y,tap);return;}
    char incoming[24];if(voice_incoming(incoming)){if(tap&&y>=290&&y<350){if(x>=270&&x<470){if(voice_accept(incoming,s_token,s_cacert)==0){s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;s_pad_options=false;}else set_toast(TR("Use voice experimental build","Use a versão experimental de voz"));}else if(x>=490&&x<690)voice_incoming_update(incoming,0);}return;}
    if(s_call_panel&&!voice_active()){s_call_panel=false;s_call_hang_armed=0;}
    if(s_call_panel){
        if(tap){
            if(y<64&&x>SCREEN_W-84){s_call_panel=false;s_call_hang_armed=0;return;}
            if(x>=704&&x<872&&y>=10&&y<54&&voice_media_ready()){call_screen_lock_request();return;}
            if(y>=SCREEN_H-65){
                for(int i=0;i<5;i++){int *r=s_call_control_rect[i];if(x>=r[0]&&x<r[0]+r[2]&&y>=r[1]&&y<r[1]+r[3]){s_call_controls=true;s_call_control=i;call_control_activate(i);break;}}
                return;
            }
            for(int i=0;i<s_call_hit_n;i++){
                int *r=s_call_tiles[i],*g=s_call_gains[i];
                if(x>=r[0]&&x<r[0]+r[2]&&y>=r[1]&&y<r[1]+r[3]){
                    s_call_sel=i;s_call_controls=false;s_call_hang_armed=0;
                    int *mr=s_call_mutes[i];
                    if(s_call_hit[i][0]&&mr[2]>0&&x>=mr[0]&&x<mr[0]+mr[2]&&y>=mr[1]&&y<mr[1]+mr[3]){call_toggle_peer_mute(i);return;}
                    if(s_call_hit[i][0]&&g[2]>0&&y>=g[1]-8&&y<g[1]+g[3]+8){
                        int gain=(x-g[0])*200/g[2];voice_peer_set_volume(s_call_hit[i],gain);return;
                    }
                    call_zoom_toggle(i);return;
                }
            }
        }
        return;
    }
    if(s_pad_options){if(tap){for(int i=0;i<pad_options_count();i++){int *r=s_pad_option_rect[i];if(x>=r[0]&&x<r[0]+r[2]&&y>=r[1]&&y<r[1]+r[3]){pad_options_activate(i);return;}}s_pad_options=false;}return;}
    if(!s_menu&&!s_prof_open&&!s_lightbox_open&&!s_compose_active&&!s_attach_open&&call_compact_touch(x,y,tap))return;
    if(s_inbox_mode==1){notification_touch(x,y,dy,tap);return;}
    if(s_inbox_mode==2||s_inbox_mode==3){inbox_touch(x,y,dy,tap);return;}
    // Modal while composing: the inline keyboard owns input; ignore app taps.
    if (s_compose_active) return;

    bool home = (s_guild < 0);
    g_msg_x = SIDE_X + (s_channels_collapsed ? 0 : SIDE_W);  // channel drawer state

    if(s_discover_open&&!s_addserver_open&&!s_settings_open){discover_touch(x,y,dy,tap);return;}
    // Lightbox / profile popout / pins list are modal: any tap dismisses them.
    if(s_lightbox_open){if(tap&&y>=SCREEN_H-44){if(x>800)s_lightbox_open=false;else if(x>=690)lightbox_save();else if(x<320){s_lightbox_zoom-=0.5f;if(s_lightbox_zoom<1)s_lightbox_zoom=1;}else{s_lightbox_zoom+=0.5f;if(s_lightbox_zoom>3)s_lightbox_zoom=3;}}return;}
    // Role picker (over the profile popout): tap a row to toggle, drag scrolls.
    if (s_rolepick_open) {
        if (tap) {
            for (int i = 0; i < s_n_rp_hit; i++) if (y >= s_rp_hit[i].y0 && y < s_rp_hit[i].y1) {
                snprintf(s_rp_gid, sizeof(s_rp_gid), "%s", s_prof_guild);
                snprintf(s_rp_uid, sizeof(s_rp_uid), "%s", s_prof_id);
                snprintf(s_rp_rid, sizeof(s_rp_rid), "%s", s_rp_hit[i].rid);
                s_rp_add = !s_rp_hit[i].has;
                if (s_rp_add) { if (s_prof_n_role_ids < 24)
                        snprintf(s_prof_role_ids[s_prof_n_role_ids++], 24, "%s", s_rp_rid); }
                else for (int k = 0; k < s_prof_n_role_ids; k++)
                        if (strcmp(s_prof_role_ids[k], s_rp_rid) == 0) {
                            for (int m = k; m < s_prof_n_role_ids - 1; m++)
                                memcpy(s_prof_role_ids[m], s_prof_role_ids[m + 1], 24);
                            s_prof_n_role_ids--; break;
                        }
                srv_spawn(rolepick_worker);
                return;
            }
            s_rolepick_open = false;  // tap off a row closes
        } else { s_rolepick_scroll -= dy; if (s_rolepick_scroll < 0) s_rolepick_scroll = 0; }
        return;
    }
    if (s_prof_open) {
        if (tap) {
            int *r = s_prof_block_btn;
            if (r[2] && x >= r[0] && x < r[0]+r[2] && y >= r[1] && y < r[1]+r[3]) {
                profile_toggle_block(); return;  // stay open to show the new state
            }
            int *nr = s_prof_note_r;
            if (nr[2] && x >= nr[0] && x < nr[0]+nr[2] && y >= nr[1] && y < nr[1]+nr[3]) {
                profile_edit_note(); return;  // stay open to show the new note
            }
            int *re = s_prof_rolesedit_r;
            if (re[2] && x >= re[0] && x < re[0]+re[2] && y >= re[1] && y < re[1]+re[3]) {
                snprintf(s_rp_gid, sizeof(s_rp_gid), "%s", s_prof_guild);
                s_rolepick_open = 1; s_rolepick_scroll = 0; return;
            }
            int *mb = s_prof_msg_btn;
            if (mb[2] && x >= mb[0] && x < mb[0]+mb[2] && y >= mb[1] && y < mb[1]+mb[3]) {
                snprintf(s_msg_uid, sizeof(s_msg_uid), "%s", s_prof_id);
                snprintf(s_msg_name, sizeof(s_msg_name), "%s", s_prof_name);
                snprintf(s_msg_av, sizeof(s_msg_av), "%s", s_prof_avatar);
                srv_spawn(msg_open_worker); return;  // open/create DM off-thread
            }
            // Moderation buttons: first tap arms (turns red), second tap confirms.
            #define MODHIT(r) ((r)[2] && x >= (r)[0] && x < (r)[0]+(r)[2] && y >= (r)[1] && y < (r)[1]+(r)[3])
            struct { int *r; int act; } modb[3] = {
                { s_prof_kick_btn, 1 }, { s_prof_ban_btn, 2 }, { s_prof_timeout_btn, 3 } };
            for (int i = 0; i < 3; i++) if (MODHIT(modb[i].r)) {
                if (s_prof_mod_arm != modb[i].act) { s_prof_mod_arm = modb[i].act; return; }  // arm
                s_prof_mod_arm = 0;
                snprintf(s_mod_gid, sizeof(s_mod_gid), "%s", s_prof_guild);
                snprintf(s_mod_uid, sizeof(s_mod_uid), "%s", s_prof_id);
                s_mod_action = modb[i].act; srv_spawn(mod_worker);
                s_prof_open = false; return;
            }
            #undef MODHIT
            s_prof_mod_arm = 0;
            if(x<32||x>=928||y<16||y>=528||(x>=880&&y<64)||(y>=490&&x>=840))s_prof_open=false;
        }
        return;
    }
    if (s_pins_open) { if (tap) s_pins_open = false; return; }
    if (s_srvinfo_open) {
        if (tap) {
            #define SRVHIT(r) ((r)[2] && x >= (r)[0] && x < (r)[0]+(r)[2] && y >= (r)[1] && y < (r)[1]+(r)[3])
            if (SRVHIT(s_srvbtn_invite)) {
                const char *cid = first_text_channel(store_find_guild(s_srvinfo_gid));
                if (cid) { snprintf(s_srv_act_cid, sizeof(s_srv_act_cid), "%s", cid);
                           srv_spawn(srv_invite_worker); }
                s_srv_confirm_leave = 0; return;
            }
            if (SRVHIT(s_srvbtn_read))  { mark_guild_read(); s_srv_confirm_leave = 0; return; }
            if (SRVHIT(s_srvbtn_mute))  {
                snprintf(s_srv_act_gid, sizeof(s_srv_act_gid), "%s", s_srvinfo_gid);
                s_srv_mute_want = 1; srv_spawn(srv_mute_worker); s_srv_confirm_leave = 0; return;
            }
            if (SRVHIT(s_srvbtn_leave)) {
                if (!s_srv_confirm_leave) { s_srv_confirm_leave = 1; return; }  // arm confirm
                snprintf(s_srv_act_gid, sizeof(s_srv_act_gid), "%s", s_srvinfo_gid);
                srv_spawn(srv_leave_worker);
                s_srvinfo_open = 0; s_srv_confirm_leave = 0;
                s_guild = -1; s_pending_open = true;  // drop to Home after leaving
                return;
            }
            #undef SRVHIT
            s_srvinfo_open = false; s_srv_confirm_leave = 0;
        }
        return;
    }

    // Confirmation modal (over anything): Keep dismisses, the red button acts.
    if (s_confirm_open) {
        if (tap) {
            int *y2 = s_confirm_yes_r;
            if (y2[2] && x >= y2[0] && x < y2[0]+y2[2] && y >= y2[1] && y < y2[1]+y2[3])
                friend_act(1, s_confirm_fid, NULL);
            s_confirm_open = 0;  // Keep / act / tap-away all dismiss
        }
        return;
    }

    // Full-screen friends page: fixed header, two-column scrollable list.
    if(s_friends_open){
        if(s_group_mode){if(tap){if(y>=96&&y<460){int idx=s_group_sel/7*7+(y-96)/52;if(idx<group_friend_count()){s_group_sel=idx;group_toggle();}}else if(y>=470&&x>=680)group_submit();else if(y>=470&&x<680)s_group_mode=0;}else if(dy>12&&s_group_sel>=7)s_group_sel-=7;else if(dy<-12&&s_group_sel+7<group_friend_count())s_group_sel+=7;return;}
        if(tap){
            if(!s_friend_tab&&y<54&&x>=490&&x<675){group_start();return;}
            if(y<54&&x>=898){s_friends_open=false;return;}
            if(y<54&&x>=684){if(s_friend_tab)s_friend_tab=0;else add_friend_prompt();return;}
            if(s_friend_tab){
                if(y>=140&&y<194&&x>=24&&x<652)friend_edit(2);
                else if(y>=140&&y<194&&x>=666&&x<936)friend_submit();
                else if(!__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE)){
                    for(int i=0;i<s_known_n;i++){int *a=s_known_hit[i];if(a[2]&&x>=a[0]&&x<a[0]+a[2]&&y>=a[1]&&y<a[1]+a[3]){friend_act(3,s_known[i].id,NULL);return;}}
                }
                return;
            }
            if(y>=58&&y<98){
                if(x>=850)refresh_friends();
                else if(x>=20&&x<820){s_friend_filter=(x-20)/200;s_friends_scroll=0;}
                return;
            }
            if(y>=102&&y<146){
                if(x>=880){s_friend_query[0]=0;s_friends_scroll=0;}
                else friend_edit(1);
                return;
            }
            if(y<FRIEND_LIST_TOP||y>=FRIEND_LIST_BOT||__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE))return;
            #define FRIEND_HIT(r) ((r)[2]&&x>=(r)[0]&&x<(r)[0]+(r)[2]&&y>=(r)[1]&&y<(r)[1]+(r)[3])
            for(int i=0;i<s_friends_n;i++){
                if(FRIEND_HIT(s_fbtn_a[i])){if(s_friends[i].type==3)friend_act(0,s_friends[i].id,NULL);else confirm_friend_remove(i);return;}
                if(FRIEND_HIT(s_fbtn_b[i])){confirm_friend_remove(i);return;}
                if(x>=s_friend_hit_x0[i]&&x<s_friend_hit_x1[i]&&y>=s_friends_hit_y0[i]&&y<s_friends_hit_y1[i]){
                    if(s_friends[i].type==1)open_friend(&s_friends[i]);
                    else{s_friends_open=false;open_profile(s_friends[i].id,s_friends[i].name,s_friends[i].avatar);}
                    return;
                }
            }
            #undef FRIEND_HIT
        }else if(!s_friend_tab){
            s_friends_scroll-=dy;if(s_friends_scroll<0)s_friends_scroll=0;if(s_friends_scroll>s_friends_max)s_friends_scroll=s_friends_max;
        }else if(dy<-12&&s_known_scroll+4<s_known_n)s_known_scroll+=2;
        else if(dy>12&&s_known_scroll>0)s_known_scroll-=2;
        return;
    }

    // Search results modal: tap a user -> profile, a message -> jump, else close.
    // Mention picker: tap a member, drag scrolls, else dismiss.
    if (s_mention_open) {
        if (tap) {
            for (int i = 0; i < s_mention_n; i++)
                if (y >= s_mention_hit_y0[i] && y < s_mention_hit_y1[i]) { mention_pick(i); return; }
            s_mention_open = 0;
        } else {
            s_mention_scroll -= dy;
            if (s_mention_scroll > s_mention_max) s_mention_scroll = s_mention_max;
            if (s_mention_scroll < 0) s_mention_scroll = 0;
        }
        return;
    }

    // Forward picker: tap a destination, drag scrolls, else dismiss.
    if (s_forward_open) {
        if (tap) {
            for (int i = 0; i < s_fwd_n; i++)
                if (y >= s_fwd_hit_y0[i] && y < s_fwd_hit_y1[i]) { forward_to(i); return; }
            s_forward_open = 0;
        } else {
            s_fwd_scroll -= dy;
            if (s_fwd_scroll > s_fwd_max) s_fwd_scroll = s_fwd_max;
            if (s_fwd_scroll < 0) s_fwd_scroll = 0;
        }
        return;
    }

    // Add-a-Server modal: Create My Own / Join a Server, else dismiss.
    if (s_addserver_open) {
        if (tap) {
            #define IN_R4(r) ((r)[2] && x>=(r)[0] && x<(r)[0]+(r)[2] && y>=(r)[1] && y<(r)[1]+(r)[3])
            if (IN_R4(s_as_create_r))    { s_addserver_open = 0; add_server_create(); }
            else if (IN_R4(s_as_join_r)) { s_addserver_open = 0; add_server_join(); }
            else if(IN_R4(s_as_folder_r[0])){s_addserver_open=0;folder_edit_local(0);}
            else if(IN_R4(s_as_folder_r[1])){s_addserver_open=0;folder_edit_local(1);}
            else if(IN_R4(s_as_folder_r[2])){s_addserver_open=0;folder_edit_local(2);}
            else                           s_addserver_open = 0;
            #undef IN_R4
        }
        return;
    }

    // Attachment sheet: tap Photo Library / Camera, else dismiss. The picker
    // dialogs block (drive their own render loop), so run them on this thread.
    if (s_attach_open) {
        if (tap) {
            #define IN_AR(r) (x>=(r)[0] && x<(r)[0]+(r)[2] && y>=(r)[1] && y<(r)[1]+(r)[3])
            if (IN_AR(s_attach_r[0]))      { s_attach_open = 0; attach_photo();  }
            else if (IN_AR(s_attach_r[1])) { s_attach_open = 0; attach_camera(); }
            else if (IN_AR(s_attach_r[2])) { attachment_pick(2); }
            else if (IN_AR(s_attach_r[3])) { attachment_pick(3); }
            else if (IN_AR(s_attach_r[4])) { attachment_pick(4); }
            else                             s_attach_open = 0;
            #undef IN_AR
        }
        return;
    }

    if (s_search_open) {
        if (tap) {
            for (int i = 0; i < s_suser_n; i++)
                if (y >= s_suser_hit_y0[i] && y < s_suser_hit_y1[i]) {
                    s_search_open = false;
                    open_profile(s_susers[i].id, s_susers[i].name, s_susers[i].avatar);
                    return;
                }
            for (int i = 0; i < s_search_n; i++)
                if (y >= s_search_hit_y0[i] && y < s_search_hit_y1[i]) {
                    s_search_open = false;
                    jump_to_message(s_search_res[i].channel_id, s_search_res[i].id);
                    return;
                }
            s_search_open = false;
        } else {  // drag scrolls the results
            s_search_scroll -= dy;
            if (s_search_scroll > s_search_max) s_search_scroll = s_search_max;
            if (s_search_scroll < 0) s_search_scroll = 0;
        }
        return;
    }

    // Threads modal: tap a thread to open it, else dismiss.
    if (s_thr_open) {
        if (tap) {
            for (int i = 0; i < s_thr_n; i++)
                if (y >= s_thr_hit_y0[i] && y < s_thr_hit_y1[i]) {
                    s_thr_open = false; open_channel(&s_thr[i]); return;
                }
            s_thr_open = false;
        }
        return;
    }

    // New-post form: tap fields to type, chips to pick a tag, Post to submit.
    if (s_np_open) {
        if (tap) {
            #define IN_R(r) (x>=(r)[0] && x<(r)[0]+(r)[2] && y>=(r)[1] && y<(r)[1]+(r)[3])
            if (IN_R(s_np_title_r)) {
                char t[128]; if (ime_get_text(TR("Title","Título"), s_np_title, t, sizeof(t)))
                    snprintf(s_np_title, sizeof(s_np_title), "%s", t);
            } else if (IN_R(s_np_content_r)) {
                char t[512]; if (ime_get_text(TR("Message","Mensagem"), s_np_content, t, sizeof(t)))
                    snprintf(s_np_content, sizeof(s_np_content), "%s", t);
            } else if (IN_R(s_np_post_r)) {
                np_submit();
            } else {
                int hit = 0;
                for (int i = 0; i < s_np_ntags; i++)
                    if (s_np_tag_r[i][2] && IN_R(s_np_tag_r[i])) { s_np_tagsel = i; hit = 1; break; }
                if (!hit) {  // tap outside the card = cancel
                    int cw=460, ch=344, cx=(SCREEN_W-cw)/2, cy=(SCREEN_H-ch)/2;
                    if (x<cx || x>=cx+cw || y<cy || y>=cy+ch) s_np_open = false;
                }
            }
            #undef IN_R
        }
        return;
    }

    // Account switcher overlays Settings: pick an account or add one.
    if (s_accounts_open) {
        if (tap) {
            if (x >= s_acc_add_r[0] && x < s_acc_add_r[0] + s_acc_add_r[2] &&
                y >= s_acc_add_r[1] && y < s_acc_add_r[1] + s_acc_add_r[3]) {
                s_add_account_req = 1; s_accounts_open = 0; s_settings_open = 0;
            } else {
                for (int i = 0; i < s_accounts_n; i++)
                    if (y >= s_acc_hit_y0[i] && y < s_acc_hit_y1[i]) { accounts_pick(i); return; }
                s_accounts_open = 0;  // tap elsewhere closes the switcher
            }
        }
        return;
    }

    // Settings draw and input share the same rectangles.
    if(s_settings_open){
        if(tap&&x>=900&&y<62){if(s_settings_page==1)settings_select_page(0);else s_settings_open=false;return;}
        if(x<SETTINGS_NAV_W){
            if(tap&&y>=88&&y<88+SETTINGS_PAGE_COUNT*SETTINGS_NAV_STEP)settings_select_page(s_settings_pages[(y-88)/SETTINGS_NAV_STEP]);
            return;
        }
        for(int i=0;i<s_setting_n;i++){
            setting_hit h=s_setting_hits[i];
            if(x>=h.x&&x<h.x+h.w&&y>=h.y&&y<h.y+h.h&&(tap||h.id==SA_MIC_GAIN||h.id==SA_OUT_GAIN)){
                s_settings_focus=i;s_settings_content_focus=true;settings_action(h.id,x,tap);return;
            }
        }
        return;
    }

    // Action menu is modal: a tap either hits an item or dismisses it.
    if (tap && s_menu) {
        bool inside = (x >= s_menu_rx && x < s_menu_rx + s_menu_rw &&
                       y >= s_menu_ry && y < s_menu_ry + s_menu_rh);
        if (!inside) { s_menu = 0; return; }
        if (s_menu == 1) {
            int row = (y - (s_menu_ry + 6)) / s_menu_rowh;
            if (row >= 0 && row < s_menu_rows) menu_do(row);
        } else if(s_menu==4){int row=(y-s_menu_ry-42)/s_menu_rowh;if(y>=s_menu_ry+42&&row>=0&&row<10){int index=s_bot_scroll+row;if(index<s_menu_rows){s_menu_sel=index;bot_menu_pick(index);}}}
        else if (s_menu == 2) {  // quick row + expand cell
            int col = (x - (s_menu_rx + 6)) / s_menu_rowh;
            if (col == 6) { s_menu = 3; s_emoji_scroll = 0; s_menu_sel = 0; }  // expand
            else if (col >= 0 && col < 6) menu_react(col);
        } else {  // full emoji grid
            int col = (x - (s_menu_rx + 6)) / s_menu_rowh;
            int row = (y - (s_menu_ry + 6) + s_emoji_scroll) / s_menu_rowh;
            if (col >= 0 && col < EMOJI_COLS && row >= 0) {
                int idx = row * EMOJI_COLS + col;
                if (idx < K_EMOJI_N) menu_react(idx);
            }
        }
        return;
    }
    if (!tap && s_menu == 3) { s_emoji_scroll -= dy; return; }  // drag scrolls the grid
    if (s_menu) return;  // ignore other drags while the menu is up

    if(tap&&s_preview_until&&now_ms()<s_preview_until&&x>=SCREEN_W-330&&y>=58&&y<138){if(x>=SCREEN_W-48&&y<88)s_preview_until=0;else preview_open();return;}
    if (tap) {
        int msg_right0 = SCREEN_W - (s_members_collapsed ? 0 : MEMBER_W);
        // Forum view: New Post button, or tap a post card to open that thread.
        if (s_forum_view && x >= g_msg_x && x < msg_right0 && y > TOPBAR_H) {
            if (x >= s_forum_new_x0 && x < s_forum_new_x1 &&
                y >= s_forum_new_y0 && y < s_forum_new_y1) { new_forum_post(); return; }
            for (int i = 0; i < s_forum_n; i++)
                if (y >= s_forum_hit_y0[i] && y < s_forum_hit_y1[i]) {
                    open_channel(&s_forum[i]); return;
                }
            return;
        }
        // Channel-column collapse arrow (far left of the message header).
        if (y < TOPBAR_H && s_chtoggle_r[2] &&
            x >= s_chtoggle_r[0] && x < s_chtoggle_r[0] + s_chtoggle_r[2]) {
            s_channels_collapsed = !s_channels_collapsed; return;
        }
        if(y<TOPBAR_H&&s_call_x0>=0&&x>=s_call_x0&&x<s_call_x1&&s_have_open&&(s_open_ch.type==CH_DM||s_open_ch.type==CH_GROUP_DM)){
            if(voice_active()&&!strcmp(voice_channel_id(),s_open_ch.id)){s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;}
            else if(voice_join_private(s_open_ch.id,s_token,s_cacert)<0)set_toast(TR("Private call unavailable","Chamada privada indisponível"));
            else {s_call_panel=false;s_call_hang_armed=0;s_want_bottom=true;}
            return;
        }
        if(y<TOPBAR_H&&s_favorite_r[2]&&x>=s_favorite_r[0]&&x<s_favorite_r[0]+s_favorite_r[2]&&s_have_open){favorites_toggle(s_open_ch.id);return;}
        if(y<TOPBAR_H&&s_dm_profile_r[2]&&x>=s_dm_profile_r[0]&&x<s_dm_profile_r[0]+s_dm_profile_r[2]&&s_have_open&&s_open_ch.type==CH_DM){open_profile(s_open_ch.recipient_id,s_open_ch.name,s_open_ch.avatar);return;}
        // Topbar back button (in a thread) / Pins button.
        if (y < TOPBAR_H && s_back_r[2] &&
            x >= s_back_r[0] && x < s_back_r[0] + s_back_r[2]) { thread_go_back(); return; }
        if (y < TOPBAR_H && s_pin_btn_x0 >= 0 &&
            x >= s_pin_btn_x0 && x < s_pin_btn_x1) { open_pins(); return; }
        if (y < TOPBAR_H && s_thr_btn_x0 >= 0 &&
            x >= s_thr_btn_x0 && x < s_thr_btn_x1) { open_threads(); return; }
        if (y < TOPBAR_H && s_search_btn_x0 >= 0 &&
            x >= s_search_btn_x0 && x < s_search_btn_x1) { open_search(); return; }
        if(y<TOPBAR_H&&s_notify_r[2]&&x>=s_notify_r[0]&&x<s_notify_r[0]+s_notify_r[2]){inbox_open(1);return;}
        if (y < TOPBAR_H && s_memtoggle_r[2] &&
            x >= s_memtoggle_r[0] && x < s_memtoggle_r[0] + s_memtoggle_r[2]) {
            s_members_collapsed = !s_members_collapsed; return;
        }
        // Jump-to-present button (scrolled up).
        if (s_jump_show) {
            int dx = x - s_jump_r[0], dyj = y - s_jump_r[1];
            if (dx*dx + dyj*dyj <= s_jump_r[2]*s_jump_r[2]) {
                s_want_bottom = true; s_want_unread = false; return;
            }
        }
        if(y>=COMPOSE_TOP&&x>=g_msg_x&&x<msg_right0&&s_have_open){
            int left=g_msg_x+6,right=msg_right0-6;
            if(x<left+COMPOSE_SLOT){if(!__atomic_load_n(&s_uploading,__ATOMIC_ACQUIRE)){s_attach_open=1;s_attach_sel=0;}return;}
            if(x>=right-COMPOSE_SLOT){s_emoji_compose=true;s_menu=3;s_menu_sel=0;s_emoji_scroll=0;return;}
            if(x>=right-2*COMPOSE_SLOT){attach_recording();return;}
            if(x>=right-3*COMPOSE_SLOT){open_mention_picker();return;}
            compose_message();return;
        }
        if(x>=g_msg_x&&x<msg_right0&&y>TOPBAR_H&&y<CHAT_BOTTOM){
            for(int i=0;i<s_bot_hit_n;i++){
                bot_hit *h=&s_bot_hits[i];if(x<h->x0||x>=h->x1||y<h->y0||y>=h->y1)continue;
                snprintf(s_act_msg,sizeof s_act_msg,"%s",h->mid);
                bot_menu_open();
                if(s_menu==4&&h->index<s_menu_rows)bot_menu_pick(h->index);
                return;
            }
            for(int i=0;i<s_nattachment_hit;i++)if(x>=s_attachment_hit[i].x0&&x<s_attachment_hit[i].x1&&y>=s_attachment_hit[i].y0&&y<s_attachment_hit[i].y1){open_attachment(s_attachment_hit[i].cid,s_attachment_hit[i].mid,&s_attachment_hit[i].a);return;}
            for(int i=0;i<s_naudiohit;i++)if(x>=s_audiohit[i].x0&&x<s_audiohit[i].x1&&y>=s_audiohit[i].y0&&y<s_audiohit[i].y1){
                if(!audio_player_open(s_audiohit[i].url,s_audiohit[i].name,s_cacert))set_toast(TR("Audio unavailable (close call or retry)","Áudio indisponível (encerre a chamada ou tente novamente)"));return;
            }
            // Tapping a video card plays it fullscreen (hardware decode).
            for (int i = 0; i < s_nvidhit; i++)
                if (x >= s_vidhit[i].x0 && x < s_vidhit[i].x1 &&
                    y >= s_vidhit[i].y0 && y < s_vidhit[i].y1) {
                    video_play(s_vidhit[i].url, s_cacert); return;
                }
            // Tapping an inline image opens the lightbox at a sharper size.
            for (int i = 0; i < s_nimghit; i++)
                if (x >= s_imghit[i].x0 && x < s_imghit[i].x1 &&
                    y >= s_imghit[i].y0 && y < s_imghit[i].y1) {
                    make_view_url(s_imghit[i].url, s_lightbox_url,
                                  sizeof(s_lightbox_url), 1280);
                    s_lightbox_aid[0]=0;s_lightbox_zoom=1;s_lightbox_open = true; return;
                }
            // Tapping a poll answer votes for it.
            for (int i = 0; i < s_nphit; i++)
                if (x >= s_phit[i].x0 && x < s_phit[i].x1 &&
                    y >= s_phit[i].y0 && y < s_phit[i].y1) {
                    poll_vote(s_phit[i].mid, s_phit[i].aid); return;
                }
            // Tapping a reply preview jumps to the referenced message.
            for (int i = 0; i < s_nrephit; i++)
                if (y >= s_rephit[i].y0 && y < s_rephit[i].y1) {
                    jump_to_message(s_rephit[i].cid, s_rephit[i].mid); return;
                }
            // Invite tile Join/Go button.
            for (int i = 0; i < s_ninvhit; i++)
                if (x >= s_invhit[i].x0 && x < s_invhit[i].x1 &&
                    y >= s_invhit[i].y0 && y < s_invhit[i].y1) {
                    if (s_invhit[i].joined) {  // already a member -> switch to it
                        int gc = 0; store_lock(); guild *gs = store_guilds(&gc);
                        int gi = -1;
                        for (int j = 0; j < gc; j++)
                            if (strcmp(gs[j].id, s_invhit[i].guild_id) == 0) { gi = j; break; }
                        store_unlock();
                        if (gi >= 0) { s_guild = gi; s_chan_sel = 0; s_side_scroll = 0;
                                       s_pending_open = true; }
                    } else {  // join it
                        snprintf(s_join_code, sizeof(s_join_code), "%s", s_invhit[i].code);
                        SceUID th = sceKernelCreateThread("cl_join", join_worker, 0x60, 0x40000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
                        if (th >= 0) sceKernelStartThread(th, 0, NULL);
                    }
                    return;
                }
            // Tapping a reaction pill toggles your reaction.
            for (int i = 0; i < s_nrhit; i++)
                if (x >= s_rhit[i].x0 && x < s_rhit[i].x1 &&
                    y >= s_rhit[i].y0 && y < s_rhit[i].y1) {
                    toggle_reaction(s_rhit[i].mid, s_rhit[i].emoji, s_rhit[i].me); return;
                }
            // Tapping the avatar opens the author's profile; tapping the message
            // body opens the action menu.
            for (int i = 0; i < s_nmhit; i++) {
                msg_hit *hb = &s_mhit[i];
                if (y < hb->y0 || y >= hb->y1) continue;
                if (hb->av_cy >= 0 && x >= g_msg_x + 16 && x < g_msg_x + 52 &&
                    y >= hb->av_cy - 18 && y < hb->av_cy + 18 && hb->author_id[0]) {
                    open_profile(hb->author_id, hb->author, hb->avatar);
                } else if (hb->has_spoiler && !spoiler_shown(hb->id)) {
                    spoiler_reveal(hb->id);  // first tap reveals spoilers
                } else {
                    snprintf(s_act_msg, sizeof(s_act_msg), "%s", hb->id);
                    s_act_own = hb->own;
                    s_menu = 1; s_menu_sel = 0; s_menu_x = x; s_menu_y = y;
                }
                return;
            }
            return;
        }
        if (x < RAIL_W) {  // server rail
            if(y>=SCREEN_H-48){open_settings();
            }else if(y>=SCREEN_H-100){discover_start("");
            } else if (y > 40 - 26 && y < 40 + 26) {  // Home / DMs button
                if (s_guild != -1) { s_guild = -1; s_chan_sel = 0;
                                     s_side_scroll = 0; s_pending_open = true; }
            } else if (s_addsrv_y0 >= 0 && y >= s_addsrv_y0 && y < s_addsrv_y1) {
                s_addserver_open = 1;  // "+" -> Add-a-Server modal
            } else if (y >= 74) {
                for (int slot = 0; slot < rail_n; slot++) {
                    int cy = RAIL_G0 + slot * RAIL_PITCH - s_rail_scroll;
                    if (cy>=76&&cy<=SCREEN_H-112&&y > cy - 28 && y < cy + 28) {
                        int gi=rail_items[slot].gi;if(gi<0){int f=rail_items[slot].folder;folder_toggle(rail_folders[f].id);set_toast(rail_folders[f].name[0]?rail_folders[f].name:TR("Server folder","Pasta de servidores"));return;}
                        char gid[24]="";store_lock();int gc=0;guild *gg=store_guilds(&gc);if(gi>=0&&gi<gc)snprintf(gid,24,"%s",gg[gi].id);store_unlock();
                        long long tick=now_ms();
                        if(gid[0]&&!strcmp(s_last_rail_tap,gid)&&tick>=s_last_rail_at&&tick-s_last_rail_at<=550){s_last_rail_tap[0]=0;open_serverinfo(gid);return;}
                        snprintf(s_last_rail_tap,24,"%s",gid);s_last_rail_at=tick;
                        if (s_guild != gi) { s_guild = gi; s_chan_sel = 0;
                                             s_side_scroll = 0; s_pending_open = true; }
                        break;
                    }
                }
            }
        } else if (x < g_msg_x) {  // channel / DM list
            if (y >= SCREEN_H - NAV_H) {
                if(x>=SIDE_X+SIDE_W-36)open_settings();
                else if(x>=SIDE_X+SIDE_W-76&&voice_active()){if(voice_audio_mic_available()&&(!voice_audio_muted()||voice_media_ready()))voice_set_muted(!voice_audio_muted());}
                else if(x>=SIDE_X+SIDE_W-114&&voice_active())voice_set_deafened(!voice_deafened());
                else open_settings();
                return;
            }
            if (voice_active() && y >= sidebar_bottom()) {
                if (x >= SIDE_X + SIDE_W - 50) voice_leave();
                else if(x>=SIDE_X+SIDE_W-102){if(!voice_connected()||!voice_audio_mic_available())set_toast(TR("Microphone unavailable","Microfone indisponível"));else if(voice_audio_muted()&&!voice_media_ready())set_toast(TR("Waiting for encrypted audio","Aguardando áudio criptografado"));else voice_set_muted(!voice_audio_muted());}
                else{s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;}
                return;
            }
            if(home&&y>=TOPBAR_H&&y<LIST_TOP(true)){
                if(y<TOPBAR_H+41)open_personal_note();
                else if(y<TOPBAR_H+79)discover_start("");
                else if(y<TOPBAR_H+117)inbox_open(2);
                return;
            }
            // Home header "Friends" button.
            if (home && s_friends_btn[2] &&
                x >= s_friends_btn[0] && x < s_friends_btn[0] + s_friends_btn[2] &&
                y >= s_friends_btn[1] && y < s_friends_btn[1] + s_friends_btn[3]) {
                open_friends(); return;
            }
            // Guild header "Mark Read" button.
            if (s_markread_btn[2] &&
                x >= s_markread_btn[0] && x < s_markread_btn[0] + s_markread_btn[2] &&
                y >= s_markread_btn[1] && y < s_markread_btn[1] + s_markread_btn[3]) {
                mark_guild_read(); return;
            }
            // Guild header (name/banner) -> server info popout, like a profile.
            if (!home && y < TOPBAR_H && s_cur_guild_id[0]) {
                open_serverinfo(s_cur_guild_id); return;
            }
            int ry = LIST_TOP(home) - s_side_scroll;  // pixel scroll
            for (int r = 0; r < s_row_count; r++) {
                int rowh = sidebar_rowh(r, home);
                if (y >= LIST_TOP(home) && y < sidebar_bottom() && y >= ry && y < ry + rowh) {
                    if (s_rows[r].is_cat) toggle_cat(s_rows[r].ch->id);
                    else for (int j = 0; j < s_sel_count; j++)
                        if (s_selectable[j] == r) {
                            s_chan_sel = j; open_channel(selected_channel()); break;
                        }
                    break;
                }
                ry += rowh;
            }
        }
        return;
    }

    // drag: scroll the pane the finger is over
    int msg_right = SCREEN_W - s_member_w;
    if (x >= g_msg_x && x < msg_right && s_forum_view) {
        s_forum_scroll -= dy;  // forum post list
        int fmax = s_forum_n * 72 - (SCREEN_H - TOPBAR_H - 56);
        if (s_forum_scroll > fmax) s_forum_scroll = fmax;
        if (s_forum_scroll < 0) s_forum_scroll = 0;
    } else if (x >= g_msg_x && x < msg_right) {
        s_msg_scroll -= dy;  // content follows the finger
        if (s_msg_scroll < 0) s_msg_scroll = 0;
        s_want_bottom = false;
        s_want_unread = false;  // user took over scrolling
        s_pin_anchor[0] = '\0';
    } else if (x >= SIDE_X && x < g_msg_x) {  // channel / DM list
        s_side_scroll -= dy;
        if (s_side_scroll > s_side_max) s_side_scroll = s_side_max;
        if (s_side_scroll < 0) s_side_scroll = 0;
    } else if (x < RAIL_W) {  // scroll the guild rail
        int gc = 0; store_lock(); store_guilds(&gc); store_unlock();
        s_rail_scroll -= dy;
        if (s_rail_scroll > rail_max_scroll(gc)) s_rail_scroll = rail_max_scroll(gc);
        if (s_rail_scroll < 0) s_rail_scroll = 0;
    } else if (s_member_w && x >= SCREEN_W - s_member_w) {  // scroll the member list
        s_member_scroll -= dy;
        if (s_member_scroll > s_member_max) s_member_scroll = s_member_max;
        if (s_member_scroll < 0) s_member_scroll = 0;
    }
}


static void nav_symbol(int cx,int cy,int kind,unsigned col,unsigned bg){
    (void)bg;pi_draw(kind==0?PI_CHAT_CIRCLE:kind==1?PI_USERS:PI_USER,cx,cy,30,col);
}

static void draw_unread_badge(int cx,int cy,int n,bool partial,unsigned bg);
static void draw_rail(guild *gs, int gcount)
{
    ui_rect(0, 0, RAIL_W, SCREEN_H, COL_GUILDBAR);

    // Home / DMs button at the top (rounded square, like Discord's logo).
    int hy = 40;
    bool home_sel = (s_guild < 0);
    if (home_sel) ui_rect(0, hy - 22, 4, 44, COL_WHITE);
    ui_rounded_rect(RAIL_W / 2 - 26, hy - 26, 52, 52, home_sel ? 15 : 22,
                    home_sel ? COL_BLURPLE : COL_ELEVATED);
    /* Home icon rendered as a chat bubble. */
    nav_symbol(RAIL_W/2,hy,0,COL_WHITE,home_sel?COL_BLURPLE:COL_ELEVATED);
    bool dm_partial=false;store_lock();int dm_total=store_total_dm_badge(&dm_partial);store_unlock();
    draw_unread_badge(RAIL_W-15,hy+19,dm_total,dm_partial,COL_GUILDBAR);
    ui_rect(14, hy + 32, RAIL_W - 28, 2, COL_CHAT);  // divider

    rail_compute_order(gs,gcount);
    if (s_rail_scroll > rail_max_scroll(gcount)) s_rail_scroll = rail_max_scroll(gcount);
    if (s_rail_scroll < 0) s_rail_scroll = 0;
    for (int slot = 0; slot < rail_n; slot++) {
        int gi = rail_items[slot].gi;
        int cy = RAIL_G0 + slot * RAIL_PITCH - s_rail_scroll;
        if (cy < hy + 36 || cy > SCREEN_H - 112) continue;  // off-rail: skip
        int fi=rail_items[slot].folder;
        if(gi<0){
            rail_folder *f=&rail_folders[fi];unsigned rgb=f->color;unsigned bg=RGBA8((rgb>>16)&255,(rgb>>8)&255,rgb&255,255);
            ui_rounded_rect(RAIL_W/2-26,cy-26,52,52,12,COL_ELEVATED);
            bool open=folder_open(f->id),unread=false;int mentions=0;
            for(int j=0;j<f->n;j++){int g=f->gi[j];for(int k=0;k<gs[g].channel_count;k++){if(gs[g].channels[k].hidden)continue;unread|=gs[g].channels[k].unread;mentions+=gs[g].channels[k].mentions;}}
            if(open){ui_rounded_rect(13,cy-13,38,29,5,bg);ui_rounded_rect(13,cy-18,18,8,3,bg);}
            else for(int j=0;j<f->n&&j<4;j++){int g=f->gi[j],x=RAIL_W/2-12+(j%2)*24,y=cy-12+(j/2)*24;char url[256]="";if(gs[g].icon[0])snprintf(url,sizeof url,"https://cdn.discordapp.com/icons/%s/%s.png?size=64",gs[g].id,gs[g].icon);draw_avatar(x,y,10,url,gs[g].name,bg);}
            if(unread)ui_rounded_rect(0,cy-5,4,10,2,COL_WHITE);
            if(mentions>0){char mb[8];snprintf(mb,sizeof mb,"%d",mentions>99?99:mentions);int bw=ui_text_bold_w(FS_TINY,mb)+8;ui_rounded_rect(RAIL_W-bw-3,cy+10,bw,21,7,COL_RED);ui_text_bold(RAIL_W-bw+1,cy+10,FS_TINY,COL_WHITE,mb);}continue;
        }
        if(fi>=0)ui_rounded_rect(4,cy-28,RAIL_W-8,56,10,COL_SIDEBAR);
        unsigned bg = (gi == s_guild) ? COL_BLURPLE : COL_ELEVATED;

        // Roll up unread / mention state from this guild's channels.
        bool gunread = false; int gmentions = 0;
        for (int ch = 0; ch < gs[gi].channel_count; ch++) {
            if (gs[gi].channels[ch].unread)   gunread = true;
            gmentions += gs[gi].channels[ch].mentions;
        }

        // Left indicator pill: tall when selected, a short nub when merely unread
        // (Discord's language).
        if (gi == s_guild)     ui_rect(0, cy - 22, 4, 44, COL_WHITE);
        else if (gunread)      ui_rounded_rect(0, cy - 5, 4, 10, 2, COL_WHITE);

        char url[256] = "";
        if (gs[gi].icon[0])
            snprintf(url, sizeof(url),
                     "https://cdn.discordapp.com/icons/%s/%s.png?size=64",
                     gs[gi].id, gs[gi].icon);
        draw_guild_icon(RAIL_W / 2, cy, 26, url, gs[gi].name, bg);

        // Red mention badge at the bottom-right of the icon.
        if (gmentions > 0) {
            char mb[8]; snprintf(mb, sizeof(mb), "%d", gmentions > 99 ? 99 : gmentions);
            int bw = ui_text_bold_w(FS_TINY, mb) + 10;
            int bx = RAIL_W / 2 + 22 - bw, by = cy + 22 - 15;
            ui_rounded_rect(bx, by, bw, 16, 8, COL_RED);
            ui_text_bold(bx + 5, by - 1, FS_TINY, COL_WHITE, mb);
        }
    }

    // "Add a server" (+) button after the last guild.
    {
        int cy = RAIL_G0 + rail_n * RAIL_PITCH - s_rail_scroll;
        if (cy >= hy + 36 && cy <= SCREEN_H - 112) {
            ui_rounded_rect(RAIL_W / 2 - 26, cy - 26, 52, 52, 22, COL_ELEVATED);
            // plus drawn as two centered bars (font metrics don't center cleanly)
            int cxp = RAIL_W / 2, arm = 9;
            ui_rect(cxp - arm, cy - 2, arm * 2, 4, COL_GREEN);
            ui_rect(cxp - 2, cy - arm, 4, arm * 2, COL_GREEN);
            s_addsrv_y0 = cy - 26; s_addsrv_y1 = cy + 26;
        } else { s_addsrv_y0 = s_addsrv_y1 = -1; }
    }

    // Re-fill the top strip and redraw the DM button + divider over the icons, so
    // guild icons scrolled up vanish under the top line.
    ui_rect(0, 0, RAIL_W, hy + 36, COL_GUILDBAR);
    if (home_sel) ui_rect(0, hy - 22, 4, 44, COL_WHITE);
    ui_rounded_rect(RAIL_W / 2 - 26, hy - 26, 52, 52, home_sel ? 15 : 22,
                    home_sel ? COL_BLURPLE : COL_ELEVATED);
    nav_symbol(RAIL_W/2,hy,0,COL_WHITE,home_sel?COL_BLURPLE:COL_ELEVATED);
    ui_rect(14, hy + 32, RAIL_W - 28, 2, COL_CHAT);

    // User area at the bottom: your avatar -> Settings (masks scrolled guilds).
    int uy=SCREEN_H-24;
    ui_rect(0,SCREEN_H-108,RAIL_W,108,COL_GUILDBAR);
    int dc=SCREEN_H-76;
    vita2d_draw_fill_circle(RAIL_W/2,dc,20,COL_ELEVATED);
    pi_draw(PI_COMPASS,RAIL_W/2,dc,30,COL_TEXT_BRIGHT);
    ui_rect(0,uy-24,RAIL_W,48,COL_GUILDBAR);
    ui_rect(14, uy - 30, RAIL_W - 28, 2, COL_CHAT);
    char murl[256] = "";
    if (store_me_avatar()[0] && store_me_id()[0])
        snprintf(murl, sizeof(murl),
                 "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                 store_me_id(), store_me_avatar());
    draw_avatar(RAIL_W / 2, uy, 20, murl, store_me_name(), COL_BLURPLE);
    draw_status_dot(RAIL_W / 2 + 12, uy + 12, s_my_status, COL_GUILDBAR);
}

/* Red desktop-style counter on the top-right of the profile picture.
 * A '+' denotes a lower bound if READY did not include an exact total. */
static void draw_unread_badge(int cx,int cy,int n,bool partial,unsigned bg){
    if(n<=0)return;
    char label[8];
    if(n>=100)snprintf(label,sizeof label,"99+");
    else snprintf(label,sizeof label,"%d%s",n,partial?"+":"");
    int fs=FS_TINY;
    int tw=ui_text_bold_w(fs,label),h=fs+5,w=tw+8;
    if(w<h)w=h;
    int x=cx-w/2,y=cy-h/2;
    ui_rounded_rect(x-2,y-2,w+4,h+4,(h+4)/2,bg);
    ui_rounded_rect(x,y,w,h,h/2,COL_RED);
    ui_text_bold(cx-tw/2,y+2,fs,COL_WHITE,label);
}
static void draw_sidebar(guild *g, bool home)
{
    if (s_channels_collapsed) return;  // channel drawer hidden; message pane fills it
    ui_rect(SIDE_X, 0, SIDE_W, SCREEN_H, COL_SIDEBAR);

    int top=LIST_TOP(home);
    int bot=sidebar_bottom();
    sidebar_voice_snapshot();
    int total = sidebar_total_h(home);
    s_side_max = total > (bot - top) ? total - (bot - top) : 0;
    if (s_side_scroll > s_side_max) s_side_scroll = s_side_max;
    if (s_side_scroll < 0) s_side_scroll = 0;

    int y = top - s_side_scroll;
    for (int r = 0; r < s_row_count; r++) {
        row_t *row = &s_rows[r];
        int rowh = sidebar_rowh(r, home);
        if (y + rowh <= top || y >= bot) { y += rowh; continue; }  // offscreen
        if (row->is_cat) {
            char up[80]; int k = 0;
            for (const char *p = row->ch->name; *p && k < 79; p++, k++)
                up[k] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
            up[k] = '\0';
            // collapse chevron
            bool fold = cat_collapsed(row->ch->id);
            int mentions=0;bool unread=false;
            if(g)for(int j=0;j<g->channel_count;j++){channel *ch=&g->channels[j];if(!ch->hidden&&!strcmp(ch->parent_id,row->ch->id)){mentions+=ch->mentions;unread|=ch->unread;}}
            if(fold)pi_draw(PI_CARET_RIGHT,SIDE_X+16,y+rowh/2,17,COL_TEXT_MUTED);else pi_draw(PI_ARROW_DOWN,SIDE_X+16,y+rowh/2,17,COL_TEXT_MUTED);
            ui_text_bold_clip(SIDE_X+32,y+7,FS_TINY,unread&&fold?COL_TEXT_BRIGHT:COL_TEXT_MUTED,up,SIDE_W-76);
            if(fold&&mentions>0){char mb[8];snprintf(mb,sizeof mb,"%d",mentions>99?99:mentions);int bw=ui_text_bold_w(FS_TINY,mb)+10;ui_rounded_rect(SIDE_X+SIDE_W-bw-8,y+6,bw,22,7,COL_RED);ui_text_bold(SIDE_X+SIDE_W-bw-3,y+6,FS_TINY,COL_WHITE,mb);}
        } else {
            bool sel = (s_chan_sel < s_sel_count && s_selectable[s_chan_sel] == r);
            bool unread = row->ch->unread;
            int  mentions = row->ch->mentions;
            int active_voice=sidebar_voice_row(r,home),baseh=active_voice?48:rowh;
            if (sel) {ui_rounded_rect(SIDE_X+7,y+2,SIDE_W-14,baseh-4,12,COL_SELECTED);ui_rounded_rect(SIDE_X+7,y+7,3,baseh-14,2,COL_BLURPLE);}
            int text_y = y + (baseh - FS_CHANNEL) / 2 - 2;
            // unread pill on the far left
            if (unread && !sel)
                ui_rounded_rect(SIDE_X + 2, y + rowh / 2 - 5, 4, 8, 2, COL_WHITE);
            unsigned col = (sel || unread) ? COL_TEXT_BRIGHT : COL_TEXT_MUTED;

            if (home) {
                char durl[256] = "";
                if (row->ch->avatar[0] && row->ch->type == CH_GROUP_DM)
                    snprintf(durl, sizeof(durl),
                             "https://cdn.discordapp.com/channel-icons/%s/%s.png?size=64",
                             row->ch->id, row->ch->avatar);
                else if (row->ch->avatar[0] && row->ch->recipient_id[0])
                    snprintf(durl, sizeof(durl),
                             "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                             row->ch->recipient_id, row->ch->avatar);
                draw_avatar(SIDE_X + 30, y + rowh / 2, 20, durl, row->ch->name, COL_BLURPLE);
                bool partial=false;store_lock();int count=store_dm_badge(row->ch,&partial);store_unlock();
                draw_unread_badge(SIDE_X+SIDE_W-25,y+rowh/2,count,partial,sel?COL_SELECTED:COL_SIDEBAR);
                if (sel) ui_rounded_rect(SIDE_X + 2, y + 7, 3, rowh - 14, 1, COL_BLURPLE);
                if (unread) ui_text_bold_clip(SIDE_X + 59, text_y, FS_CHANNEL, col, row->ch->name, SIDE_W - 105);
                else        ui_text_clip(SIDE_X + 59, text_y, FS_CHANNEL, col, row->ch->name, SIDE_W - 105);
            } else if(active_voice){
                unsigned c=voice_media_ready()?COL_GREEN:COL_TEXT_MUTED;
                pi_draw(PI_SPEAKER_HIGH,SIDE_X+24,y+24,23,c);
                unsigned sec=voice_elapsed_seconds();char dur[20];
                if(!voice_clock_started())snprintf(dur,sizeof dur,"--:--");else if(sec>=3600)snprintf(dur,sizeof dur,"%u:%02u:%02u",sec/3600,(sec/60)%60,sec%60);else snprintf(dur,sizeof dur,"%02u:%02u",sec/60,sec%60);
                int dw=ui_text_w(FS_TINY,dur);ui_text(SIDE_X+SIDE_W-12-dw,y+14,FS_TINY,c,dur);
                ui_text_clip(SIDE_X+40,text_y,FS_CHANNEL,col,row->ch->name,SIDE_W-58-dw);
                for(int i=0;i<sidebar_voice_n;i++){
                    int py=y+48+i*32;if(py+32<=top||py>=bot)continue;
                    voice_peer *p=&sidebar_voice_peers[i];char name[80]={0},av[40]={0},url[256];
                    store_lock();int known=store_user_identity(p->id,name,av);store_unlock();
                    if(!known){snprintf(name,sizeof name,"%s",TR("Participant","Participante"));call_identity_request(p->id);}
                    call_avatar_url(p->id,av,url);
                    int local_muted=voice_peer_is_muted(p->id);
                    int speaking=!p->muted&&!local_muted&&voice_peer_speaking(p->id);
                    if(speaking)ui_rounded_rect(SIDE_X+43,py+1,30,30,15,COL_GREEN);
                    draw_avatar(SIDE_X+58,py+16,13,url,name,COL_BLURPLE);
                    ui_text_clip(SIDE_X+79,py+6,FS_SMALL,speaking?COL_GREEN:COL_TEXT_MUTED,name,SIDE_W-108);
                    if(local_muted)pi_draw(PI_SPEAKER_SLASH,SIDE_X+SIDE_W-17,py+16,17,COL_RED);
                    else if(p->muted)pi_draw(p->deafened?PI_HEADPHONES_SLASH:PI_MICROPHONE_SLASH,SIDE_X+SIDE_W-17,py+16,17,COL_TEXT_MUTED);
                }
            } else if (ch_is_thread(row->ch->type)) {
                // Thread: indented under its parent with a branch connector.
                int tx = SIDE_X + 34;
                ui_rect(SIDE_X + 22, y - 2, 2, rowh / 2, COL_DIVIDER);  // stub
                ui_rect(SIDE_X + 22, y + rowh / 2 - 3, 9, 2, COL_DIVIDER);  // hook
                if (unread) ui_text_bold_clip(tx, text_y, FS_CHANNEL, col, row->ch->name, SIDE_W - 52);
                else        ui_text_clip(tx, text_y, FS_CHANNEL, col, row->ch->name, SIDE_W - 52);
            } else {
                int ty = row->ch->type;
                const char *pfx = (ty == CH_FORUM)    ? "\xF0\x9F\x93\x8B"  // forum
                                : (ty == CH_VOICE)    ? "\xF0\x9F\x94\x8A"  // speaker
                                : (ty == CH_ANNOUNCE) ? "\xF0\x9F\x93\xA2"  // megaphone
                                : "#";
                // Experimental voice remains opt-in at build time.
                unsigned ccol = (ty == CH_VOICE && !VOICE_JOIN_ENABLE) ? COL_TEXT_MUTED : col;
                if (unread && ty != CH_VOICE) {
                    ui_text_bold(SIDE_X + 16, text_y, FS_CHANNEL, ccol, pfx);
                    ui_text_bold_clip(SIDE_X + 36, text_y, FS_CHANNEL, ccol, row->ch->name, SIDE_W - 66);
                } else {
                    ui_text(SIDE_X + 16, text_y, FS_CHANNEL, ccol, pfx);
                    ui_text_clip(SIDE_X + 36, text_y, FS_CHANNEL, ccol, row->ch->name, SIDE_W - 66);
                }
            }
            // Server mentions stay on the right; private counters sit on avatars.
            if (!home && !active_voice && mentions > 0) {
                char mb[8]; snprintf(mb, sizeof(mb), "%d", mentions > 99 ? 99 : mentions);
                int bw = ui_text_bold_w(FS_TINY, mb) + 12;
                ui_rounded_rect(SIDE_X + SIDE_W - bw - 10, y + 2, bw, 16, 8, COL_RED);
                ui_text_bold(SIDE_X + SIDE_W - bw - 10 + 6, y + 1, FS_TINY, COL_WHITE, mb);
            }
        }
        y += rowh;
    }

    ui_rect(SIDE_X,0,SIDE_W,top,COL_SIDEBAR); // mask rows and fixed navigation

    // Server banner behind the header (cropped to the header height so it never
    // spills over the rows), with a dark scrim under the name for legibility.
    if (!home && g && g->banner[0] && g->id[0]) {
        char burl[256];
        const char *ext = (g->banner[0] == 'a' && g->banner[1] == '_') ? "gif" : "png";
        snprintf(burl, sizeof(burl),
                 "https://cdn.discordapp.com/banners/%s/%s.%s?size=480", g->id, g->banner, ext);
        vita2d_texture *t = imagecache_get_anim(burl, now_ms());
        if (t) {
            float tw = vita2d_texture_get_width(t), th = vita2d_texture_get_height(t);
            if (tw < 1) tw = 1; if (th < 1) th = 1;
            float s = (float)SIDE_W / tw;
            float srch = TOPBAR_H / s; if (srch > th) srch = th;  // crop to header
            vita2d_draw_texture_part_scale(t, SIDE_X, 0, 0, 0, tw, srch, s, s);
            ui_rect(SIDE_X, TOPBAR_H - 22, SIDE_W, 22, 0x99000000u);  // scrim
        }
    }

    ui_text_bold_clip(SIDE_X + 14, 14, FS_HEADER, COL_TEXT_BRIGHT,
                      home ? TR("Quick navigation","Navegação rápida") : (g ? g->name : TR("No servers","Sem servidores")),
                      home ? SIDE_W - 24 : SIDE_W - 90);
    // Boost-tier badge in the header's bottom-right (pink pill, "Lv N").
    if (!home && g && g->premium_tier > 0) {
        char lv[12]; snprintf(lv, sizeof(lv), "Lv %d", g->premium_tier);
        int pw = 30, px = SIDE_X + SIDE_W - pw - 8, py = TOPBAR_H - 16;
        ui_rounded_rect(px, py, pw, 14, 4, 0xFFFA73FFu);  // Nitro boost pink
        ui_text(px + 5, py + 1, FS_TINY, COL_WHITE, lv);
    }
    ui_rect(SIDE_X, TOPBAR_H, SIDE_W, 1, COL_GUILDBAR);
    s_friends_btn[2]=0;
    if(home){
        const char *lab[]={TR("Personal notes","Notas pessoais"),TR("Discover","Descubra"),TR("Favorites","Favoritos")};
        for(int i=0;i<3;i++){
            int yy=TOPBAR_H+3+i*38;
            ui_rounded_rect(SIDE_X+8,yy,SIDE_W-16,35,7,COL_ELEVATED);
            pi_draw(i==0?PI_NOTEPAD:i==1?PI_COMPASS:PI_STAR,SIDE_X+25,yy+17,26,COL_TEXT_MUTED);
            ui_text_clip(SIDE_X+46,yy+7,FS_SMALL,COL_TEXT_BRIGHT,lab[i],SIDE_W-52);
        }
        ui_text_bold_clip(SIDE_X+10,top-21,FS_TINY,COL_TEXT_MUTED,TR("DIRECT MESSAGES","MENSAGENS DIRETAS"),SIDE_W-20);
    }
    // Guild view: "Mark Read" button when the server has unread channels.
    s_markread_btn[2] = 0;
    if (!home && g) {
        int unread = 0;
        for (int i = 0; i < g->channel_count; i++) if (g->channels[i].unread) { unread = 1; break; }
        if (unread) {
            int bw = 84, bx = SIDE_X + SIDE_W - bw - 8, by = 11, bh = 22;
            ui_rounded_rect(bx, by, bw, bh, 6, COL_ELEVATED);
            ui_text(bx + 8, by + 4, FS_TINY, COL_TEXT_BRIGHT, TR("\xE2\x9C\x93 Mark Read","Marcar lido"));
            s_markread_btn[0] = bx; s_markread_btn[1] = by; s_markread_btn[2] = bw; s_markread_btn[3] = bh;
        }
    }

    if (home && s_sel_count == 0)
        ui_text(SIDE_X+14,top+14,FS_SMALL,COL_TEXT_MUTED,
                TR("No conversations yet.","Nenhuma conversa."));

    // Mobile-style bottom navigation; the list is clipped above this strip.
    int nav_y = SCREEN_H - NAV_H;
    ui_rect(SIDE_X, sidebar_bottom(), SIDE_W, SCREEN_H - sidebar_bottom(), COL_GUILDBAR);
    if (voice_active()) {
        int vy = sidebar_bottom();
        ui_rect(SIDE_X, vy, SIDE_W, VOICE_BAR_H, COL_ELEVATED);
        ui_text_bold_clip(SIDE_X + 10, vy + 3, FS_SMALL,
                          voice_media_ready()?COL_GREEN:COL_TEXT_BRIGHT,
                          voice_media_ready()?TR("Voice ready","Voz pronta"):voice_connected()?TR("Waiting for keys","Aguardando chaves"):TR("Call details >","Detalhes da call >"), SIDE_W-112);
        ui_text_clip(SIDE_X + 10, vy + 22, FS_TINY, COL_TEXT_MUTED,
                     voice_audio_received()?TR("Audio received","Áudio recebido"):voice_status(), SIDE_W - 112);
        bool mic=voice_audio_mic_available();bool muted=voice_audio_muted();
        ui_rounded_rect(SIDE_X+SIDE_W-100,vy+6,46,32,10,!mic?COL_ELEVATED:muted?COL_RED:COL_GREEN);
        pi_draw(muted?PI_MICROPHONE_SLASH:PI_MICROPHONE,SIDE_X+SIDE_W-77,vy+22,24,COL_WHITE);
        ui_rounded_rect(SIDE_X + SIDE_W - 48, vy + 6, 42, 32, 10, COL_RED);
        ui_text(SIDE_X + SIDE_W - 41, vy + 15, FS_TINY, COL_WHITE, TR("Leave","Sair"));
    }
    ui_rect(SIDE_X, nav_y, SIDE_W, 1, COL_DIVIDER);
    // Desktop-style fixed account strip (avatar in rail, name and controls here).
    ui_rounded_rect(SIDE_X+4,nav_y+4,SIDE_W-8,NAV_H-8,8,COL_ELEVATED);
    ui_text_bold_clip(SIDE_X+12,nav_y+8,FS_SMALL,COL_TEXT_BRIGHT,store_me_name(),SIDE_W-(voice_active()?128:92));
    const char *st=s_my_status==1?TR("Online","Online"):s_my_status==2?TR("Idle","Ausente"):s_my_status==3?TR("Do not disturb","Não perturbe"):TR("Invisible","Invisível");
    ui_text_clip(SIDE_X+12,nav_y+31,FS_TINY,COL_TEXT_MUTED,st,SIDE_W-(voice_active()?128:92));
    if(voice_active())pi_draw(voice_deafened()?PI_HEADPHONES_SLASH:PI_HEADPHONES,SIDE_X+SIDE_W-96,nav_y+29,22,voice_deafened()?COL_RED:COL_TEXT_BRIGHT);
    pi_draw(voice_active()&&!voice_audio_muted()?PI_MICROPHONE:PI_MICROPHONE_SLASH,SIDE_X+SIDE_W-58,nav_y+29,22,voice_active()?(voice_audio_muted()?COL_RED:COL_GREEN):COL_TEXT_MUTED);
    pi_draw(PI_GEAR,SIDE_X+SIDE_W-20,nav_y+29,22,COL_TEXT_BRIGHT);
}

// Cache of shaped (circle/squircle) RGBA icon textures: mask each source into an
// anti-aliased shape once, keyed by url+shape; rebuilt if the source re-decodes.
#define ICON_CACHE_MAX 192
typedef struct {
    char            url[256];
    int             shape;  // 0 = circle, 1 = squircle
    vita2d_texture *src;  // source it was built from (detects re-decode)
    vita2d_texture *tex;  // the masked result (we own it)
    unsigned        last_use;  // LRU clock
} icon_entry;
static icon_entry     s_iconcache[ICON_CACHE_MAX];
static unsigned       s_icon_clock;
// Textures may be sampled by already-submitted GPU work. Never destroy a
// cached texture inside a draw scene, even if the retirement queue is full.
static vita2d_texture *s_icon_grave[ICON_CACHE_MAX];
static int s_icon_ngrave;

static bool icon_retire(vita2d_texture *t)
{
    if(!t)return true;
    if(s_icon_ngrave>=ICON_CACHE_MAX)return false;
    s_icon_grave[s_icon_ngrave++]=t;
    return true;
}

// Main/render thread, strictly before vita2d_start_drawing(). A real GPU
// completion fence replaces the previous assumption of two elapsed frames.
void browser_gpu_maintenance(void)
{
    if(!s_icon_ngrave)return;
    vita2d_wait_rendering_done();
    while(s_icon_ngrave)vita2d_free_texture(s_icon_grave[--s_icon_ngrave]);
}

static void icon_reset(void)
{
    // No stale account textures or source pointers across a session switch.
    vita2d_wait_rendering_done();
    while(s_icon_ngrave)vita2d_free_texture(s_icon_grave[--s_icon_ngrave]);
    for(int i=0;i<ICON_CACHE_MAX;i++)
        if(s_iconcache[i].tex)vita2d_free_texture(s_iconcache[i].tex);
    memset(s_iconcache,0,sizeof s_iconcache);
    s_icon_clock=0;
}

// Coverage (0..1) of pixel (u,v in [0,1]) inside the inscribed circle.
static float icon_cov_circle(float u, float v)
{
    float du = (u - 0.5f) * 2.0f, dv = (v - 0.5f) * 2.0f;
    float d  = sqrtf(du * du + dv * dv);  // 0 center .. 1 at the edge midpoints
    const float e = 0.05f;  // AA ramp width (of the radius)
    if (d <= 1.0f - e) return 1.0f;
    if (d >= 1.0f)     return 0.0f;
    return (1.0f - d) / e;
}

// Coverage of (u,v) inside a rounded square with normalized corner radius cr.
static float icon_cov_squircle(float u, float v, float cr)
{
    float dx = fabsf(u - 0.5f) - (0.5f - cr);
    float dy = fabsf(v - 0.5f) - (0.5f - cr);
    if (dx < 0) dx = 0;
    if (dy < 0) dy = 0;
    float d = sqrtf(dx * dx + dy * dy);  // 0 inside .. cr at the corner edge
    const float e = 0.03f;
    if (d <= cr - e) return 1.0f;
    if (d >= cr)     return 0.0f;
    return (cr - d) / e;
}

// Build a masked copy of `src` (RGB copied straight, alpha scaled by coverage).
static vita2d_texture *icon_build(int shape, vita2d_texture *src)
{
    int sw = (int)vita2d_texture_get_width(src);
    int sh = (int)vita2d_texture_get_height(src);
    if (sw < 2 || sh < 2) return NULL;
    vita2d_texture *d = vita2d_create_empty_texture(sw, sh);
    if (!d) return NULL;
    const unsigned char *sp = vita2d_texture_get_datap(src);
    unsigned char       *dp = vita2d_texture_get_datap(d);
    unsigned ss = vita2d_texture_get_stride(src), ds = vita2d_texture_get_stride(d);
    if(!sp||!dp||ss<(unsigned)sw*4||ds<(unsigned)sw*4){
        // Never submitted: still retire outside the scene. Caller reserves a slot.
        icon_retire(d);return NULL;
    }
    float cr = (shape == 1) ? 0.30f : 0.0f;  // = (half*3/5)/(2*half), the placeholder radius
    for (int y = 0; y < sh; y++) {
        const unsigned char *srow = sp + (size_t)y * ss;
        unsigned char       *drow = dp + (size_t)y * ds;
        float v = (y + 0.5f) / sh;
        for (int x = 0; x < sw; x++) {
            float u = (x + 0.5f) / sw;
            float c = shape ? icon_cov_squircle(u, v, cr) : icon_cov_circle(u, v);
            const unsigned char *s = srow + x * 4;
            unsigned char       *o = drow + x * 4;
            o[0] = s[0]; o[1] = s[1]; o[2] = s[2];
            o[3] = (unsigned char)((int)(s[3] * c + 0.5f));
        }
    }
    return d;
}

// Shaped texture for `url` (cached; built on first use), or NULL if the source
// image isn't decoded yet. shape: 0 circle, 1 squircle.
static vita2d_texture *icon_shaped(const char *url, int shape)
{
    vita2d_texture *src = imagecache_get(url);  // keeps the source LRU-warm
    s_icon_clock++;
    for (int i = 0; i < ICON_CACHE_MAX; i++) {
        icon_entry *e = &s_iconcache[i];
        if (e->tex && e->shape == shape && strcmp(e->url, url) == 0) {
            if (src && e->src != src && s_icon_ngrave<ICON_CACHE_MAX) {  // source re-decoded: rebuild
                vita2d_texture *nt = icon_build(shape, src);
                if (nt) { icon_retire(e->tex); e->tex = nt; e->src = src; }
            }
            e->last_use = s_icon_clock;
            return e->tex;  // keep our copy even if src NULL
        }
    }
    if (!src || s_icon_ngrave>=ICON_CACHE_MAX) return NULL;  // retry next frame
    // Choose an empty slot, else evict the LRU.
    int slot = -1;
    for (int i = 0; i < ICON_CACHE_MAX; i++)
        if (!s_iconcache[i].tex) { slot = i; break; }
    if (slot < 0) {
        unsigned oldest = 0xffffffffu;
        for (int i = 0; i < ICON_CACHE_MAX; i++)
            if (s_iconcache[i].last_use < oldest) { oldest = s_iconcache[i].last_use; slot = i; }
        if(!icon_retire(s_iconcache[slot].tex))return NULL;
        s_iconcache[slot].tex = NULL;
        if(s_icon_ngrave>=ICON_CACHE_MAX)return NULL;
    }
    vita2d_texture *nt = icon_build(shape, src);
    if (!nt) return NULL;
    icon_entry *e = &s_iconcache[slot];
    e->tex = nt; e->src = src; e->shape = shape; e->last_use = s_icon_clock;
    snprintf(e->url, sizeof(e->url), "%s", url);
    return e->tex;
}

// Draw a circular avatar from `url` (via the shaped-icon cache); until it loads,
// draw the lettered placeholder. Centered at (cx,cy), radius r.
static void draw_avatar(int cx, int cy, int r, const char *url,
                        const char *fallback_name, unsigned bg)
{
    vita2d_texture *t = (url && url[0]) ? icon_shaped(url, 0) : NULL;
    if (!t) { ui_avatar_placeholder(cx, cy, r, fallback_name, bg); return; }
    float sw = vita2d_texture_get_width(t), sh = vita2d_texture_get_height(t);
    if (sw < 1) sw = 1; if (sh < 1) sh = 1;
    vita2d_draw_texture_scale(t, cx - r, cy - r, (2.0f * r) / sw, (2.0f * r) / sh);
}

// Guild icons are squircles (rounded squares), not circles. `half` is half the
// icon's side length.
static void draw_guild_icon(int cx, int cy, int half, const char *url,
                            const char *name, unsigned bg)
{
    int cr = (half * 3) / 5;  // placeholder corner radius
    vita2d_texture *t = (url && url[0]) ? icon_shaped(url, 1) : NULL;
    if (!t) {
        ui_rounded_rect(cx - half, cy - half, 2 * half, 2 * half, cr, bg);
        char in[2] = { (name && name[0]) ? name[0] : '?', 0 };
        if (in[0] >= 'a' && in[0] <= 'z') in[0] -= 32;
        int lw = ui_text_bold_w(FS_HEADER, in);
        ui_text_bold(cx - lw / 2, cy - 12, FS_HEADER, COL_WHITE, in);
        return;
    }
    float sw = vita2d_texture_get_width(t), sh = vita2d_texture_get_height(t);
    if (sw < 1) sw = 1; if (sh < 1) sh = 1;
    vita2d_draw_texture_scale(t, cx - half, cy - half,
                              (2.0f * half) / sw, (2.0f * half) / sh);
}

// Fit an image within a sensible box while preserving aspect.
static void image_dims(const message *m, int tw, int *dw, int *dh)
{
    int w = m->img_w, h = m->img_h;
    if (w <= 0 || h <= 0) { *dw = 220; *dh = 140; return; }
    int maxw = tw < 350 ? tw : 350, maxh = 240;
    if (w > maxw) { h = (int)((long long)h * maxw / w); w = maxw; }
    if (h > maxh) { w = (int)((long long)w * maxh / h); h = maxh; }
    *dw = w < 60 ? 60 : w; *dh = h < 40 ? 40 : h;
}

// Draw a message's image attachment scaled into the layout box, or a
// placeholder card while it loads or if it's too large to decode.
static void draw_message_image(int x, int y, const message *m, int tw)
{
    int dw, dh; image_dims(m, tw, &dw, &dh);
    if (m->image_url[0] && s_nimghit < 24) {  // tap-to-zoom hit-box
        img_hit *ih = &s_imghit[s_nimghit++];
        snprintf(ih->url, sizeof(ih->url), "%s", m->image_url);
        ih->x0 = x; ih->y0 = y; ih->x1 = x + dw; ih->y1 = y + dh;
    }
    vita2d_texture *t = m->image_url[0]
                        ? imagecache_get_anim(m->image_url, now_ms()) : NULL;
    if (t) {
        float ntw = vita2d_texture_get_width(t), nth = vita2d_texture_get_height(t);
        if (ntw < 1) ntw = 1; if (nth < 1) nth = 1;
        vita2d_draw_texture_scale(t, x, y, (float)dw / ntw, (float)dh / nth);
    } else {
        ui_rounded_rect(x, y, dw, dh, 8, COL_SIDEBAR);
        const char *label = TR("[ Image ]","[ Imagem ]");
        int lw = ui_text_w(FS_SMALL, label);
        ui_text(x + dw / 2 - lw / 2, y + dh / 2 - 8, FS_SMALL, COL_TEXT_MUTED, label);
    }
}

// Video attachment: the poster still (if the proxy gave one) with a play-button
// overlay; tapping plays it fullscreen.
static void draw_message_video(int x, int y, const message *m, int tw)
{
    int dw, dh; image_dims(m, tw, &dw, &dh);
    if (m->image_url[0]) {
        draw_message_image(x, y, m, tw);  // poster (records the zoom hit)
    } else {
        ui_rounded_rect(x, y, dw, dh, 8, RGBA8(0x18, 0x19, 0x1c, 0xFF));
    }
    if (m->video_url[0] && s_nvidhit < 8) {  // tap-to-play hit-box
        vid_hit *vh = &s_vidhit[s_nvidhit++];
        vh->x0 = x; vh->y0 = y; vh->x1 = x + dw; vh->y1 = y + dh;
        snprintf(vh->url, sizeof(vh->url), "%s", m->video_url);
    }
    int pcx = x + dw / 2, pcy = y + dh / 2;
    vita2d_draw_fill_circle(pcx, pcy, 24, RGBA8(0, 0, 0, 0xB0));
    ui_text_bold(pcx - 9, pcy - 18, FS_TITLE, COL_WHITE, "\xE2\x96\xB6");  // play
    ui_text(x + 8, y + dh - 22, FS_TINY, COL_WHITE, TR("Video","Vídeo"));
}

#define INV_TILE_W 380
#define INV_TILE_H 96
// Discord-style rich invite tile: splash background, server icon, name, online/
// member counts, and a Join button (Go if already a member).
static void draw_invite_tile(int x, int y, const message *m, int tw)
{
    int w = tw < INV_TILE_W ? tw : INV_TILE_W, h = INV_TILE_H;
    ui_rounded_rect(x, y, w, h, 8, COL_SIDEBAR);
    struct inv_entry *e = inv_get(m->invite_code);
    ui_text_bold(x + 12, y + 8, FS_TINY, COL_TEXT_MUTED, TR("YOU'VE BEEN INVITED TO JOIN A SERVER","VOCÊ RECEBEU UM CONVITE"));

    if (!e || e->state == 1) {
        ui_text(x + 12, y + 40, FS_SMALL, COL_TEXT_MUTED, TR("Loading invite...","Carregando convite..."));
        return;
    }
    if (e->state == 3) {
        ui_text(x + 12, y + 40, FS_SMALL, COL_TEXT_MUTED, TR("Invite invalid or expired.","Convite inválido ou expirado."));
        return;
    }
    discord_invite *iv = &e->info;
    // Splash background (dimmed) if the server has one.
    if (iv->splash[0] && iv->guild_id[0]) {
        char surl[256];
        snprintf(surl, sizeof(surl),
                 "https://cdn.discordapp.com/splashes/%s/%s.jpg?size=480", iv->guild_id, iv->splash);
        vita2d_texture *t = imagecache_get(surl);
        if (t) {
            float ntw = vita2d_texture_get_width(t), nth = vita2d_texture_get_height(t);
            if (ntw < 1) ntw = 1; if (nth < 1) nth = 1;
            float s = (float)w / ntw; int dhh = (int)(nth * s);
            vita2d_draw_texture_scale(t, x, y, s, s);
            if (dhh > h) ui_rect(x, y + h, w, dhh - h, COL_CHAT);  // mask spill
            ui_rect(x, y, w, h, RGBA8(0x0e, 0x0f, 0x11, 0xC0));  // dim overlay
            ui_rounded_rect(x, y, w, 18, 8, COL_SIDEBAR);  // re-round top
            ui_text_bold(x + 12, y + 8, FS_TINY, COL_TEXT_MUTED, TR("YOU'VE BEEN INVITED TO JOIN A SERVER","VOCÊ RECEBEU UM CONVITE"));
        }
    }
    // Server icon.
    char iurl[256] = "";
    if (iv->icon[0] && iv->guild_id[0])
        snprintf(iurl, sizeof(iurl),
                 "https://cdn.discordapp.com/icons/%s/%s.png?size=64", iv->guild_id, iv->icon);
    draw_guild_icon(x + 34, y + 54, 22, iurl, iv->name, COL_BLURPLE);
    // Name + counts.
    ui_text_bold_clip(x + 66, y + 34, FS_BODY, COL_TEXT_BRIGHT, iv->name, w - 66 - 96);
    char counts[64];
    snprintf(counts, sizeof(counts), "\xE2\x97\x8F %d Online   \xE2\x97\x8B %d Members",
             iv->online, iv->members);
    ui_text(x + 66, y + 58, FS_TINY, COL_TEXT_MUTED, counts);
    // Join / Go button.
    int joined = store_find_guild(iv->guild_id) != NULL;
    int bw = 74, bx = x + w - bw - 12, by = y + h / 2 - 14, bh = 28;
    ui_rounded_rect(bx, by, bw, bh, 6, joined ? COL_ELEVATED : COL_GREEN);
    const char *bl = joined ? TR("Joined","Entrou") : TR("Join","Entrar");
    ui_text_bold(bx + bw / 2 - ui_text_bold_w(FS_SMALL, bl) / 2, by + 6, FS_SMALL, COL_WHITE, bl);
    if (s_ninvhit < 16) {
        inv_hit *ih = &s_invhit[s_ninvhit++];
        ih->x0 = bx; ih->y0 = by; ih->x1 = bx + bw; ih->y1 = by + bh;
        snprintf(ih->code, sizeof(ih->code), "%s", m->invite_code);
        snprintf(ih->guild_id, sizeof(ih->guild_id), "%s", iv->guild_id);
        ih->joined = joined;
    }
}

static void human_size(long long b, char *out, size_t cap)
{
    if (b >= (1 << 20))      snprintf(out, cap, "%.1f MB", b / 1048576.0);
    else if (b >= (1 << 10)) snprintf(out, cap, "%.1f KB", b / 1024.0);
    else                     snprintf(out, cap, "%lld B", b);
}

// A non-image attachment shown as a Discord-style file card.
static void draw_message_file(int x, int y, const message *m, int tw)
{
    int cw = tw < 340 ? tw : 340, ch = 52;
    ui_rounded_rect(x, y, cw, ch, 8, COL_SIDEBAR);
    if(m->has_audio){
        ui_rounded_rect(x+8,y+7,38,38,8,COL_BLURPLE);ui_text_bold(x+20,y+16,FS_SMALL,COL_WHITE,"> ");
        ui_text_bold_clip(x+52,y+5,FS_SMALL,COL_TEXT_BRIGHT,m->file_name,cw-64);
        ui_text_clip(x+52,y+28,FS_TINY,COL_TEXT_MUTED,TR("Play audio recording","Reproduzir gravação"),cw-64);
        if(s_naudiohit<16&&y+ch>TOPBAR_H&&y<CHAT_BOTTOM){int i=s_naudiohit++;snprintf(s_audiohit[i].url,600,"%s",m->video_url);snprintf(s_audiohit[i].name,96,"%s",m->file_name);s_audiohit[i].x0=x;s_audiohit[i].y0=y;s_audiohit[i].x1=x+cw;s_audiohit[i].y1=y+ch;}return;
    }
    ui_rounded_rect(x + 10, y + 10, 32, 32, 6, COL_BLURPLE);  // file icon
    ui_text_bold(x + 20, y + 16, FS_SMALL, COL_WHITE, "\xE2\xAC\x87");  // down arrow
    char sz[24]; human_size(m->file_size, sz, sizeof(sz));
    ui_text_clip(x + 52, y + 8, FS_SMALL, COL_TEXT_LINK, m->file_name, cw - 64);
    ui_text(x + 52, y + 28, FS_TINY, COL_TEXT_MUTED, sz);
}


static int attachment_height(const message_attachment *a,int tw,int *dw,int *dh){
    int w=tw<340?tw:340,h=52;if(w<1)w=1;
    if(a->kind){
        int maxw=tw<350?tw:350;if(maxw<1)maxw=1;
        w=a->w>0?a->w:320;h=a->h>0?a->h:180;
        if(w>maxw){h=(int)((long long)h*maxw/w);w=maxw;}
        if(h>240){w=(int)((long long)w*240/h);h=240;}
        if(w<1)w=1;if(h<1)h=1;
    }
    if(dw)*dw=w;if(dh)*dh=h;return h+(a->kind?28:8);
}
static void draw_attachment(int x,int y,const message *m,const message_attachment *a,int tw){
    int w,h;int full=attachment_height(a,tw,&w,&h);
    if(y+full<=TOPBAR_H||y>=CHAT_BOTTOM)return;
    ui_rounded_rect(x,y,w,h,8,COL_SIDEBAR);
    if(a->kind){
        vita2d_texture *t=a->preview[0]?imagecache_get_anim(a->preview,now_ms()):NULL;
        if(t){float iw=vita2d_texture_get_width(t),ih=vita2d_texture_get_height(t);if(iw>0&&ih>0)vita2d_draw_texture_scale(t,x,y,w/iw,h/ih);}
        else ui_text_clip(x+8,y+8,FS_TINY,COL_TEXT_MUTED,a->kind==2?TR("Video","Vídeo"):TR("Image","Imagem"),w-16);
        if(a->kind==2){vita2d_draw_fill_circle(x+w/2,y+h/2,20,RGBA8(0,0,0,0xB0));ui_text_bold(x+w/2-8,y+h/2-12,FS_BODY,COL_WHITE,">");}
        ui_text_clip(x,y+h+3,FS_TINY,COL_TEXT_MUTED,a->name,tw);
    }else{
        pi_draw(PI_ARROW_DOWN,x+25,y+26,26,COL_WHITE);
        ui_text_clip(x+50,y+6,FS_SMALL,COL_TEXT_LINK,a->name,w-60);
        char size[24];human_size(a->size,size,sizeof size);ui_text_clip(x+50,y+28,FS_TINY,COL_TEXT_MUTED,size,w-60);
    }
    if(s_nattachment_hit<24&&s_have_open){
        int i=s_nattachment_hit++;s_attachment_hit[i].a=*a;
        snprintf(s_attachment_hit[i].cid,24,"%s",s_open_ch.id);snprintf(s_attachment_hit[i].mid,24,"%s",m->id);
        s_attachment_hit[i].x0=x;s_attachment_hit[i].x1=x+w;s_attachment_hit[i].y0=y;s_attachment_hit[i].y1=y+h;
    }
}

#define EMBED_MAXW 400

// Lay out (and optionally draw) an embed's inner content at (x,y) within
// `innerw`. Returns the content height.
static int embed_content(int x, int y, const message *m, int innerw, bool draw)
{
    int cy = y;
    if (m->embed_author[0]) {
        if (draw) ui_text_clip(x, cy, FS_SMALL, COL_TEXT_MUTED, m->embed_author, innerw);
        cy += 18;
    }
    if (m->embed_title[0]) {
        if (draw) ui_richtext_draw(x, cy, FS_BODY, COL_TEXT_LINK, m->embed_title, innerw, 20);
        cy += ui_richtext_height(FS_BODY, m->embed_title, innerw, 20) + 3;
    }
    if (m->embed_desc[0]) {
        if (draw) ui_richtext_draw(x, cy, FS_SMALL, COL_TEXT, m->embed_desc, innerw, 18);
        cy += ui_richtext_height(FS_SMALL, m->embed_desc, innerw, 18) + 4;
    }
    // Fields (name/value). Consecutive inline fields pack two per row; a non-
    // inline field takes the full width. Measure and draw share this walk.
    for (int i = 0; i < m->embed_field_count; ) {
        int two = m->embed_fields[i].inline_ && i + 1 < m->embed_field_count &&
                  m->embed_fields[i + 1].inline_;
        int colw = two ? (innerw - 10) / 2 : innerw;
        int rowh = 0;
        for (int c = 0; c <= (two ? 1 : 0); c++) {
            const char *nm = m->embed_fields[i + c].name;
            const char *vl = m->embed_fields[i + c].value;
            int fx = x + (c ? colw + 10 : 0), fy = cy, fh = 0;
            if (nm[0]) {
                if (draw) ui_text_bold_clip(fx, fy, FS_TINY, COL_TEXT_BRIGHT, nm, colw);
                fy += 15; fh += 15;
            }
            if (vl[0]) {
                if (draw) ui_richtext_draw(fx, fy, FS_TINY, COL_TEXT, vl, colw, 15);
                int vh = ui_richtext_height(FS_TINY, vl, colw, 15);
                fy += vh; fh += vh;
            }
            if (fh > rowh) rowh = fh;
        }
        cy += rowh + 6;
        i += two ? 2 : 1;
    }
    if (m->has_image) {
        if (draw) draw_message_image(x, cy, m, innerw);
        int dw, dh; image_dims(m, innerw, &dw, &dh);
        cy += dh + 4;
    }
    return cy - y;
}

static int embed_height(const message *m, int tw)
{
    if (!m->has_embed) return 0;
    int cw = tw < EMBED_MAXW ? tw : EMBED_MAXW;
    return 10 + embed_content(0, 0, m, cw - 26, false) + 10;
}

// Discord-style embed card: accent bar + panel behind author/title/desc/image.
static void draw_embed(int x, int y, const message *m, int tw)
{
    if (!m->has_embed) return;
    int cw = tw < EMBED_MAXW ? tw : EMBED_MAXW;
    int h  = embed_height(m, tw);
    unsigned bar = m->embed_color
        ? RGBA8((m->embed_color >> 16) & 0xFF, (m->embed_color >> 8) & 0xFF,
                m->embed_color & 0xFF, 0xFF)
        : COL_TEXT_MUTED;  // neutral accent bar, adapts to theme
    ui_rounded_rect(x, y, cw, h, 6, COL_SIDEBAR);
    ui_rect(x, y + 2, 4, h - 4, bar);  // accent bar
    embed_content(x + 14, y + 10, m, cw - 26, true);
}

#define POLL_MAXW  380
#define POLL_ROW_H 30
static int poll_height(const message *m, int tw)
{
    if (!m->has_poll) return 0;
    int cw = tw < POLL_MAXW ? tw : POLL_MAXW;
    int h = 10 + ui_richtext_height(FS_BODY, m->poll_question, cw - 24, 20) + 8;
    h += m->poll_answer_count * (POLL_ROW_H + 6);
    return h + 18;  // footer + padding
}

// Discord-style poll: question + answer bars (share of the vote) + totals.
static void draw_poll(int x, int y, const message *m, int tw)
{
    if (!m->has_poll) return;
    int cw = tw < POLL_MAXW ? tw : POLL_MAXW;
    int h  = poll_height(m, tw);
    ui_rounded_rect(x, y, cw, h, 8, COL_SIDEBAR);
    int ix = x + 12, iy = y + 10, iw = cw - 24;
    ui_richtext_draw(ix, iy, FS_BODY, COL_TEXT_BRIGHT, m->poll_question, iw, 20);
    iy += ui_richtext_height(FS_BODY, m->poll_question, iw, 20) + 8;
    int total = m->poll_total > 0 ? m->poll_total : 1;
    for (int i = 0; i < m->poll_answer_count; i++) {
        int cnt = m->poll_answers[i].count;
        int barw = iw * cnt / total;
        int pct  = m->poll_total > 0 ? cnt * 100 / total : 0;
        ui_rounded_rect(ix, iy, iw, POLL_ROW_H, 6, COL_ELEVATED);
        if (barw > 6)
            ui_rounded_rect(ix, iy, barw, POLL_ROW_H, 6,
                            m->poll_answers[i].me ? COL_BLURPLE : COL_SELECTED);
        char pc[8]; snprintf(pc, sizeof(pc), "%d%%", pct);
        ui_text(ix + iw - ui_text_w(FS_SMALL, pc) - 10, iy + 7, FS_SMALL, COL_TEXT_BRIGHT, pc);
        ui_text_clip(ix + 10, iy + 7, FS_SMALL, COL_TEXT,
                     m->poll_answers[i].text, iw - 60);
        if (!m->poll_finalized && s_nphit < 24) {  // tap-to-vote hit-box
            poll_hit *ph = &s_phit[s_nphit++];
            snprintf(ph->mid, sizeof(ph->mid), "%s", m->id);
            ph->aid = m->poll_answers[i].id;
            ph->x0 = ix; ph->y0 = iy; ph->x1 = ix + iw; ph->y1 = iy + POLL_ROW_H;
        }
        iy += POLL_ROW_H + 6;
    }
    char ft[48];
    snprintf(ft, sizeof(ft), "%d vote%s%s", m->poll_total, m->poll_total == 1 ? "" : "s",
             m->poll_finalized ? " \xE2\x80\xA2 final" : "");
    ui_text(ix, iy, FS_TINY, COL_TEXT_MUTED, ft);
}

#define RX_H     24
#define RX_GAP    6
#define RX_EMOJI  16

static int reaction_pill_w(const reaction *r)
{
    char cnt[16]; snprintf(cnt, sizeof(cnt), "%d", r->count);
    return 8 + RX_EMOJI + 5 + ui_text_w(FS_SMALL, cnt) + 8;
}

// Lay out (and optionally draw) the reaction pills for `m` within width `tw`,
// wrapping to new rows like Discord. Returns the total height consumed.
static int draw_reactions(int x, int y, const message *m, int tw, bool draw)
{
    if (m->reaction_count <= 0) return 0;
    int cx = x, cy = y, rows = 1;
    for (int i = 0; i < m->reaction_count; i++) {
        const reaction *r = &m->reactions[i];
        int pw = reaction_pill_w(r);
        if (cx + pw > x + tw && cx > x) { cx = x; cy += RX_H + RX_GAP; rows++; }
        if (draw) {
            unsigned bg = r->me ? COL_SELECTED : COL_ELEVATED;  // themed so light reads
            ui_rounded_rect(cx, cy, pw, RX_H, 8, bg);
            if (r->me) {  // blurple outline when you reacted
                ui_rect(cx, cy, pw, 1, COL_BLURPLE);
                ui_rect(cx, cy + RX_H - 1, pw, 1, COL_BLURPLE);
                ui_rect(cx, cy, 1, RX_H, COL_BLURPLE);
                ui_rect(cx + pw - 1, cy, 1, RX_H, COL_BLURPLE);
            }
            int ex = cx + 8, ey = cy + (RX_H - RX_EMOJI) / 2;
            if (r->emoji_id[0]) {
                // custom emoji: Discord CDN sprite
                char url[128];
                snprintf(url, sizeof(url),
                    "https://cdn.discordapp.com/emojis/%s.png?size=32", r->emoji_id);
                vita2d_texture *t = imagecache_get(url);
                if (t) {
                    float twd = vita2d_texture_get_width(t);
                    float thd = vita2d_texture_get_height(t);
                    if (twd < 1) twd = 1; if (thd < 1) thd = 1;
                    vita2d_draw_texture_part_scale(t, ex, ey, 0, 0, twd, thd,
                                                   (float)RX_EMOJI / twd,
                                                   (float)RX_EMOJI / thd);
                }
            } else {  // unicode: bundled atlas
                ui_draw_emoji(r->name, ex, ey, RX_EMOJI);
            }
            char cnt[16]; snprintf(cnt, sizeof(cnt), "%d", r->count);
            ui_text(ex + RX_EMOJI + 5, cy + 4, FS_SMALL,
                    r->me ? COL_TEXT_BRIGHT : COL_TEXT_MUTED, cnt);
            if (s_nrhit < 40) {  // tap-to-toggle hit-box
                react_hit *rh = &s_rhit[s_nrhit++];
                snprintf(rh->mid, sizeof(rh->mid), "%s", m->id);
                if (r->emoji_id[0]) snprintf(rh->emoji, sizeof(rh->emoji), "%s:%s", r->name, r->emoji_id);
                else                snprintf(rh->emoji, sizeof(rh->emoji), "%s", r->name);
                rh->me = r->me;
                rh->x0 = cx; rh->y0 = cy; rh->x1 = cx + pw; rh->y1 = cy + RX_H;
            }
        }
        cx += pw + RX_GAP;
    }
    return rows * RX_H + (rows - 1) * RX_GAP;
}

// Presence status dot with a background ring. status: 0 off,1 on,2 idle,3 dnd;
// <0 draws nothing (unknown).
static void draw_status_dot(int cx, int cy, int status, unsigned ring)
{
    if (status < 0) return;
    unsigned dot = status == 0 ? RGBA8(0x80,0x84,0x8e,0xFF)
                 : status == 2 ? RGBA8(0xf0,0xb2,0x32,0xFF)
                 : status == 3 ? COL_RED : COL_GREEN;
    vita2d_draw_fill_circle(cx, cy, 5, ring);
    vita2d_draw_fill_circle(cx, cy, 3, dot);
}

// ISO8601 UTC time -> "HH:MM" (24h) or "h:MM AM/PM" (12h). out needs >= 12 bytes.
static void hhmm(const char *ts, char *out)
{
    out[0] = '\0';
    if (!ts || strlen(ts) < 16 || ts[10] != 'T') return;
    SceDateTime local;
    if(!settings_local_iso(ts,&local))return;
    int h=local.hour,m=local.minute;
    if (h < 0 || h > 23 || m < 0 || m > 59) return;
    if (g_settings.clock_24h) {
        snprintf(out, 12, "%02d:%02d", h, m);
    } else {
        int h12 = h % 12; if (h12 == 0) h12 = 12;
        snprintf(out, 12, "%d:%02d %s", h12, m, h < 12 ? "AM" : "PM");
    }
}

// True if two ISO8601 timestamps fall on the same calendar day (compares the
// "YYYY-MM-DD" prefix). A missing/short timestamp never forces a divider.
static bool same_day(const char *a, const char *b)
{
    if (!a || !b || strlen(a) < 10 || strlen(b) < 10) return true;
    SceDateTime x,y;
    if(settings_local_iso(a,&x)&&settings_local_iso(b,&y))return x.year==y.year&&x.month==y.month&&x.day==y.day;
    return strncmp(a,b,10)==0;
}

// "2026-08-09T..." -> "August 9, 2026" (the date-divider label, Discord-style).
// Days since a fixed epoch for a civil date (Howard Hinnant's algorithm).
static long civil_days(int y, int mo, int d)
{
    y -= mo <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long)doe - 719468;
}

static void date_label(const char *ts, char *out, size_t n)
{
    const char *mon[12] = { TR("January","Janeiro"),TR("February","Fevereiro"),TR("March","Março"),TR("April","Abril"),TR("May","Maio"),
        TR("June","Junho"),TR("July","Julho"),TR("August","Agosto"),TR("September","Setembro"),TR("October","Outubro"),TR("November","Novembro"),TR("December","Dezembro") };
    out[0] = '\0';
    if (!ts || strlen(ts) < 10 || ts[4] != '-' || ts[7] != '-') return;
    int yr = (ts[0]-'0')*1000 + (ts[1]-'0')*100 + (ts[2]-'0')*10 + (ts[3]-'0');
    int mo = (ts[5]-'0')*10 + (ts[6]-'0');
    int da = (ts[8]-'0')*10 + (ts[9]-'0');
    SceDateTime local;if(settings_local_iso(ts,&local)){yr=local.year;mo=local.month;da=local.day;}
    if (mo < 1 || mo > 12) return;
    SceDateTime now;if(sceRtcGetCurrentClockLocalTime(&now)<0){snprintf(out,n,"%s %d, %d",mon[mo-1],da,yr);return;}
    long diff = civil_days(now.year, now.month, now.day) - civil_days(yr, mo, da);
    if (diff == 0)      snprintf(out, n, TR("Today","Hoje"));
    else if (diff == 1) snprintf(out, n, TR("Yesterday","Ontem"));
    else                snprintf(out, n, "%s %d, %d", mon[mo-1], da, yr);
}

#define DIVIDER_H 32
#define UNREAD_H  26

// A date separator: a hairline across the pane broken by the centered label.
static void draw_date_divider(int x, int y, int w, const char *label)
{
    int midy = y + DIVIDER_H/2;
    ui_rect(x + 12, midy, w - 24, 1, COL_DIVIDER);
    int lw = ui_text_w(FS_TINY, label);
    int lx = x + (w - lw)/2;
    ui_rect(lx - 8, y + 2, lw + 16, DIVIDER_H - 4, COL_CHAT);  // break the line
    ui_text(lx, midy - 8, FS_TINY, COL_TEXT_MUTED, label);
}

// The unread marker: a red hairline across the pane with a "NEW" tag on the
// right, drawn just above the first message the user hasn't read yet.
static void draw_unread_divider(int x, int y, int w)
{
    unsigned red = COL_RED;
    int midy = y + UNREAD_H/2;
    ui_rect(x + 12, midy, w - 24, 1, red);
    const char *nw = "NEW";
    int lw = ui_text_w(FS_TINY, nw);
    int bx = x + w - lw - 20;
    ui_rect(bx - 5, y + 1, lw + 10, UNREAD_H - 2, red);  // tag chip
    ui_text(bx, midy - 8, FS_TINY, COL_WHITE, nw);
}

// DM/Home right panel: friends with live presence (from the global presence
// map), online first then offline. Reuses s_member_scroll/s_member_max.
static void draw_friends_panel(void)
{
    int x0 = SCREEN_W - MEMBER_W;
    ui_rect(x0, 0, MEMBER_W, SCREEN_H, COL_SIDEBAR);

    int fc = 0;
    store_lock();
    member_row *fr = store_friends(&fc);
    int online = 0;
    for (int i = 0; i < fc; i++) if (store_member_status(fr[i].id) > 0) online++;

    int top = TOPBAR_H + 8, bot = SCREEN_H - 4;
    int total = fc * 28;
    s_member_max = total > (bot - top) ? total - (bot - top) : 0;
    if (s_member_scroll > s_member_max) s_member_scroll = s_member_max;
    if (s_member_scroll < 0) s_member_scroll = 0;
    int y = top - s_member_scroll;
    for (int pass = 0; pass < 2; pass++) {  // 0 = online, 1 = offline
        for (int i = 0; i < fc; i++) {
            int st = store_member_status(fr[i].id);
            bool offline = (st <= 0);
            if ((pass == 0) == offline) continue;  // pass 0 skips offline; pass 1 skips online
            member_row *r = &fr[i];
            if (y + 28 > TOPBAR_H && y < SCREEN_H) {
                char url[256] = "";
                if (r->avatar[0] && r->id[0])
                    snprintf(url, sizeof(url),
                             "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                             r->id, r->avatar);
                draw_avatar(x0 + 20, y + 12, 12, url, r->text, COL_BLURPLE);
                draw_status_dot(x0 + 29, y + 21, offline ? 0 : st, COL_SIDEBAR);
                bool partial=false;int count=store_friend_badge(r->id,&partial);
                draw_unread_badge(x0+28,y+4,count,partial,COL_SIDEBAR);
                ui_text_clip(x0 + 40, y + 4, FS_SMALL,
                             offline ? COL_TEXT_MUTED : COL_TEXT, r->text, MEMBER_W - 50);
            }
            y += 28;
        }
    }
    store_unlock();

    if (fc == 0)
        ui_text(x0 + 14, TOPBAR_H + 14, FS_SMALL, COL_TEXT_MUTED, TR("No friends","Sem amigos"));

    // Header on top (masks rows scrolled up into it).
    ui_rect(x0, 0, MEMBER_W, TOPBAR_H, COL_SIDEBAR);
    char hdr[40]; snprintf(hdr, sizeof(hdr), TR("FRIENDS \xE2\x80\x94 %d online","AMIGOS - %d online"), online);
    ui_text_bold(x0 + 14, 14, FS_TINY, COL_TEXT_MUTED, fc ? hdr : TR("FRIENDS","AMIGOS"));
    ui_rect(x0, TOPBAR_H, MEMBER_W, 1, COL_GUILDBAR);
}

// Right-side member list (guild view only).
static void draw_members(void)
{
    int x0 = SCREEN_W - MEMBER_W;
    ui_rect(x0, 0, MEMBER_W, SCREEN_H, COL_SIDEBAR);

    int mc = 0;
    store_lock();
    member_row *rows = store_members(&mc);
    // If the loaded list is for a different guild than the one being viewed (a
    // lagged member request), treat it as still loading, not the old server's.
    bool stale = strcmp(store_members_guild(), s_cur_guild_id) != 0;
    if (stale) mc = 0;
    // Large/restricted servers never return a member list (Discord ignores op14).
    // Time the wait to show a message instead of a forever "loading".
    static char s_ml_g[24]; static long long s_ml_since;
    if (strcmp(s_ml_g, s_cur_guild_id) != 0) {
        snprintf(s_ml_g, sizeof(s_ml_g), "%s", s_cur_guild_id);
        s_ml_since = now_ms();
    }
    bool ml_timeout = stale && (now_ms() - s_ml_since > 7000);
    int members = 0;
    for (int i = 0; i < mc; i++) if (!rows[i].is_group) members++;

    // Scrollable: clamp, then draw rows offset; the header masks the top.
    int top = TOPBAR_H + 8, bot = SCREEN_H - 4;
    int total = mc * 28;
    s_member_max = total > (bot - top) ? total - (bot - top) : 0;
    if (s_member_scroll > s_member_max) s_member_scroll = s_member_max;
    if (s_member_scroll < 0) s_member_scroll = 0;
    int y = top - s_member_scroll;
    for (int i = 0; i < mc; i++) {
        member_row *r = &rows[i];
        if (y + 28 > TOPBAR_H && y < SCREEN_H) {
            if (r->is_group) {
                char gh[80];
                snprintf(gh, sizeof(gh), "%s \xE2\x80\x94 %d", r->text, r->count);
                ui_text_bold(x0 + 14, y + 8, FS_TINY, COL_TEXT_MUTED, gh);
            } else {
                bool offline = (r->status == 0);
                char url[256] = "";
                if (r->avatar[0] && r->id[0])
                    snprintf(url, sizeof(url),
                             "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                             r->id, r->avatar);
                draw_avatar(x0 + 20, y + 12, 12, url, r->text, COL_BLURPLE);
                draw_status_dot(x0 + 29, y + 21, r->status, COL_SIDEBAR);
                ui_text_clip(x0 + 40, y + 4, FS_SMALL,
                             offline ? COL_TEXT_MUTED : COL_TEXT, r->text, MEMBER_W - 50);
            }
        }
        y += 28;
    }
    store_unlock();

    if (ml_timeout) {  // two lines -- the panel is too narrow for one
        ui_text(x0 + 14, TOPBAR_H + 14, FS_SMALL, COL_TEXT_MUTED, TR("Couldn't load","Não foi possível carregar"));
        ui_text(x0 + 14, TOPBAR_H + 30, FS_SMALL, COL_TEXT_MUTED, TR("member list.","a lista de membros."));
    } else if (stale || mc == 0) {
        ui_text(x0 + 14, TOPBAR_H + 14, FS_SMALL, COL_TEXT_MUTED, TR("Loading members\xE2\x80\xA6","Carregando membros..."));
    }

    // Header on top (masks rows scrolled up into it).
    ui_rect(x0, 0, MEMBER_W, TOPBAR_H, COL_SIDEBAR);
    char hdr[32]; snprintf(hdr, sizeof(hdr), TR("MEMBERS \xE2\x80\x94 %d","MEMBROS - %d"), members);
    ui_text_bold(x0 + 14, 14, FS_TINY, COL_TEXT_MUTED, mc ? hdr : TR("MEMBERS","MEMBROS"));
    ui_rect(x0, TOPBAR_H, MEMBER_W, 1, COL_GUILDBAR);
}

// The channel top bar, drawn after the messages so it sits on top of anything
// scrolled up into it (GXM region-clipping crashes Vita3K; mask + overdraw).
static void draw_topbar(const channel *cc,int msg_w)
{
    ui_rect(g_msg_x,0,msg_w,TOPBAR_H,COL_TOPBAR);
    ui_rect(g_msg_x,TOPBAR_H,msg_w,1,COL_GUILDBAR);
    const channel *c=s_have_open?&s_open_ch:cc;
    s_back_r[2]=s_chtoggle_r[2]=s_memtoggle_r[2]=s_dm_profile_r[2]=s_favorite_r[2]=s_notify_r[2]=0;
    s_call_x0=s_call_x1=s_pin_btn_x0=s_pin_btn_x1=s_search_btn_x0=s_search_btn_x1=s_thr_btn_x0=s_thr_btn_x1=-1;
    const int slot=TOPBAR_SLOT,cy=TOPBAR_H/2;
    int lx=g_msg_x+4,rx=g_msg_x+msg_w-4;
    s_chtoggle_r[0]=lx;s_chtoggle_r[1]=0;s_chtoggle_r[2]=slot;s_chtoggle_r[3]=TOPBAR_H;
    pi_draw(s_channels_collapsed?PI_CARET_RIGHT:PI_CARET_LEFT,lx+slot/2,cy,22,COL_TEXT_MUTED);lx+=slot;
    rx-=slot;s_notify_r[0]=rx;s_notify_r[2]=slot;pi_draw(PI_AT,rx+slot/2,cy,22,COL_TEXT_BRIGHT);
    if(!c||!c->name[0]){
        ui_text_clip(lx+6,(TOPBAR_H-FS_HEADER)/2,FS_HEADER,COL_TEXT_MUTED,TR("Select a channel","Selecione um canal"),rx-lx-10);return;
    }
    rx-=slot;s_memtoggle_r[0]=rx;s_memtoggle_r[1]=0;s_memtoggle_r[2]=slot;s_memtoggle_r[3]=TOPBAR_H;
    pi_draw(PI_USERS,rx+slot/2,cy,22,s_members_collapsed?COL_TEXT_MUTED:COL_BLURPLE);
    rx-=slot;s_search_btn_x0=rx;s_search_btn_x1=rx+slot;
    pi_draw(PI_MAGNIFYING_GLASS,rx+slot/2,cy,22,COL_TEXT_BRIGHT);
    rx-=slot;s_pin_btn_x0=rx;s_pin_btn_x1=rx+slot;
    pi_draw(PI_PUSH_PIN,rx+slot/2,cy,22,COL_TEXT_BRIGHT);
    bool dm=c->type==CH_DM||c->type==CH_GROUP_DM;
    if(dm){
        rx-=slot;s_call_x0=rx;s_call_x1=rx+slot;
        bool active=voice_active()&&!strcmp(voice_channel_id(),c->id);
        ui_rounded_rect(rx+2,5,slot-4,TOPBAR_H-10,9,active?COL_BLURPLE:COL_ELEVATED);
        pi_draw(PI_PHONE,rx+slot/2,cy,22,COL_WHITE);
    }else if(c->type==CH_TEXT||c->type==CH_ANNOUNCE){
        rx-=slot;s_thr_btn_x0=rx;s_thr_btn_x1=rx+slot;pi_draw(PI_LIST,rx+slot/2,cy,22,COL_TEXT_BRIGHT);
    }
    if(rx-lx>slot+120){rx-=slot;s_favorite_r[0]=rx;s_favorite_r[1]=0;s_favorite_r[2]=slot;s_favorite_r[3]=TOPBAR_H;favorites_load();pi_draw(favorite_has(c->id)?PI_STAR_FILL:PI_STAR,rx+slot/2,cy,22,favorite_has(c->id)?COL_BLURPLE:COL_TEXT_MUTED);}
    int namex=lx+4;
    if(ch_is_thread(c->type)){
        s_back_r[0]=lx;s_back_r[1]=0;s_back_r[2]=slot;s_back_r[3]=TOPBAR_H;
        pi_draw(PI_CARET_LEFT,lx+slot/2,cy,22,COL_TEXT_BRIGHT);namex=lx+slot;
    }else if(rx-lx>140){
        if(dm){char u[256]="";if(c->recipient_id[0]&&c->avatar[0])snprintf(u,sizeof u,"https://cdn.discordapp.com/avatars/%s/%s.png?size=64",c->recipient_id,c->avatar);draw_avatar(lx+17,cy,15,u,c->name,COL_BLURPLE);}
        else pi_draw(PI_HASH,lx+16,cy,21,COL_TEXT_MUTED);
        namex=lx+36;
    }
    if(c->type==CH_DM&&c->recipient_id[0]&&rx>lx){s_dm_profile_r[0]=lx;s_dm_profile_r[1]=0;s_dm_profile_r[2]=rx-lx;s_dm_profile_r[3]=TOPBAR_H;}
    int room=rx-namex-8;if(room<=0)return;
    int nw=ui_text_bold_w(FS_HEADER,c->name);
    ui_text_bold_clip(namex,(TOPBAR_H-FS_HEADER)/2,FS_HEADER,COL_TEXT_BRIGHT,c->name,room);
    if(c->topic[0]&&room-nw>130){
        int tx=namex+nw+14;char tp[256];int k=0;
        for(const char *p=c->topic;*p&&k<255;p++)tp[k++]=(*p=='\n'||*p=='\r')?' ':*p;
        tp[k]=0;ui_rect(tx-8,12,1,TOPBAR_H-24,COL_DIVIDER);
        ui_text_clip(tx,(TOPBAR_H-FS_SMALL)/2,FS_SMALL,COL_TEXT_MUTED,tp,rx-tx-8);
    }
}

// A forum channel's post list (each post is a thread).
static void draw_forum(int msg_w)
{
    int pane_top = TOPBAR_H + 12, pane_bot = SCREEN_H - 12;
    ui_text_bold(g_msg_x + 16, pane_top, FS_TINY, COL_TEXT_MUTED, TR("POSTS","PUBLICAÇÕES"));
    if (s_forum_status[0])
        ui_text(g_msg_x + 70, pane_top, FS_TINY, COL_TEXT_MUTED, s_forum_status);
    // "+ New Post" button (top-right).
    {
        int bw = ui_text_bold_w(FS_SMALL, TR("+ New Post","+ Publicar")) + 20;
        int bx = g_msg_x + msg_w - bw - 16, by = pane_top - 6;
        ui_rounded_rect(bx, by, bw, 26, 8, COL_BLURPLE);
        ui_text_bold(bx + 10, by + 5, FS_SMALL, COL_WHITE, TR("+ New Post","+ Publicar"));
        s_forum_new_x0 = bx; s_forum_new_x1 = bx + bw;
        s_forum_new_y0 = by; s_forum_new_y1 = by + 26;
    }
    if (s_forum_loading && s_forum_n == 0) {
        ui_text(g_msg_x + 16, pane_top + 22, FS_SMALL, COL_TEXT_MUTED, TR("Loading posts...","Carregando publicações..."));
        return;
    }
    if (s_forum_n == 0) {
        ui_text(g_msg_x + 16, pane_top + 22, FS_SMALL, COL_TEXT_MUTED, TR("No active posts.","Sem publicações ativas."));
        return;
    }
    int cardh = 72;
    int list_top = pane_top + 32;
    int y = list_top - s_forum_scroll;
    vita2d_enable_clipping();
    vita2d_set_clip_rectangle(g_msg_x,list_top,g_msg_x+msg_w,pane_bot);
    for (int i = 0; i < s_forum_n; i++) {
        s_forum_hit_y0[i] = y < list_top ? list_top : y;
        s_forum_hit_y1[i] = y + cardh - 8 > pane_bot ? pane_bot : y + cardh - 8;
        if (y + cardh > list_top && y < pane_bot) {
            ui_rounded_rect(g_msg_x + 12, y, msg_w - 24, cardh - 8, 8, COL_SIDEBAR);
            ui_text_bold_clip(g_msg_x + 24, y + 8, FS_BODY, COL_TEXT_BRIGHT,
                              s_forum[i].name, msg_w - 48);
            ui_text(g_msg_x + 24, y + 38, FS_TINY, COL_TEXT_MUTED,
                    TR("Post \xE2\x80\xA2 tap to open","Publicação - toque para abrir"));
        }
        y += cardh;
    }
    vita2d_disable_clipping();
}

static void draw_messages(void)
{
    s_naudiohit=0;s_nattachment_hit=0;s_bot_hit_n=0;
    int msg_right = SCREEN_W - s_member_w;  // right edge (member panel takes the rest)
    int msg_w = msg_right - g_msg_x;
    ui_rect(g_msg_x, 0, msg_w, SCREEN_H, COL_CHAT);
    s_jump_show = false;  // off unless the normal path re-enables it

    const channel *c = s_have_open?&s_open_ch:NULL;

    // Forum channels show a scrollable list of post threads, not a message stream.
    if (s_forum_view) {
        draw_forum(msg_w);
        ui_rect(g_msg_x, 0, msg_w, TOPBAR_H + 8, COL_CHAT);  // mask above topbar
        draw_topbar(c, msg_w);
        return;
    }

    bool compact_call=call_compact_visible();
    int pane_top = TOPBAR_H + 8 + (compact_call?CALL_COMPACT_H:0);
    int pane_bot = CHAT_BOTTOM;
    s_bot_pane_top=pane_top;s_bot_pane_bot=pane_bot;
    int pane_h = pane_bot - pane_top;
    // Density: compact hides the avatar (author drawn inline) and tightens spacing.
    int compact = (g_settings.density == 1);
    int line_h  = FS_BODY+(compact?3:6);   // message body line spacing
    int hdr_h   = FS_CHANNEL+(compact?3:6);   // author line -> first content line
    int blk_pad = compact ? 3  : 8;    // trailing pad under a header block
    int grp_pad = compact ? 2  : 4;    // trailing pad under a grouped message
    int txt_x = g_msg_x + (compact ? 16 : 64);  // text column (after avatar)
    int tw = msg_right - txt_x - 16;

    store_lock();
    int loaded=0;store_messages(&loaded);
    if (store_msg_loading() && !loaded) {
        ui_text(g_msg_x + 16, pane_top + 8, FS_BODY, COL_TEXT_MUTED, TR("Loading messages...","Carregando mensagens..."));
        store_unlock();
        draw_topbar(c, msg_w);
        return;
    }
    int mc = 0;
    message *msgs = store_messages(&mc);

    // A compact "system" line is a member-join (type 7) or a text-less message
    // (embed/attachment-only). Consecutive same-author normals share one header.
    #define MSG_IS_SYSTEM(m) ((m).type == 7 || \
        ((m).content[0] == '\0' && !(m).has_image && !(m).has_file && \
         !(m).has_embed && !(m).has_poll && !(m).has_video && !(m).has_invite && !(m).bot.count && !(m).bot.unsupported))

    // Block heights cached; recomputed only when the message set changes.
    static int      s_bh[MAX_MESSAGES];
    static int      s_texth[MAX_MESSAGES];  // cached wrapped-text height
    static bool     s_div[MAX_MESSAGES];  // a date divider precedes message i
    static bool     s_udiv[MAX_MESSAGES];  // the NEW/unread divider precedes message i
    static unsigned s_bh_rev = 0xFFFFFFFFu;
    static int      s_bh_tw = -1;
    static int      s_bh_compact = -1;
    static int      s_bh_fs = -1;   // font size baked into the cached heights
    unsigned rev = store_msg_rev();
    bool changed = (rev != s_bh_rev) || (tw != s_bh_tw) || (FS_BODY != s_bh_fs) || (compact != s_bh_compact);
    if (changed) {
        s_bh_tw = tw; s_bh_fs = FS_BODY; s_bh_compact = compact;
        const char *pa = "";
        for (int i = 0; i < mc; i++) {
            bool blk = store_is_blocked(msgs[i].author_id);
            bool sys = MSG_IS_SYSTEM(msgs[i]) || blk;  // blocked -> compact line
            bool grp = (!sys && i > 0 && strcmp(msgs[i].author, pa) == 0
                        && !msgs[i].is_reply);
            // Date divider before the first message of each new calendar day.
            // A new day always starts a fresh header (never grouped).
            s_div[i] = (i == 0) || !same_day(msgs[i].timestamp, msgs[i-1].timestamp);
            if (s_div[i]) grp = false;
            // NEW divider before the first message newer than the last-read id.
            s_udiv[i] = s_unread_boundary[0] &&
                        snowflake_gt(msgs[i].id, s_unread_boundary) &&
                        (i == 0 || !snowflake_gt(msgs[i-1].id, s_unread_boundary));
            if (s_udiv[i]) grp = false;
            int wrap = msgs[i].content[0]
                       ? ui_richtext_height(FS_BODY, msgs[i].content, tw, line_h) : 0;
            s_texth[i] = wrap;  // reused by the draw pass
            int imgh = 0;
            if (msgs[i].has_embed) imgh += embed_height(&msgs[i], tw) + 8;
            else if (!msgs[i].attachment_count && (msgs[i].has_image || msgs[i].has_video)) {
                int dw, dh; image_dims(&msgs[i], tw, &dw, &dh); imgh = dh + 8; }
            if (msgs[i].has_file && (msgs[i].has_audio || !msgs[i].attachment_count)) imgh += 60;
            for(int k=0;k<msgs[i].attachment_count;k++)imgh+=attachment_height(&msgs[i].attachments[k],tw,NULL,NULL);
            if (msgs[i].has_invite) imgh += INV_TILE_H + 8;
            if (msgs[i].has_poll) imgh += poll_height(&msgs[i], tw) + 8;
            imgh+=bot_controls_height(&msgs[i]);
            if (msgs[i].reaction_count)
                imgh += draw_reactions(0, 0, &msgs[i], tw, false) + 8;
            if (sys) s_bh[i] = FS_SMALL+(compact?6:12);
            else if (grp) s_bh[i] = wrap + imgh + grp_pad;
            else s_bh[i] = (msgs[i].is_reply ? 26 : 0) + hdr_h + wrap + imgh + blk_pad;
            if (s_div[i]) s_bh[i] += DIVIDER_H;
            if (s_udiv[i]) s_bh[i] += UNREAD_H;
            pa = sys ? "" : msgs[i].author;
        }
        s_bh_rev = rev;
    }

    int total = 0;
    for (int i = 0; i < mc; i++) total += s_bh[i];

    // After older history prepends, keep the previous top message where it was
    // (offset the scroll by the height of the newly-inserted messages).
    bool restored = false;
    if (s_restore_anchor[0]) {
        int above = 0;
        for (int i = 0; i < mc; i++) {
            if (strcmp(msgs[i].id, s_restore_anchor) == 0) {
                s_msg_scroll = above; restored = true; break;
            }
            above += s_bh[i];
        }
        s_restore_anchor[0] = '\0';
    }

    int max_scroll = total > pane_h ? total - pane_h : 0;
    bool was_bottom = !restored && (s_msg_scroll >= s_prev_max - 2);
    // Focus the unread boundary once the messages that contain it have loaded.
    if (s_want_unread) {
        int above = 0, found = 0;
        for (int i = 0; i < mc; i++) {
            if (s_udiv[i]) { s_msg_scroll = above - 40; found = 1; break; }
            above += s_bh[i];
        }
        // Pin the boundary every frame (not one-shot); async height changes and
        // prepends would otherwise drift it out of view. Cleared when the user scrolls.
        if (found) { if (s_msg_scroll < 0) s_msg_scroll = 0; restored = true; }
        else if (mc > 0) { s_want_unread = false; s_want_bottom = true; }  // fully read
    }
    // Search-jump: pin the target message near the top each frame until scrolled.
    if (s_pin_anchor[0]) {
        int above = 0, found = 0;
        for (int i = 0; i < mc; i++) {
            if (strcmp(msgs[i].id, s_pin_anchor) == 0) {
                s_msg_scroll = above - 40; found = 1; break;
            }
            above += s_bh[i];
        }
        if (found) { if (s_msg_scroll < 0) s_msg_scroll = 0; restored = true; }
    }
    if (s_want_bottom) { s_msg_scroll = max_scroll; s_want_bottom = false; }
    else if (was_bottom && !restored) s_msg_scroll = max_scroll;  // follow live messages
    if (s_msg_scroll > max_scroll) s_msg_scroll = max_scroll;
    if (s_msg_scroll < 0) s_msg_scroll = 0;
    s_prev_max = max_scroll;

    int y = pane_top - s_msg_scroll;
    const char *pa = "";
    const char *me = store_me_id();
    s_nmhit = 0; s_nphit = 0; s_nrhit = 0; s_nimghit = 0; s_nrephit = 0; s_ninvhit = 0; s_nvidhit = 0;
    for (int i = 0; i < mc; i++) {
        bool blk = store_is_blocked(msgs[i].author_id);
        bool sys = MSG_IS_SYSTEM(msgs[i]) || blk;
        bool grp = (!sys && i > 0 && strcmp(msgs[i].author, pa) == 0
                    && !msgs[i].is_reply);
        if (s_div[i] || s_udiv[i]) grp = false;
        int block_h = s_bh[i];
        if (s_div[i]) {  // date separator band
            if (y + DIVIDER_H > pane_top && y < pane_bot) {
                char dl[40]; date_label(msgs[i].timestamp, dl, sizeof(dl));
                if (dl[0]) draw_date_divider(g_msg_x, y, msg_w, dl);
            }
            y += DIVIDER_H;
            block_h -= DIVIDER_H;
        }
        if (s_udiv[i]) {  // NEW / unread band
            if (y + UNREAD_H > pane_top && y < pane_bot)
                draw_unread_divider(g_msg_x, y, msg_w);
            y += UNREAD_H;
            block_h -= UNREAD_H;
        }
        if (y + block_h > pane_top && y < pane_bot) {  // visible
            if (!sys && s_nmhit < MAX_MESSAGES) {  // record hit-box
                msg_hit *hb = &s_mhit[s_nmhit++];
                hb->y0 = y; hb->y1 = y + block_h;
                snprintf(hb->id, sizeof(hb->id), "%s", msgs[i].id);
                hb->own = me && msgs[i].author_id[0] &&
                          strcmp(msgs[i].author_id, me) == 0;
                // Avatar band for profile taps: only non-grouped rows draw one.
                hb->av_cy = grp ? -1 : (y + (msgs[i].is_reply ? 26 : 0) + 18);
                hb->has_spoiler = strstr(msgs[i].content, "||") != NULL;
                snprintf(hb->author_id, sizeof(hb->author_id), "%s", msgs[i].author_id);
                snprintf(hb->author, sizeof(hb->author), "%s", msgs[i].author);
                snprintf(hb->avatar, sizeof(hb->avatar), "%s", msgs[i].avatar);
            }
            // Gold tint + left border when the message @-mentions you.
            if (msgs[i].mentions_me) {
                ui_rect(g_msg_x, y - 2, msg_w, block_h, RGBA8(0x42,0x3a,0x1e,0xFF));
                ui_rect(g_msg_x, y - 2, 3, block_h, RGBA8(0xf0,0xb2,0x32,0xFF));
            }
            if (blk) {
                ui_text(txt_x, y + 2, FS_SMALL, COL_TEXT_MUTED, TR("Blocked message","Mensagem bloqueada"));
            } else if (sys) {
                char line[160];
                if (msgs[i].type == 7)
                    snprintf(line, sizeof(line), "%s joined the server", msgs[i].author);
                else
                    snprintf(line,sizeof line,"%s: %s",msgs[i].author,TR("Content unavailable","Conteúdo indisponível"));
                ui_text(txt_x, y + 2, FS_SMALL, COL_TEXT_MUTED, line);
            } else if (grp) {
                int cy = y;
                if (msgs[i].content[0]) {
                    ui_set_spoiler_reveal(spoiler_shown(msgs[i].id));
                    ui_richtext_draw(txt_x, cy, FS_BODY, COL_TEXT, msgs[i].content, tw, line_h);
                    ui_set_spoiler_reveal(true);
                    cy += s_texth[i];  // cached; don't re-measure
                }
                if (msgs[i].has_embed) {
                    draw_embed(txt_x, cy + 4, &msgs[i], tw);
                    cy += embed_height(&msgs[i], tw) + 8;
                } else if (!msgs[i].attachment_count && msgs[i].has_image) {
                    draw_message_image(txt_x, cy + 4, &msgs[i], tw);
                    int dw, dh; image_dims(&msgs[i], tw, &dw, &dh); cy += dh + 8;
                } else if (!msgs[i].attachment_count && msgs[i].has_video) {
                    draw_message_video(txt_x, cy + 4, &msgs[i], tw);
                    int dw, dh; image_dims(&msgs[i], tw, &dw, &dh); cy += dh + 8;
                }
                if (msgs[i].has_file && (msgs[i].has_audio || !msgs[i].attachment_count)) { draw_message_file(txt_x, cy + 4, &msgs[i], tw);
                                        cy += 60; }
                for(int k=0;k<msgs[i].attachment_count;k++){draw_attachment(txt_x,cy+4,&msgs[i],&msgs[i].attachments[k],tw);cy+=attachment_height(&msgs[i].attachments[k],tw,NULL,NULL);}
                if (msgs[i].has_invite) { draw_invite_tile(txt_x, cy + 4, &msgs[i], tw);
                                          cy += INV_TILE_H + 8; }
                if (msgs[i].has_poll) { draw_poll(txt_x, cy + 4, &msgs[i], tw);
                                        cy += poll_height(&msgs[i], tw) + 8; }
                if(msgs[i].bot.count||msgs[i].bot.unsupported){draw_bot_controls(txt_x,cy+4,tw,&msgs[i]);cy+=bot_controls_height(&msgs[i]);}
                if (msgs[i].reaction_count)
                    draw_reactions(txt_x, cy + 4, &msgs[i], tw, true);
            } else {
                int my = y;
                if (msgs[i].is_reply) {
                    // reply preview line + a small connector hook to the avatar
                    // compact: no avatar, preview at the text column
                    int rx;
                    if (compact) {
                        rx = txt_x;
                    } else {
                        int cxp = g_msg_x + 44;
                        ui_rect(cxp, y + 8, 2, 14, COL_DIVIDER);
                        ui_rect(cxp, y + 8, 18, 2, COL_DIVIDER);
                        rx = cxp + 24;
                    }
                    ui_text_bold(rx, y, FS_SMALL, COL_TEXT, msgs[i].reply_author);
                    int raw = ui_text_bold_w(FS_SMALL, msgs[i].reply_author);
                    ui_text_clip(rx + raw + 8, y, FS_SMALL, COL_TEXT_MUTED,
                                 msgs[i].reply_content,
                                 (txt_x + tw) - (rx + raw + 8));
                    if (msgs[i].reply_to_id[0] && s_nrephit < MAX_MESSAGES) {
                        reply_hit *rh = &s_rephit[s_nrephit++];
                        rh->y0 = y - 2; rh->y1 = y + 26;
                        snprintf(rh->cid, sizeof(rh->cid), "%s", msgs[i].channel_id);
                        snprintf(rh->mid, sizeof(rh->mid), "%s", msgs[i].reply_to_id);
                    }
                    my = y + 26;
                }
                char aurl[256] = "";
                if (msgs[i].avatar[0] && msgs[i].author_id[0])
                    snprintf(aurl, sizeof(aurl),
                             "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                             msgs[i].author_id, msgs[i].avatar);
                // Per-server nickname from the loaded member list (covers REST
                // history, which omits member.nick); else the stored name.
                const char *dispname = (s_open_gid[0]&&!strcmp(s_open_gid,store_members_guild()))?store_member_nick(msgs[i].author_id):NULL;
                if (!dispname || !dispname[0]) dispname = msgs[i].author;
                if (!compact) {  // cozy: circular avatar + presence dot in the left gutter
                    draw_avatar(g_msg_x + 16 + 18, my + 18, 18, aurl, dispname, COL_BLURPLE);
                    draw_status_dot(g_msg_x + 16 + 18 + 12, my + 18 + 12,
                                    store_member_status(msgs[i].author_id), COL_CHAT);
                }
                int name_room=tw-(msgs[i].is_bot?150:90);if(name_room<32)name_room=32;
                ui_text_bold_clip(txt_x,my,FS_CHANNEL,COL_TEXT_BRIGHT,dispname,name_room);
                int aw=ui_text_bold_w(FS_CHANNEL,dispname);if(aw>name_room)aw=name_room;
                int hx = txt_x + aw + 10;
                if (msgs[i].is_bot) {  // blurple BOT tag
                    int bw = ui_text_bold_w(FS_TINY, "BOT") + 8;
                    ui_rounded_rect(hx, my + 1, bw, 14, 4, COL_BLURPLE);
                    ui_text_bold(hx + 4, my + 1, FS_TINY, COL_WHITE, "BOT");
                    hx += bw + 8;
                }
                char tm[12]; hhmm(msgs[i].timestamp, tm);
                if (tm[0]) { ui_text_clip(hx,my+4,FS_TINY,COL_TEXT_MUTED,tm,txt_x+tw-hx);
                             hx += ui_text_w(FS_TINY, tm) + 8; }
                if (msgs[i].edited)
                    ui_text_clip(hx,my+4,FS_TINY,COL_TEXT_MUTED,TR("(edited)","(editada)"),txt_x+tw-hx);
                int cy = my + hdr_h;
                if (msgs[i].content[0]) {
                    ui_set_spoiler_reveal(spoiler_shown(msgs[i].id));
                    ui_richtext_draw(txt_x, cy, FS_BODY, COL_TEXT, msgs[i].content, tw, line_h);
                    ui_set_spoiler_reveal(true);
                    cy += s_texth[i];  // cached; don't re-measure
                }
                if (msgs[i].has_embed) {
                    draw_embed(txt_x, cy + 4, &msgs[i], tw);
                    cy += embed_height(&msgs[i], tw) + 8;
                } else if (!msgs[i].attachment_count && msgs[i].has_image) {
                    draw_message_image(txt_x, cy + 4, &msgs[i], tw);
                    int dw, dh; image_dims(&msgs[i], tw, &dw, &dh); cy += dh + 8;
                } else if (!msgs[i].attachment_count && msgs[i].has_video) {
                    draw_message_video(txt_x, cy + 4, &msgs[i], tw);
                    int dw, dh; image_dims(&msgs[i], tw, &dw, &dh); cy += dh + 8;
                }
                if (msgs[i].has_file && (msgs[i].has_audio || !msgs[i].attachment_count)) { draw_message_file(txt_x, cy + 4, &msgs[i], tw);
                                        cy += 60; }
                for(int k=0;k<msgs[i].attachment_count;k++){draw_attachment(txt_x,cy+4,&msgs[i],&msgs[i].attachments[k],tw);cy+=attachment_height(&msgs[i].attachments[k],tw,NULL,NULL);}
                if (msgs[i].has_invite) { draw_invite_tile(txt_x, cy + 4, &msgs[i], tw);
                                          cy += INV_TILE_H + 8; }
                if (msgs[i].has_poll) { draw_poll(txt_x, cy + 4, &msgs[i], tw);
                                        cy += poll_height(&msgs[i], tw) + 8; }
                if(msgs[i].bot.count||msgs[i].bot.unsupported){draw_bot_controls(txt_x,cy+4,tw,&msgs[i]);cy+=bot_controls_height(&msgs[i]);}
                if (msgs[i].reaction_count)
                    draw_reactions(txt_x, cy + 4, &msgs[i], tw, true);
            }
        }
        y += block_h;
        pa = sys ? "" : msgs[i].author;
    }
    if(mc>0&&store_msg_loading()){ui_text_clip(g_msg_x+10,pane_top+3,FS_TINY,COL_TEXT_MUTED,TR("Refreshing...","Atualizando..."),msg_w-20);}
    if(mc==0&&c&&(c->type==CH_DM||c->type==CH_GROUP_DM)&&s_fetch_http==200&&!store_msg_loading()){
        int mid=g_msg_x+msg_w/2,yy=pane_top+pane_h/2-44;char u[256]="";
        if(c->recipient_id[0]&&c->avatar[0])snprintf(u,sizeof u,"https://cdn.discordapp.com/avatars/%s/%s.png?size=128",c->recipient_id,c->avatar);
        draw_avatar(mid,yy,32,u,c->name,COL_BLURPLE);
        int w=ui_text_bold_w(FS_TITLE,c->name);if(w>msg_w-24)w=msg_w-24;
        ui_text_bold_clip(mid-w/2,yy+43,FS_TITLE,COL_TEXT_BRIGHT,c->name,w);
        const char *intro=TR("This is the start of your conversation.","Aqui começa sua conversa.");
        ui_text_clip(mid-ui_text_w(FS_SMALL,intro)/2,yy+76,FS_SMALL,COL_TEXT_MUTED,intro,msg_w-20);
    }else if (mc == 0 && c) {
        // Distinguish an empty channel from one we can't read: a 401/403 fetch
        // means no permission (user accounts still see channels they can't view).
        const char *empty = (s_fetch_http == 403 || s_fetch_http == 401)
            ? TR("You don't have access to this channel.","Você não tem acesso a este canal.")
            : s_fetch_http!=200&&s_fetch_http!=0 ? TR("Could not load. Reopen the chat.","Falha ao carregar. Reabra a conversa.") : TR("No messages yet.","Nenhuma mensagem.");
        ui_text(g_msg_x + 16, pane_top + 8, FS_BODY, COL_TEXT_MUTED, empty);
    }

    // Cover message content that scrolled out of the pane, then paint the header
    // on top - messages flow *under* the header/compose bar (no GXM clipping).
    ui_rect(g_msg_x, 0, msg_w, pane_top, COL_CHAT);  // top overflow
    ui_rect(g_msg_x,pane_bot,msg_w,SCREEN_H-pane_bot,COL_CHAT);
    draw_topbar(c, msg_w);

    // capture typing state while locked
    bool typing = false; char typ_name[80] = "";
    if (store_open_channel()[0] &&
        strcmp(store_typing_channel(), store_open_channel()) == 0) {
        long long dt = now_ms() - store_typing_at();
        if (dt >= 0 && dt < 9000) {
            typing = true;
            snprintf(typ_name, sizeof(typ_name), "%s", store_typing_name());
        }
    }
    store_unlock();

    if (typing) {
        char t[128];snprintf(t,sizeof t,TR("%s is typing...","%s está digitando..."),typ_name);
        ui_text_clip(g_msg_x+12,CHAT_BOTTOM+3,FS_TINY,COL_TEXT_MUTED,t,msg_w-24);
    }

    // Scrollbar (only when the content overflows).
    if (max_scroll > 0) {
        int track_h = pane_h;
        int thumb_h = track_h * pane_h / total;
        if (thumb_h < 24) thumb_h = 24;
        int thumb_y = pane_top + (track_h - thumb_h) * s_msg_scroll / max_scroll;
        ui_rounded_rect(msg_right - 7, thumb_y, 4, thumb_h, 2, COL_DIVIDER);
    }

    // Jump-to-present button (only when scrolled up off the bottom).
    s_jump_show = (max_scroll > 0 && s_msg_scroll < max_scroll - 60);
    if (s_jump_show) {
        int jx = msg_right - 34, jy = pane_bot - 20;
        vita2d_draw_fill_circle(jx, jy, 18, COL_ELEVATED);
        vita2d_draw_fill_circle(jx, jy, 17, COL_SIDEBAR);
        ui_text_bold(jx - 6, jy - 11, FS_BODY, COL_TEXT_BRIGHT, "\xE2\x86\x93");  // down arrow
        s_jump_r[0] = jx; s_jump_r[1] = jy; s_jump_r[2] = 18;
    }

    const int compose_y=COMPOSE_TOP+4,h=COMPOSE_H-8,left=g_msg_x+6,right=msg_right-6,slot=COMPOSE_SLOT;
    ui_rect(g_msg_x,COMPOSE_TOP,msg_w,COMPOSE_H,COL_CHAT);
    ui_rounded_rect(left,compose_y,slot-4,h,9,COL_ELEVATED);
    pi_draw(PI_PLUS,left+(slot-4)/2,compose_y+h/2,24,COL_TEXT_BRIGHT);
    int inputx=left+slot,inputw=right-3*slot-inputx-4;
    if(inputw>0){
        ui_rounded_rect(inputx,compose_y,inputw,h,9,COL_ELEVATED);
        if(c)ui_text_clip(inputx+12,compose_y+(h-FS_BODY)/2,FS_BODY,COL_TEXT_MUTED,TR("Message...","Mensagem..."),inputw-24);
    }
    const phosphor_icon tools[]={PI_AT,PI_MICROPHONE,PI_SMILEY};
    for(int i=0;i<3;i++){
        int x=right-(3-i)*slot;
        ui_rounded_rect(x,compose_y,slot-4,h,9,i==1?COL_BLURPLE:COL_ELEVATED);
        pi_draw(tools[i],x+(slot-4)/2,compose_y+h/2,23,i==1?COL_WHITE:COL_TEXT_BRIGHT);
    }
}

// The message action menu / emoji picker popup. Also records its rect so touch
// can hit-test it.
static void draw_action_menu(void)
{
    if (!s_menu) return;
    if (s_menu == 1) {
        const char *items[14]; int n = 0;
        #define ADD_ACT(lbl, code) do { items[n] = (lbl); s_menu_acts[n] = (code); n++; } while (0)
        if(bot_menu_available())ADD_ACT(TR("Bot controls","Controles do bot"),ACT_BOT);
        if(menu_has_download())ADD_ACT(TR("Download attachments","Baixar anexos"), ACT_DOWNLOAD);
        if(menu_audio_attachment(NULL,NULL))ADD_ACT(TR("Play audio","Reproduzir áudio"), ACT_AUDIO);
        ADD_ACT(TR("Add Reaction","Adicionar reação"), ACT_REACT);
        ADD_ACT(TR("Reply","Responder"), ACT_REPLY);
        ADD_ACT(TR("Create Thread","Criar tópico"), ACT_THREAD);
        ADD_ACT(TR("Forward","Encaminhar"), ACT_FORWARD);
        // Pin: in DMs anyone can; in guilds needs Manage Messages.
        {
            guild *pgg = s_cur_guild_id[0] ? store_find_guild(s_cur_guild_id) : NULL;
            int can_pin = (s_cur_guild_id[0] == 0) || (pgg && (pgg->my_perms & PERM_MANAGE_MESSAGES));
            if (can_pin) ADD_ACT(TR("Pin Message","Fixar mensagem"), ACT_PIN);
        }
        ADD_ACT(TR("Copy Text","Copiar texto"), ACT_COPY);
        ADD_ACT(TR("Copy Link","Copiar link"), ACT_COPYLINK);
        if (s_have_open && s_open_ch.type == CH_ANNOUNCE && s_act_own)
            ADD_ACT(TR("Publish","Publicar"), ACT_PUBLISH);
        if (s_act_own) { ADD_ACT(TR("Edit","Editar"), ACT_EDIT); ADD_ACT(TR("Delete","Excluir"), ACT_DELETE); }
        #undef ADD_ACT
        int w = 250, rowh = 36, h = n * rowh + 12;
        int x = s_menu_x, yy = s_menu_y;
        if (x + w > SCREEN_W - 8) x = SCREEN_W - 8 - w;
        if (yy + h > SCREEN_H - 8) yy = SCREEN_H - 8 - h;
        if (yy < TOPBAR_H + 4) yy = TOPBAR_H + 4;
        s_menu_rx = x; s_menu_ry = yy; s_menu_rw = w; s_menu_rh = h;
        s_menu_rowh = rowh; s_menu_rows = n;
        ui_rect(x + 3, yy + 4, w, h, RGBA8(0,0,0,0x60));  // shadow
        ui_rounded_rect(x, yy, w, h, 8, COL_ELEVATED);
        if (s_menu_sel >= n) s_menu_sel = n - 1;
        for (int i = 0; i < n; i++) {
            int ry = yy + 6 + i * rowh;
            if (i == s_menu_sel) ui_rounded_rect(x + 4, ry, w - 8, rowh - 2, 6, COL_SELECTED);
            unsigned col = (s_menu_acts[i]==ACT_DELETE) ? COL_RED : COL_TEXT;
            ui_text_clip(x+14,ry+7,FS_CHANNEL,col,items[i],w-28);
        }
    } else if (s_menu == 2) {
        // Quick reactions row (6) + an expand cell that opens the full grid.
        int cell = 46, ncells = 7, w = ncells * cell + 12, h = cell + 12;
        int x = s_menu_x, yy = s_menu_y;
        if (x + w > SCREEN_W - 8) x = SCREEN_W - 8 - w;
        if (yy + h > SCREEN_H - 8) yy = SCREEN_H - 8 - h;
        if (yy < TOPBAR_H + 4) yy = TOPBAR_H + 4;
        s_menu_rx = x; s_menu_ry = yy; s_menu_rw = w; s_menu_rh = h;
        s_menu_rowh = cell; s_menu_rows = 7;
        ui_rect(x + 3, yy + 4, w, h, RGBA8(0,0,0,0x60));
        ui_rounded_rect(x, yy, w, h, 8, COL_ELEVATED);
        if (s_menu_sel >= 7) s_menu_sel = 6;
        for (int i = 0; i < 6; i++) {
            int ex = x + 6 + i * cell;
            if (i == s_menu_sel) ui_rounded_rect(ex, yy + 6, cell, cell, 6, COL_SELECTED);
            ui_draw_emoji(k_react[i], ex + (cell - 30) / 2, yy + 6 + (cell - 30) / 2, 30);
        }
        int ex = x + 6 + 6 * cell;  // expand cell -> full grid
        ui_rounded_rect(ex, yy + 6, cell, cell, 6, s_menu_sel == 6 ? COL_SELECTED : COL_BLURPLE);
        ui_text_bold(ex + cell / 2 - 5, yy + 6 + cell / 2 - 13, FS_HEADER, COL_WHITE, "\xE2\x80\xBA");  // chevron
    } else if(s_menu==4){draw_bot_menu();
    } else if (s_menu == 3) {
        // Full emoji grid: fixed size, scrollable, clipped so cells never spill.
        // Scroll is driven by drag / D-pad; the draw only clamps it to range.
        int cols = EMOJI_COLS, cell = EMOJI_CELL, visrows = EMOJI_VISROWS;
        int w = cols * cell + 12, h = visrows * cell + 12;
        int x = (SCREEN_W - w) / 2, yy = (SCREEN_H - h) / 2;
        s_menu_rx = x; s_menu_ry = yy; s_menu_rw = w; s_menu_rh = h;
        s_menu_rowh = cell; s_menu_rows = K_EMOJI_N;
        int totrows = (K_EMOJI_N + cols - 1) / cols;
        int maxscroll = totrows * cell - visrows * cell; if (maxscroll < 0) maxscroll = 0;
        if (s_emoji_scroll > maxscroll) s_emoji_scroll = maxscroll;
        if (s_emoji_scroll < 0) s_emoji_scroll = 0;
        ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0x80));  // dim backdrop
        ui_rect(x + 3, yy + 4, w, h, RGBA8(0, 0, 0, 0x60));
        ui_rounded_rect(x, yy, w, h, 8, COL_ELEVATED);
        int ix = x + 6, iy = yy + 6, iw = cols * cell, ih = visrows * cell;
        vita2d_enable_clipping();
        vita2d_set_clip_rectangle(ix, iy, ix + iw, iy + ih);
        for (int i = 0; i < K_EMOJI_N; i++) {
            int r = i / cols, cc = i % cols;
            int ey = iy + r * cell - s_emoji_scroll;
            if (ey + cell < iy || ey > iy + ih) continue;
            int ecx = ix + cc * cell;
            if (i == s_menu_sel) ui_rounded_rect(ecx, ey, cell, cell, 6, COL_SELECTED);
            ui_draw_emoji(k_emoji[emoji_index(i)], ecx + (cell - 40) / 2, ey + (cell - 40) / 2, 40);
        }
        vita2d_disable_clipping();
        if (maxscroll > 0)
            ui_text(x + 8, yy + h - 2, FS_TINY, COL_TEXT_MUTED, TR("drag to scroll","Arraste para rolar"));
    }
}

// Banner: the user's banner image if set (cover-fit to width, overflow masked),
// else the accent colour. Rounded to match the card's top.
static void draw_profile_banner(int cx, int cy, int cw, int bh, const char *id,
                                const char *banner, unsigned accent)
{
    ui_rounded_rect(cx, cy, cw, bh, 12, accent);
    ui_rect(cx, cy + bh - 12, cw, 12, accent);  // square off the bottom
    if (banner && banner[0] && id && id[0]) {
        char burl[256];
        const char *ext = (banner[0] == 'a' && banner[1] == '_') ? "gif" : "png";
        snprintf(burl, sizeof(burl),
                 "https://cdn.discordapp.com/banners/%s/%s.%s?size=480", id, banner, ext);
        vita2d_texture *t = imagecache_get_anim(burl, now_ms());
        if (t) {
            float tw = vita2d_texture_get_width(t), th = vita2d_texture_get_height(t);
            if (tw < 1) tw = 1; if (th < 1) th = 1;
            float s = (float)cw / tw;  // fill width exactly
            int dh = (int)(th * s);
            vita2d_draw_texture_scale(t, cx, cy, s, s);
            if (dh > bh) ui_rect(cx, cy + bh, cw, dh - bh, COL_SIDEBAR);  // mask spill
        }
    }
}

// Shared profile-card header (banner + avatar + name + optional activity +
// divider). Returns the y where content begins; used by the popout and Settings.
static int draw_profile_card_header(int cx, int cy, int cw, const char *id,
    const char *name, const char *avatar, const char *banner, unsigned accent,
    const char *activity)
{
    draw_profile_banner(cx, cy, cw, 60, id, banner, accent);
    int avx = cx + 46, avy = cy + 70;
    vita2d_draw_fill_circle(avx, avy, 42, COL_SIDEBAR);
    char url[256] = "";
    if (avatar && avatar[0] && id && id[0])
        snprintf(url, sizeof(url),
                 "https://cdn.discordapp.com/avatars/%s/%s.png?size=128", id, avatar);
    draw_avatar(avx, avy, 36, url, name, accent);
    draw_status_dot(avx + 26, avy + 26, store_member_status(id), COL_SIDEBAR);
    int ny = avy + 46;  // name below the avatar
    ui_text_bold(cx + 20, ny, FS_HEADER, COL_TEXT_BRIGHT, name);
    int y = ny + 26;
    if (activity && activity[0]) {
        ui_text_clip(cx + 20, y, FS_TINY, COL_TEXT_MUTED, activity, cw - 40);
        y += 16;
    }
    ui_rect(cx + 20, y + 2, cw - 40, 1, COL_DIVIDER);
    return y + 12;
}

// Lay out (and optionally draw) the role chips inside width `w`; returns height.
static int prof_role_chips(int x0, int y0, int w, bool draw)
{
    int rx = x0, y = y0, rowh = 20;
    for (int i = 0; i < s_prof_nroles; i++) {
        int cwd = ui_text_w(FS_TINY, s_prof_roles[i]) + 22;
        if (cwd > w) cwd = w;
        if (rx + cwd > x0 + w) { rx = x0; y += rowh + 4; }
        if (draw) {
            unsigned dot = s_prof_role_colors[i] ? s_prof_role_colors[i] : COL_TEXT_MUTED;
            ui_rounded_rect(rx, y, cwd, rowh, 9, COL_ELEVATED);
            vita2d_draw_fill_circle(rx + 9, y + rowh / 2, 3, dot);
            ui_text_clip(rx + 16, y + 3, FS_TINY, COL_TEXT, s_prof_roles[i], cwd - 20);
        }
        rx += cwd + 6;
    }
    return (y - y0) + rowh;
}
// Discord-style user profile popout: dim backdrop, accent banner, big avatar,
// name, async-fetched bio, plus role chips and mutual servers.
static void draw_profile_popout(void)
{
    if (!s_prof_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));  // dim

    // Large landscape card: fixed header, two columns and a reserved footer.
    const int cw=896,ch=512,cx=(SCREEN_W-cw)/2,cy=(SCREEN_H-ch)/2;
    unsigned accent=s_prof_accent?s_prof_accent:COL_BLURPLE;
    ui_rounded_rect(cx,cy,cw,ch,12,COL_SIDEBAR);
    draw_profile_banner(cx,cy,cw,112,s_prof_id,s_prof_banner,accent);
    int avx=cx+76,avy=cy+111;char url[160]="";
    if(s_prof_avatar[0])snprintf(url,sizeof url,"https://cdn.discordapp.com/avatars/%s/%s.png?size=128",s_prof_id,s_prof_avatar);
    vita2d_draw_fill_circle(avx,avy,57,COL_SIDEBAR);draw_avatar(avx,avy,51,url,s_prof_name,accent);
    char activity[128]="",note[256]="";int status,blocked,is_self;
    store_lock();status=store_member_status(s_prof_id);const char *act=store_member_activity(s_prof_id);if(act)snprintf(activity,sizeof activity,"%s",act);
    const char *nt=store_get_note(s_prof_id);if(nt)snprintf(note,sizeof note,"%s",nt);
    is_self=!strcmp(s_prof_id,store_me_id());blocked=store_is_blocked(s_prof_id);store_unlock();
    draw_status_dot(avx+37,avy+37,status,COL_SIDEBAR);
    ui_text_bold_clip(cx+146,cy+120,FS_TITLE,COL_TEXT_BRIGHT,s_prof_name,cw-180);
    ui_text_clip(cx+146,cy+156,FS_SMALL,COL_TEXT_MUTED,activity[0]?activity:(status==1?TR("Online","Online"):status==2?TR("Idle","Ausente"):status==3?TR("Do not disturb","Não perturbe"):TR("Offline","Offline")),cw-180);
    ui_rounded_rect(cx+cw-48,cy+8,40,40,8,COL_ELEVATED);pi_draw(PI_X,cx+cw-28,cy+28,25,COL_TEXT_BRIGHT);
    const int lx=cx+22,rx=cx+466,lw=420,rw=408,top=cy+194;
    ui_rect(cx+450,top,1,250,COL_DIVIDER);
    s_prof_msg_btn[2]=s_prof_note_r[2]=s_prof_rolesedit_r[2]=0;
    ui_text_bold(lx,top,FS_SMALL,COL_TEXT_BRIGHT,TR("ABOUT ME","SOBRE MIM"));
    static char biobuf[260];int len=(int)strlen(s_prof_bio),shown=len;
    for(;;){memcpy(biobuf,s_prof_bio,shown);biobuf[shown]=0;if(shown<len)strcat(biobuf,"\xE2\x80\xA6");if(shown<=0||ui_richtext_height(FS_SMALL,biobuf,lw,FS_SMALL+4)<=112)break;shown--;while(shown>0&&((unsigned char)s_prof_bio[shown]&0xc0)==0x80)shown--;}
    if(len)ui_richtext_draw(lx,top+25,FS_SMALL,COL_TEXT,biobuf,lw,FS_SMALL+4);
    else ui_text(lx,top+25,FS_SMALL,COL_TEXT_MUTED,s_prof_loading?TR("Loading profile...","Carregando perfil..."):TR("No bio.","Sem biografia."));
    SceDateTime joined={0};unsigned long long sf=strtoull(s_prof_id,NULL,10);
    if(sf&&settings_local_unix((long long)((sf>>22)+1420070400000ULL)/1000,&joined)){
        char date[80];snprintf(date,sizeof date,TR("Discord member since: %02d/%02d/%04d","Membro desde: %02d/%02d/%04d"),joined.day,joined.month,joined.year);
        ui_text_clip(lx,top+146,FS_SMALL,COL_TEXT_MUTED,date,lw);
    }
    if(!is_self){
        ui_text_bold(lx,top+178,FS_TINY,COL_TEXT_MUTED,TR("NOTE","NOTA"));
        ui_rounded_rect(lx,top+197,lw,40,7,COL_ELEVATED);ui_text_clip(lx+12,top+209,FS_SMALL,note[0]?COL_TEXT:COL_TEXT_MUTED,note[0]?note:TR("Tap to add a note","Toque para adicionar nota"),lw-24);
        s_prof_note_r[0]=lx;s_prof_note_r[1]=top+197;s_prof_note_r[2]=lw;s_prof_note_r[3]=40;
        ui_rounded_rect(rx,top,rw,42,8,COL_BLURPLE);ui_text_bold_clip(rx+16,top+10,FS_BODY,COL_WHITE,TR("Send Message","Enviar mensagem"),rw-32);
        s_prof_msg_btn[0]=rx;s_prof_msg_btn[1]=top;s_prof_msg_btn[2]=rw;s_prof_msg_btn[3]=42;
    }
    int y=top+(is_self?0:52);
    if(s_prof_nroles){
        ui_text_bold(rx,y,FS_TINY,COL_TEXT_MUTED,TR("ROLES","CARGOS"));y+=20;
        int max=s_prof_nroles<4?s_prof_nroles:4;
        for(int i=0;i<max;i++){int xx=rx+(i%2)*204,yy=y+(i/2)*23;ui_rounded_rect(xx,yy,196,21,5,COL_ELEVATED);vita2d_draw_fill_circle(xx+9,yy+10,4,s_prof_role_colors[i]?s_prof_role_colors[i]:COL_TEXT_MUTED);ui_text_clip(xx+18,yy+2,FS_TINY,COL_TEXT,s_prof_roles[i],174);}
        y+=((max+1)/2)*23;
        if(s_prof_nroles>max){char more[32];snprintf(more,sizeof more,"+%d",s_prof_nroles-max);ui_text(rx,y,FS_TINY,COL_TEXT_MUTED,more);y+=16;}
    }
    guild *ppg=s_prof_guild[0]?store_find_guild(s_prof_guild):NULL;
    if(ppg&&(ppg->my_perms&PERM_MANAGE_ROLES)&&!is_self){ui_rounded_rect(rx,y,rw,25,6,COL_ELEVATED);ui_text_clip(rx+10,y+4,FS_TINY,COL_TEXT_BRIGHT,TR("Manage Roles","Gerenciar cargos"),rw-20);s_prof_rolesedit_r[0]=rx;s_prof_rolesedit_r[1]=y;s_prof_rolesedit_r[2]=rw;s_prof_rolesedit_r[3]=25;y+=30;}
    if(s_prof_nmut&&y<top+220){char h[64];snprintf(h,sizeof h,TR("Mutual servers: %d","Servidores em comum: %d"),s_prof_nmut);ui_text_bold(rx,y,FS_SMALL,COL_TEXT_BRIGHT,h);y+=23;
        for(int i=0;i<s_prof_nmut;i++){int yy=y+(i/2)*20;if(yy+20>top+252)break;ui_text_clip(rx+(i%2)*204,yy,FS_TINY,COL_TEXT,s_prof_mutuals[i],196);}
    }
    ui_rect(cx+20,cy+ch-46,cw-40,1,COL_DIVIDER);
    // Block / Unblock button (bottom-left), unless this is us.
    s_prof_block_btn[2] = 0;
    if (s_prof_id[0] && !(store_me_id() && strcmp(s_prof_id, store_me_id()) == 0)) {
        bool blocked = store_is_blocked(s_prof_id);
        int bx = cx + 20, by = cy + ch - 38, bw = 130, bh = 30;
        ui_rounded_rect(bx, by, bw, bh, 6, blocked ? COL_ELEVATED : COL_RED);
        ui_text_bold(bx + 12, by + 4, FS_TINY, COL_WHITE, blocked ? TR("Unblock","Desbloquear") : TR("Block","Bloquear"));
        s_prof_block_btn[0]=bx; s_prof_block_btn[1]=by; s_prof_block_btn[2]=bw; s_prof_block_btn[3]=bh;
    }
    // Moderation buttons: each shown only if our role has the matching permission
    // and never on ourselves. Armed (red) = tap again to confirm.
    s_prof_kick_btn[2] = s_prof_ban_btn[2] = s_prof_timeout_btn[2] = 0;
    if (s_prof_id[0] && s_prof_guild[0] &&
        !(store_me_id() && strcmp(s_prof_id, store_me_id()) == 0)) {
        guild *pg = store_find_guild(s_prof_guild);
        unsigned long long pm = pg ? pg->my_perms : 0;
        struct { int *r; const char *l; unsigned long long need; int act; } mb[3] = {
            { s_prof_kick_btn,    s_prof_mod_arm == 1 ? TR("Kick?","Expulsar?") : TR("Kick","Expulsar"),    PERM_KICK,     1 },
            { s_prof_ban_btn,     s_prof_mod_arm == 2 ? TR("Ban?","Banir?")  : TR("Ban","Banir"),     PERM_BAN,      2 },
            { s_prof_timeout_btn, s_prof_mod_arm == 3 ? "5m?"   : TR("Timeout","Suspender"), PERM_MODERATE, 3 },
        };
        int mx = cx + 160, my = cy + ch - 38, mh = 30;
        for (int i = 0; i < 3; i++) {
            if (!(pm & mb[i].need)) continue;
            int mw = 96;
            ui_rounded_rect(mx, my, mw, mh, 6, s_prof_mod_arm == mb[i].act ? COL_RED : COL_ELEVATED);
            int lx = mx + (mw - (int)strlen(mb[i].l) * 6) / 2; if (lx < mx + 4) lx = mx + 4;
            ui_text(lx, my + 4, FS_TINY, COL_WHITE, mb[i].l);
            mb[i].r[0]=mx; mb[i].r[1]=my; mb[i].r[2]=mw; mb[i].r[3]=mh;
            mx += mw + 6;
        }
    }
    ui_text(cx + cw - 70, cy + ch - 22, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
    int *focus[]={s_prof_msg_btn,s_prof_note_r,s_prof_rolesedit_r,s_prof_block_btn,s_prof_kick_btn,s_prof_ban_btn,s_prof_timeout_btn};modal_outline(5,focus,7);
}

// Shared action dispatch for touch and directional controls.
/* Switch only the wrapping of the storage root; account keys, notes and cache
 * remain valid. A temporary session can unlock an existing protected store. */
static void vault_settings_action(bool unlock_only){
    int mode=tokenstore_protection();bool was_open=tokenstore_unlocked();
    char old[256]={0},next[256]={0},confirm[256]={0};
    if(mode==TOKENSTORE_ERROR){
        set_toast(TR("Keyring unreadable; files preserved","Cofre ilegível; arquivos preservados"));goto done;
    }
    if(mode==TOKENSTORE_PASSWORD){
        if(!ime_get_secret(TR("Current vault password","Senha atual do cofre"),old,sizeof old))goto done;
        if(!was_open&&!tokenstore_open(old,true)){
            set_toast(TR("Could not unlock vault","Não foi possível abrir o cofre"));goto done;
        }
        if(!unlock_only&&!tokenstore_change_protection(old,NULL)){
            set_toast(TR("Could not disable password","Não foi possível desativar a senha"));goto refresh;
        }
    }else{
        if(!was_open&&!tokenstore_open(NULL,true)){
            set_toast(TR("Encrypted storage unavailable","Armazenamento criptografado indisponível"));goto done;
        }
        if(!unlock_only){
            if(!ime_get_secret(TR("New vault password (12+ characters)","Nova senha do cofre (12+ caracteres)"),next,sizeof next))goto refresh;
            if(strlen(next)<12){set_toast(TR("Use at least 12 characters","Use pelo menos 12 caracteres"));goto refresh;}
            if(!ime_get_secret(TR("Confirm vault password","Confirme a senha do cofre"),confirm,sizeof confirm))goto refresh;
            if(strcmp(next,confirm)){set_toast(TR("Passwords do not match","As senhas não coincidem"));goto refresh;}
            if(!tokenstore_change_protection(NULL,next)){
                set_toast(TR("Could not enable password","Não foi possível ativar a senha"));goto refresh;
            }
        }
    }
    set_toast(unlock_only?TR("Encrypted storage unlocked","Armazenamento criptografado aberto"):
        mode==TOKENSTORE_PASSWORD?TR("Password off; sessions remain encrypted","Senha desligada; sessões criptografadas"):
        TR("Personal vault password enabled","Senha do cofre pessoal ativada"));
refresh:
    if(!was_open&&tokenstore_unlocked()){
        char uid[24],name[96],avatar[40];store_lock();
        snprintf(uid,sizeof uid,"%s",store_me_id());snprintf(name,sizeof name,"%s",store_me_name());
        snprintf(avatar,sizeof avatar,"%s",store_me_avatar());store_unlock();
        if(uid[0]&&s_token[0]){
            if(!tokenstore_save_account(s_token,name,uid,avatar))
                set_toast(TR("Current session could not be saved","Não foi possível salvar a sessão atual"));
            else sceIoRemove("ux0:data/discord/account/token.txt");
            imagecache_set_account(uid);
        }
    }
done:
    mbedtls_platform_zeroize(old,sizeof old);mbedtls_platform_zeroize(next,sizeof next);
    mbedtls_platform_zeroize(confirm,sizeof confirm);s_vault_mode=tokenstore_protection();
}
static void settings_action(int id,int x,int tap){
    if(id==70||id==71){g_settings.theme=id-70;theme_set(g_settings.theme);settings_save();}
    else if(id==SA_NAME)settings_edit_name();
    else if(id==SA_AVATAR)settings_change_avatar();
    else if(id==SA_CAMERA_TEST){if(voice_active()||voice_mic_test_active())set_toast(TR("Leave call or stop test first","Saia da chamada ou pare o teste primeiro"));else if(tap)camera_preview_lab();}
    else if(id==SA_CAMERA_DEVICE){g_settings.camera_device^=1;settings_save();}
    else if(id==SA_CAMERA_MIRROR){g_settings.camera_mirror^=1;settings_save();}
    else if(id==SA_BIO)edit_bio();
    else if(id==SA_CUSTOM){char t[128];snprintf(t,sizeof t,"%s",s_me_custom);if(ime_get_text(TR("Custom status","Status personalizado"),s_me_custom,t,sizeof t)){snprintf(s_me_custom,sizeof s_me_custom,"%s",t);gateway_set_custom_status(t);}}
    else if(id==SA_SWITCH)open_accounts();
    else if(id==SA_LOCK)settings_select_page(1);
    else if(id==SA_DIAG_VERBOSE){console_set_verbose(!console_verbose());}
    else if(id==SA_DIAG_PERF){console_set_perf_logging(!console_perf_logging());}
    else if(id==SA_DIAG_EXPORT){if(!console_request_export())set_toast(TR("Diagnostics busy or unavailable","Diagnóstico ocupado ou indisponível"));}
    else if(id==SA_DIAG_CLEAR){if(!console_request_clear())set_toast(TR("Diagnostics busy or unavailable","Diagnóstico ocupado ou indisponível"));}
    else if(id==SA_PARTY_INSTALL){if(voice_active()||voice_mic_test_active())set_toast(TR("Leave call or stop test first","Saia da chamada ou pare o teste primeiro"));else if(tap)party_installer_screen(1);}
    else if(id==SA_SECURITY_MONITOR){g_settings.perf_overlay^=1;settings_save();}
    else if(id==SA_VAULT_TOGGLE)vault_settings_action(false);
    else if(id==SA_VAULT_UNLOCK)vault_settings_action(true);
    else if(id==SA_LOCK_SET)password_edit(0);
    else if(id==SA_LOCK_REMOVE&&settings_locked())password_edit(1);
    else if(id==SA_LOGOUT){if(s_settings_page!=7)settings_select_page(7);else{s_logout_req=true;s_settings_open=false;}}
    else if(id==SA_MIC_TEST){if(voice_mic_test_active())voice_mic_test_stop();else if(voice_active())set_toast(TR("Leave call before test","Saia da chamada para testar"));else if(voice_mic_test_start()<0)set_toast(TR("Microphone test failed","Falha no teste do microfone"));}
    else if(id==SA_AUDIO_TEST){if(!voice_active()&&!voice_mic_test_active())voice_audio_cue(1);}
    else if(id==SA_MIC_GAIN||id==SA_OUT_GAIN){for(int i=0;i<s_setting_n;i++)if(s_setting_hits[i].id==id){setting_hit h=s_setting_hits[i];int v=((x-h.x)*200+(h.w-1)/2)/(h.w>1?h.w-1:1);if(v<0)v=0;if(v>200)v=200;if(id==SA_MIC_GAIN)__atomic_store_n(&g_settings.mic_gain,v,__ATOMIC_RELAXED);else __atomic_store_n(&g_settings.output_gain,v,__ATOMIC_RELAXED);if(tap){settings_save();s_gain_dirty=false;}else s_gain_dirty=true;break;}}
    else if(id==SA_NOISE){__atomic_store_n(&g_settings.noise_reduction,!g_settings.noise_reduction,__ATOMIC_RELAXED);settings_save();}
    else if(id==SA_PTT){voice_audio_ptt_set(0);__atomic_store_n(&g_settings.push_to_talk,!g_settings.push_to_talk,__ATOMIC_RELAXED);settings_save();}
    else if(id==SA_ECHO){
#if VD_HAVE_AEC
        __atomic_store_n(&g_settings.echo_cancel,!g_settings.echo_cancel,__ATOMIC_RELAXED);settings_save();
#else
        set_toast(TR("Echo cancellation unavailable in this build","Cancelamento de eco indisponível nesta versão"));
#endif
    }
    else if(id==SA_SENS){__atomic_store_n(&g_settings.mic_sensitivity,(g_settings.mic_sensitivity+25)%125,__ATOMIC_RELAXED);settings_save();}
    else if(id==SA_MIC_SOURCE){if(voice_active()||voice_mic_test_active()){set_toast(TR("Leave call or stop test first","Saia da chamada ou pare o teste primeiro"));return;}int old=g_settings.mic_source;g_settings.mic_source=old==1?2:1;if(settings_apply_mic_source()<0){g_settings.mic_source=old;set_toast(TR("Microphone route unavailable","Entrada de microfone indisponível"));}else settings_save();}
    else if(id>=SA_STATUS&&id<SA_STATUS+4){static const int code[]={1,2,3,0};static const char *st[]={"online","idle","dnd","invisible"};s_my_status=code[id-SA_STATUS];gateway_set_status(st[id-SA_STATUS]);}
    else if(id>=SA_PREF&&id<SA_PREF+10){switch(id-SA_PREF){
        case 0:g_settings.theme^=1;theme_set(g_settings.theme);break;
        case 1:g_settings.accent=(g_settings.accent+1)%theme_accent_count();theme_set_accent(g_settings.accent);break;
        case 2:g_settings.font_size=(g_settings.font_size+1)%3;font_set(g_settings.font_size);break;
        case 3:g_settings.density^=1;break;
        case 4:g_settings.clock_24h^=1;break;
        case 5:g_settings.open_last^=1;break;
        case 6:g_settings.low_battery^=1;break;
        case 7:g_settings.language=(g_settings.language+1)%VD_LANG_COUNT;break;
        case 8:__atomic_store_n(&g_settings.mute_message_sounds,!__atomic_load_n(&g_settings.mute_message_sounds,__ATOMIC_RELAXED),__ATOMIC_RELAXED);break;
        case 9:g_settings.perf_overlay^=1;break;
    }settings_save();}
}
static void setting_register(int id,int x,int y,int w,int h){
    if(s_setting_n>=24)return;
    if(s_settings_content_focus&&s_settings_focus==s_setting_n)ui_rounded_rect(x-2,y-2,w+4,h+4,10,COL_BLURPLE);
    s_setting_hits[s_setting_n++]=(setting_hit){id,x,y,w,h};
}
static void setting_button(int id,int x,int y,int w,int h,const char *label,unsigned bg,unsigned col){
    setting_register(id,x,y,w,h);ui_rounded_rect(x,y,w,h,8,bg);
    ui_text_bold_clip(x+12,y+(h-FS_SMALL)/2-1,FS_SMALL,col,label,w-24);
}
static void setting_switch(int id,int x,int y,int w,int h,const char *label,int on){
    setting_register(id,x,y,w,h);ui_rounded_rect(x,y,w,h,8,COL_ELEVATED);
    ui_text_bold_clip(x+12,y+(h-FS_SMALL)/2-1,FS_SMALL,COL_TEXT_BRIGHT,label,w-80);
    int sx=x+w-55,sy=y+(h-24)/2;ui_rounded_rect(sx,sy,44,24,12,on?COL_GREEN:COL_SIDEBAR);
    vita2d_draw_fill_circle(sx+(on?32:12),sy+12,9,COL_WHITE);
}
static void setting_slider(int id,int x,int y,int w,const char *label,int value){
    char v[100];snprintf(v,sizeof v,"%s: %d%%",label,value);
    ui_text_bold_clip(x,y,FS_BODY,COL_TEXT_BRIGHT,v,w);
    setting_register(id,x,y+36,w,42);ui_rounded_rect(x,y+49,w,12,6,COL_SIDEBAR);
    int fill=w*value/200;if(fill>0)ui_rounded_rect(x,y+49,fill,12,6,COL_BLURPLE);
    vita2d_draw_fill_circle(x+fill,y+55,10,COL_TEXT_BRIGHT);
}
static void draw_settings(void){
    if(!s_settings_open)return;
    s_setting_n=0;
    ui_rect(0,0,SCREEN_W,SCREEN_H,COL_CHAT);
    ui_rect(0,0,SETTINGS_NAV_W,SCREEN_H,COL_SIDEBAR);
    ui_rect(SETTINGS_NAV_W-1,0,1,SCREEN_H,COL_DIVIDER);
    char name[96],username[96],uid[24],avatar[40],u[256]="";
    store_lock();snprintf(name,sizeof name,"%s",store_me_name());snprintf(username,sizeof username,"%s",store_me_username());snprintf(uid,sizeof uid,"%s",store_me_id());snprintf(avatar,sizeof avatar,"%s",store_me_avatar());store_unlock();
    if(uid[0]&&avatar[0])snprintf(u,sizeof u,"https://cdn.discordapp.com/avatars/%s/%s.png?size=128",uid,avatar);
    ui_text_bold_clip(18,18,FS_HEADER,COL_TEXT_BRIGHT,TR("Settings","Configurações"),SETTINGS_NAV_W-36);
    ui_text_clip(18,51,FS_TINY,COL_TEXT_MUTED,TR("Discord for PS Vita","Discord para PS Vita"),SETTINGS_NAV_W-36);
    const char *lab[]={TR("Account","Conta"),TR("App lock","Bloqueio por senha"),TR("Voice & video","Voz e vídeo"),TR("Appearance","Aparência"),TR("Accessibility","Acessibilidade"),TR("System","Sistema"),TR("Language & time","Idioma e horário"),TR("Log out","Sair"),TR("Security & privacy","Segurança e priv."),TR("Diagnostics","Diagnóstico"),TR("Camera","Câmera")};
    const phosphor_icon ico[]={PI_USER,PI_SHIELD,PI_MICROPHONE,PI_PAINT_BRUSH,PI_TEXT_AA,PI_MONITOR,PI_TRANSLATE,PI_SIGN_OUT,PI_SHIELD,PI_CODE,PI_MONITOR};
    for(int i=0;i<SETTINGS_PAGE_COUNT;i++){int page=s_settings_pages[i],y=88+i*SETTINGS_NAV_STEP,active=page==s_settings_page||(page==0&&s_settings_page==1);
        if(active){ui_rounded_rect(8,y,SETTINGS_NAV_W-16,42,9,COL_SELECTED);ui_rect(8,y+7,3,28,COL_BLURPLE);}
        unsigned col=page==7?COL_RED:active?COL_TEXT_BRIGHT:COL_TEXT_MUTED;
        pi_draw(ico[page],30,y+21,22,col);ui_text_clip(54,y+10,FS_SMALL,col,lab[page],SETTINGS_NAV_W-64);
    }
    const int cx=SETTINGS_NAV_W+18,cw=SCREEN_W-cx-18;
    ui_text_bold_clip(cx,17,FS_TITLE,COL_TEXT_BRIGHT,lab[s_settings_page],cw-64);
    ui_rounded_rect(908,9,42,42,10,COL_ELEVATED);pi_draw(PI_X,929,30,24,COL_TEXT_BRIGHT);
    ui_rect(cx,62,cw,1,COL_DIVIDER);
    if(s_settings_page==0){
        ui_rounded_rect(cx,76,cw,112,12,COL_ELEVATED);
        draw_avatar(cx+56,132,42,u,name,COL_BLURPLE);
        int tx=cx+110,tw=cw-122;
        ui_text_bold_clip(tx,84,FS_HEADER,COL_TEXT_BRIGHT,name,tw);
        char handle[100];snprintf(handle,sizeof handle,"@%s",username);ui_text_clip(tx,115,FS_SMALL,COL_TEXT_MUTED,username[0]?handle:TR("Username unavailable","Usuário indisponível"),tw);
        int w=(tw-8)/2;
        setting_button(SA_NAME,tx,145,w,34,TR("Edit profile","Editar perfil"),COL_BLURPLE,COL_WHITE);
        setting_button(SA_AVATAR,tx+w+8,145,tw-w-8,34,TR("Change avatar","Trocar avatar"),COL_SIDEBAR,COL_TEXT_BRIGHT);
        int half=(cw-12)/2;
        ui_rounded_rect(cx,198,half,154,10,COL_ELEVATED);
        ui_text_bold(cx+12,208,FS_SMALL,COL_TEXT_BRIGHT,TR("ABOUT ME","SOBRE MIM"));
        ui_text_clip(cx+12,240,FS_SMALL,COL_TEXT_MUTED,s_me_loading?TR("Loading...","Carregando..."):s_me_bio[0]?s_me_bio:TR("No bio yet","Sem biografia"),half-24);
        setting_button(SA_BIO,cx+12,300,half-24,40,TR("Edit bio","Editar biografia"),COL_SIDEBAR,COL_TEXT_BRIGHT);
        int sx=cx+half+12;
        ui_rounded_rect(sx,198,half,154,10,COL_ELEVATED);
        ui_text_bold(sx+12,208,FS_SMALL,COL_TEXT_BRIGHT,"STATUS");
        const char *st[]={TR("Online","Online"),TR("Idle","Ausente"),TR("DND","Ocupado"),TR("Invisible","Invisível")};int codes[]={1,2,3,0},sw=(half-32)/2;
        for(int i=0;i<4;i++){int x=sx+12+(i%2)*(sw+8),y=240+(i/2)*48;setting_register(SA_STATUS+i,x,y,sw,40);ui_rounded_rect(x,y,sw,40,8,s_my_status==codes[i]?COL_BLURPLE:COL_SIDEBAR);draw_status_dot(x+12,y+20,codes[i],COL_SIDEBAR);ui_text_clip(x+25,y+10,FS_SMALL,COL_TEXT_BRIGHT,st[i],sw-28);}
        setting_button(SA_CUSTOM,cx,364,cw,48,s_me_custom[0]?s_me_custom:TR("Custom status","Status personalizado"),COL_ELEVATED,COL_TEXT_BRIGHT);
        int bw=(cw-16)/3;
        setting_button(SA_SWITCH,cx,432,bw,52,TR("Switch account","Trocar conta"),COL_ELEVATED,COL_TEXT_BRIGHT);
        setting_button(SA_LOCK,cx+bw+8,432,bw,52,TR("App lock","Senha local"),COL_ELEVATED,COL_TEXT_BRIGHT);
        setting_button(SA_LOGOUT,cx+2*(bw+8),432,cw-2*(bw+8),52,TR("Log out","Sair da conta"),COL_RED,COL_WHITE);
        return;
    }
    if(s_settings_page==1){
        ui_rounded_rect(cx,80,cw,100,12,COL_ELEVATED);
        pi_draw(PI_SHIELD,cx+40,130,40,COL_BLURPLE);
        ui_text_bold_clip(cx+78,96,FS_HEADER,COL_TEXT_BRIGHT,TR("App lock","Bloqueio do aplicativo"),cw-90);
        ui_text_clip(cx+78,132,FS_BODY,settings_locked()?COL_GREEN:COL_TEXT_MUTED,settings_locked()?TR("Enabled","Ativado"):TR("Disabled","Desativado"),cw-90);
        setting_button(SA_LOCK_SET,cx,198,cw,54,settings_locked()?TR("Change unlock password","Alterar senha de desbloqueio"):TR("Set unlock password","Definir senha de desbloqueio"),COL_BLURPLE,COL_WHITE);
        if(settings_locked())setting_button(SA_LOCK_REMOVE,cx,264,cw,54,TR("Disable lock","Desativar bloqueio"),COL_RED,COL_WHITE);
        ui_text_wrapped(cx,342,FS_BODY,COL_TEXT_MUTED,TR("Local unlock password only, not your Discord login password. Does not encrypt account data.","Senha local de desbloqueio, diferente da senha de login do Discord. Não criptografa dados da conta."),cw,FS_BODY+6);return;
    }
    if(s_settings_page==2){
        ui_rounded_rect(cx,76,cw,126,12,COL_ELEVATED);
        ui_text_bold(cx+14,86,FS_HEADER,COL_TEXT_BRIGHT,TR("Microphone test","Teste de microfone"));
        ui_text_clip(cx+14,120,FS_SMALL,COL_TEXT_MUTED,TR("Speak and listen (use headphones)","Fale e ouça (use fones de ouvido)"),cw-28);
        int w=(cw-36)/2;
        setting_button(SA_MIC_TEST,cx+14,142,w,40,voice_mic_test_active()?TR("Stop test","Parar teste"):TR("Start test","Iniciar teste"),voice_mic_test_active()?COL_RED:COL_BLURPLE,COL_WHITE);
        setting_button(SA_AUDIO_TEST,cx+22+w,142,w,40,TR("Test headphones","Testar fone"),COL_SIDEBAR,COL_TEXT_BRIGHT);
        ui_rounded_rect(cx+14,190,cw-28,8,4,COL_SIDEBAR);int peak=voice_mic_test_level();if(peak>0)ui_rounded_rect(cx+14,190,(cw-28)*peak/100,8,4,COL_GREEN);
        ui_rounded_rect(cx,210,cw,178,12,COL_ELEVATED);
        setting_slider(SA_MIC_GAIN,cx+20,214,cw-40,TR("Microphone volume","Volume do microfone"),g_settings.mic_gain);
        setting_slider(SA_OUT_GAIN,cx+20,300,cw-40,TR("Headphone volume","Volume do fone"),g_settings.output_gain);
        setting_button(SA_MIC_SOURCE,cx,394,cw,38,g_settings.mic_source==2?TR("Microphone: wired headset","Microfone: fone com fio"):g_settings.mic_source==1?TR("Microphone: built-in","Microfone: interno do Vita"):TR("Microphone: automatic (tap to choose)","Microfone: automático (toque para escolher)"),COL_ELEVATED,COL_TEXT_BRIGHT);
        int bw=(cw-10)/2;
        setting_switch(SA_NOISE,cx,438,bw,40,TR("Noise gate","Redução de ruído"),g_settings.noise_reduction);
        setting_switch(SA_PTT,cx+bw+10,438,bw,40,TR("PTT: hold SELECT","PTT: segure SELECT"),g_settings.push_to_talk);
        char sens[80];snprintf(sens,sizeof sens,TR("Speech detection sensitivity: %d%%","Sensibilidade de detecção: %d%%"),g_settings.mic_sensitivity);
        setting_button(SA_SENS,cx,484,bw,40,sens,COL_ELEVATED,COL_TEXT_BRIGHT);
#if VD_HAVE_AEC
        setting_switch(SA_ECHO,cx+bw+10,484,bw,40,TR("Echo cancellation","Cancelar eco"),g_settings.echo_cancel);
#else
        setting_button(SA_ECHO,cx+bw+10,484,bw,40,TR("Echo cancel unavailable","Cancelamento de eco indisponível"),COL_ELEVATED,COL_TEXT_MUTED);
#endif
        return;
    }
    if(s_settings_page==8){
        int mode=s_vault_mode;
        bool opened=tokenstore_unlocked();
        ui_text_bold_clip(cx,78,FS_BODY,COL_TEXT_BRIGHT,TR("Personal vault (optional)","Cofre pessoal (opcional)"),cw);
        const char *vault_status=mode==TOKENSTORE_ERROR?TR("Storage error - files preserved","Erro de armazenamento - arquivos preservados"):
            mode==TOKENSTORE_PASSWORD?(opened?TR("Password enabled - unlocked","Senha ativada - aberto"):TR("Password enabled - locked","Senha ativada - fechado")):
            opened?TR("Password off - encrypted sessions saved","Senha desligada - sessões salvas e criptografadas"):TR("Encrypted storage unavailable","Armazenamento criptografado indisponível");
        ui_text_clip(cx,110,FS_SMALL,opened?COL_GREEN:COL_TEXT_MUTED,vault_status,cw);
        int bw=(cw-10)/2;
        if(mode!=TOKENSTORE_ERROR){
            setting_button(SA_VAULT_TOGGLE,cx,140,opened?cw:bw,42,mode==TOKENSTORE_PASSWORD?TR("Disable vault password","Desativar senha do cofre"):TR("Enable vault password","Ativar senha do cofre"),COL_ELEVATED,COL_TEXT_BRIGHT);
            if(!opened)setting_button(SA_VAULT_UNLOCK,cx+bw+10,140,bw,42,TR("Unlock / retry","Abrir / tentar novamente"),COL_BLURPLE,COL_WHITE);
        }
        ui_text_wrapped(cx,192,FS_SMALL,COL_TEXT_MUTED,mode==TOKENSTORE_AUTOMATIC?
            TR("No startup password. Local key also lives on storage; use a password for stronger protection.","Sem senha ao iniciar. A chave fica no armazenamento; use senha para maior proteção."):
            TR("Credentials, cache and personal notes remain encrypted. Disabling the password keeps your data.","Credenciais, cache e notas continuam criptografados. Desativar a senha mantém seus dados."),cw,FS_SMALL+4);
        char cache[128];snprintf(cache,sizeof cache,TR("Encrypted image cache: %u MiB (last scan)","Cache criptografado: %u MiB (última leitura)"),imagecache_disk_bytes()/1048576u);
        ui_text_clip(cx,258,FS_SMALL,COL_TEXT_MUTED,cache,cw);
        ui_text_clip(cx,290,FS_SMALL,COL_TEXT_MUTED,TR("TLS 1.2+ / certificate and hostname required","TLS 1.2+ / certificado e domínio obrigatórios"),cw);
        char status[128];snprintf(status,sizeof status,TR("Gateway: %s | Voice: %s","Gateway: %s | Voz: %s"),gateway_status(),voice_active()?voice_status():TR("Inactive","Inativa"));
        ui_text_clip(cx,322,FS_SMALL,COL_TEXT_MUTED,status,cw);
        ui_text_clip(cx,354,FS_SMALL,COL_TEXT_MUTED,call_e2ee_label(),cw);
#if VD_UNSAFE_VPK
        ui_text_clip(cx,386,FS_SMALL,COL_TEXT_MUTED,TR("VPK: elevated permissions","VPK: permissões elevadas"),cw);
#else
        ui_text_clip(cx,386,FS_SMALL,COL_TEXT_MUTED,TR("VPK: restricted permission build","VPK: compilação com permissões restritas"),cw);
#endif
        setting_switch(SA_SECURITY_MONITOR,cx,426,cw,48,TR("Performance monitor","Monitor de desempenho"),g_settings.perf_overlay);
        return;
    }
    if(s_settings_page==9){
        ui_text_wrapped(cx,82,FS_SMALL,COL_TEXT_MUTED,TR("Basic logging is local. Optional detail and performance logging reset on restart.","Logs básicos locais. Diagnóstico detalhado e desempenho desligam ao reiniciar."),cw,FS_SMALL+5);
        setting_switch(SA_DIAG_VERBOSE,cx,145,cw,48,TR("Advanced diagnostics","Diagnóstico avançado"),console_verbose());
        setting_switch(SA_DIAG_PERF,cx,204,cw,48,TR("Performance logging","Registro de desempenho"),console_perf_logging());
        setting_button(SA_DIAG_EXPORT,cx,263,cw,48,TR("Export local diagnostic report","Exportar relatório local"),COL_BLURPLE,COL_WHITE);
        setting_button(SA_DIAG_CLEAR,cx,322,cw,48,TR("Clear local logs","Limpar registros locais"),COL_RED,COL_WHITE);
        int ds=console_request_status(),err=console_io_error(),we=console_writer_error();
        char live[96],report[96],detail[160];console_current_name(live,sizeof live);console_export_name(report,sizeof report);
        snprintf(detail,sizeof detail,"%s | %u B | %s",ds==1?TR("Working","Processando"):ds==2?TR("Completed","Concluido"):ds<0?TR("Failed","Falhou"):TR("Live log","Log ativo"),console_written_bytes(),we?TR("Main-loop fallback","Gravador alternativo"):TR("Writer","Gravador"));
        ui_text_clip(cx,379,FS_SMALL,err?COL_RED:COL_TEXT_BRIGHT,detail,cw);
        if(err||we){snprintf(detail,sizeof detail,"IO 0x%08X / stage %d | thread 0x%08X",(unsigned)err,console_io_stage(),(unsigned)we);ui_text_clip(cx,399,FS_TINY,COL_RED,detail,cw);}
        else ui_text_clip(cx,399,FS_TINY,COL_TEXT_MUTED,"ux0:data/discord/logs/",cw);
        ui_text_clip(cx,419,FS_TINY,COL_TEXT_BRIGHT,live,cw);
        ui_text_clip(cx,439,FS_TINY,COL_TEXT_BRIGHT,report[0]?report:TR("Export report to create a new file","Exporte para gerar outro arquivo"),cw);
        ui_text_clip(cx,459,FS_TINY,COL_TEXT_MUTED,"Build " APP_VERSION " / " APP_REVISION,cw);
        setting_button(SA_PARTY_INSTALL,cx,485,cw,40,party_installer_enabled()?TR("Experimental background calls - update","Chamadas em segundo plano - atualizar"):TR("Experimental background calls - enable","Ativar chamadas em segundo plano (experimental)"),COL_ELEVATED,COL_TEXT_BRIGHT);
        return;
    }
    if(s_settings_page==10){
        ui_text_wrapped(cx,80,FS_BODY,COL_TEXT_MUTED,TR("Local camera preview only. No video is sent to Discord.","Prévia local da câmera. Nenhum vídeo é enviado ao Discord."),cw,FS_BODY+6);
        setting_button(SA_CAMERA_TEST,cx,150,cw,52,TR("Open local camera test","Abrir teste local da câmera"),COL_BLURPLE,COL_WHITE);
        setting_button(SA_CAMERA_DEVICE,cx,216,cw,52,g_settings.camera_device?TR("Camera: rear","Câmera: traseira"):TR("Camera: front","Câmera: frontal"),COL_ELEVATED,COL_TEXT_BRIGHT);
        setting_switch(SA_CAMERA_MIRROR,cx,282,cw,52,TR("Mirror front preview","Espelhar prévia frontal"),g_settings.camera_mirror);
        return;
    }
    if(s_settings_page==7){ui_text_wrapped(cx,92,FS_BODY,COL_TEXT,TR("Sign out of the current account?","Sair da conta atual?"),cw,FS_BODY+6);setting_button(SA_LOGOUT,cx,170,cw,56,TR("Log out","Sair da conta"),COL_RED,COL_WHITE);return;}
    if(s_settings_page==3){
        ui_text_bold_clip(cx,82,FS_BODY,COL_TEXT_BRIGHT,TR("Choose theme","Escolher tema"),cw);
        int half=(cw-12)/2;
        setting_button(70,cx,120,half,72,TR("Dark","Escuro"),!g_settings.theme?COL_BLURPLE:COL_ELEVATED,COL_TEXT_BRIGHT);
        setting_button(71,cx+half+12,120,cw-half-12,72,TR("Light","Claro"),g_settings.theme?COL_BLURPLE:COL_ELEVATED,COL_TEXT_BRIGHT);
        setting_button(SA_PREF+1,cx,214,cw,64,TR("Change accent color","Alterar cor de destaque"),COL_ELEVATED,COL_TEXT_BRIGHT);
        ui_rounded_rect(cx+cw-90,230,64,32,6,COL_BLURPLE);return;
    }
    const char *names[]={TR("Theme","Tema"),TR("Accent","Cor de destaque"),TR("UI scale","Escala da interface"),TR("Density","Densidade"),TR("Clock","Relógio"),TR("Open To","Abrir em"),TR("Low Battery","Economia de bateria"),TR("Language","Idioma"),TR("Mute message sounds","Silenciar sons de mensagens"),TR("Performance monitor","Monitor de desempenho")};
    const char *fs[]={TR("Small","Pequena"),TR("Medium","Média"),TR("Large","Grande")};
    const char *val[]={g_settings.theme?TR("Light","Claro"):TR("Dark","Escuro"),"",fs[g_settings.font_size%3],g_settings.density?TR("Compact","Compacto"):TR("Cozy","Confortável"),g_settings.clock_24h?TR("24-hour","24 horas"):TR("12-hour","12 horas"),g_settings.open_last?TR("Last channel","Último canal"):TR("Home","Início"),g_settings.low_battery?TR("On","Sim"):TR("Off","Não"),vd_lang_name(g_settings.language),g_settings.mute_message_sounds?TR("On","Sim"):TR("Off","Não"),g_settings.perf_overlay?TR("On","Sim"):TR("Off","Não")};
    int y=84;
    for(int i=0;i<10;i++){int cat=i<2?3:i<4?4:i==4||i==7?6:5;if(cat!=s_settings_page)continue;
        setting_register(SA_PREF+i,cx,y,cw,78);ui_rounded_rect(cx,y,cw,78,10,COL_ELEVATED);
        ui_text_bold_clip(cx+16,y+10,FS_BODY,COL_TEXT_BRIGHT,names[i],cw-70);
        if(i==1)ui_rounded_rect(cx+16,y+42,74,24,6,COL_BLURPLE);else ui_text_clip(cx+16,y+43,FS_SMALL,COL_TEXT_MUTED,val[i],cw-60);
        pi_draw(PI_CARET_RIGHT,cx+cw-27,y+39,23,COL_TEXT_MUTED);y+=90;
    }
}

// Account switcher: saved accounts + "Add Account".
static void draw_accounts(void)
{
    if (!s_accounts_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 360, ch = 300, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Accounts","Contas"));
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
    int y = cy + 50;
    for (int i = 0; i < s_accounts_n; i++) {
        bool active = store_me_id()[0] && strcmp(s_accounts[i].id, store_me_id()) == 0;
        if (active||(s_modal_kind==2&&i==s_modal_sel)) ui_rounded_rect(cx + 12, y - 2, cw - 24, 38, 8, COL_SELECTED);
        char url[256] = "";
        if (s_accounts[i].avatar[0] && s_accounts[i].id[0])
            snprintf(url, sizeof(url), "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                     s_accounts[i].id, s_accounts[i].avatar);
        draw_avatar(cx + 32, y + 16, 14, url, s_accounts[i].name, COL_BLURPLE);
        ui_text_bold(cx + 56, y + 8, FS_SMALL, COL_TEXT_BRIGHT, s_accounts[i].name);
        if (active) ui_text(cx + cw - 60, y + 10, FS_TINY, COL_GREEN, TR("active","ativa"));
        s_acc_hit_y0[i] = y; s_acc_hit_y1[i] = y + 36;
        y += 40;
    }
    int bx = cx + 16, bw = cw - 32, bh = 34;
    ui_rounded_rect(bx, y, bw, bh, 8, COL_BLURPLE);
    int aw = ui_text_bold_w(FS_BODY, TR("+ Add Account","+ Adicionar conta"));
    ui_text_bold(cx + cw / 2 - aw / 2, y + 8, FS_BODY, COL_WHITE, TR("+ Add Account","+ Adicionar conta"));
    s_acc_add_r[0] = bx; s_acc_add_r[1] = y; s_acc_add_r[2] = bw; s_acc_add_r[3] = bh;if(s_modal_kind==2&&s_modal_sel==s_accounts_n)focus_outline(s_acc_add_r);
}

// Pinned-messages list popout.
static void draw_pins(void)
{
    if (!s_pins_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 460, ch = 420;
    int cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Pinned Messages","Mensagens fixadas"));
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));

    int y = cy + 50;
    if (s_pins_loading && s_pins_count == 0) {
        ui_text(cx + 16, y, FS_SMALL, COL_TEXT_MUTED, TR("Loading pins...","Carregando fixadas..."));
    } else if (s_pins_count == 0) {
        ui_text(cx + 16, y, FS_SMALL, COL_TEXT_MUTED, TR("No pinned messages.","Sem mensagens fixadas."));
    } else {
        for (int i = s_pin_sel/4*4; i < s_pins_count && i<s_pin_sel/4*4+4 && y < cy + ch - 40; i++) {
            if(i==s_pin_sel)ui_rounded_rect(cx+9,y-2,cw-18,60,6,COL_SELECTED);
            message *m = &s_pins[i];
            char tm[12]; hhmm(m->timestamp, tm);
            ui_text_bold(cx + 16, y, FS_SMALL, COL_TEXT_BRIGHT, m->author);
            int aw = ui_text_bold_w(FS_SMALL, m->author);
            if (tm[0]) ui_text(cx + 16 + aw + 8, y + 2, FS_TINY, COL_TEXT_MUTED, tm);
            y += 18;
            const char *body = m->content[0] ? m->content
                             : (m->has_image ? TR("[image]","[imagem]")
                             : (m->has_file ? TR("[attachment]","[anexo]") : TR("[embed]","[incorporado]")));
            int hh = ui_richtext_height(FS_SMALL, body, cw - 32, 16);
            if (hh > 40) hh = 40;  // cap each preview
            ui_text_clip(cx+16,y,FS_SMALL,COL_TEXT,body,cw-32);
            y += hh + 6;
            ui_rect(cx + 16, y, cw - 32, 1, COL_DIVIDER);
            y += 8;
        }
    }
}

// Full-screen image viewer (tap an inline image).
static void draw_lightbox(void)
{
    if (!s_lightbox_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xE6));
    vita2d_texture *t = s_lightbox_url[0] ? imagecache_get_anim(s_lightbox_url, now_ms()) : NULL;
    if (t) {
        float tw = vita2d_texture_get_width(t), th = vita2d_texture_get_height(t);
        if (tw < 1) tw = 1; if (th < 1) th = 1;
        float maxw = SCREEN_W - 40, maxh = SCREEN_H - 60;
        float s = maxw / tw; if (th * s > maxh) s = maxh / th;  // fit within the screen
        if (s > 3.0f) s = 3.0f;s*=s_lightbox_zoom;
        int dw = (int)(tw * s), dh = (int)(th * s);
        vita2d_draw_texture_scale(t, (SCREEN_W - dw) / 2, (SCREEN_H - dh) / 2, s, s);
    } else {
        ui_text(SCREEN_W / 2 - 40, SCREEN_H / 2, FS_BODY, COL_TEXT_MUTED, TR("Loading...","Carregando..."));
    }
    ui_rect(0,SCREEN_H-44,SCREEN_W,44,COL_TOPBAR);ui_text(24,SCREEN_H-36,FS_BODY,COL_TEXT_BRIGHT,"-");char z[24];snprintf(z,sizeof z,"%.1fx",s_lightbox_zoom);ui_text(400,SCREEN_H-36,FS_BODY,COL_TEXT_BRIGHT,z);ui_text(600,SCREEN_H-36,FS_BODY,COL_TEXT_BRIGHT,"+");if(s_lightbox_aid[0])pi_draw(PI_ARROW_DOWN,735,SCREEN_H-22,28,COL_WHITE);ui_text(820,SCREEN_H-36,FS_BODY,COL_TEXT_BRIGHT,TR("Close","Fechar"));
}

// Message-search results modal. Tap a result to jump to it.
static void draw_search(void)
{
    if (!s_search_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 540, ch = 440, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);
    char hdr[100]; snprintf(hdr, sizeof(hdr), TR("Search: %.48s","Busca: %.48s"), s_search_q);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, hdr);
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
    // Scrollable content drawn offset by -s_search_scroll, then the header bar is
    // redrawn on top to mask rows scrolled under it. Offscreen rows are skipped.
    const int vis_top = cy + 44, vis_bot = cy + ch - 8;
    int y = cy + 50 - s_search_scroll;
    // USERS section (matched from loaded members + DMs).
    if (s_suser_n > 0) {
        if (y + 14 > vis_top && y < vis_bot)
            ui_text_bold(cx + 16, y, FS_TINY, COL_TEXT_MUTED, TR("USERS","USUÁRIOS"));
        y += 18;
        for (int i = 0; i < s_suser_n; i++) {
            int vis = (y + 30 > vis_top && y < vis_bot);
            s_suser_hit_y0[i] = vis ? y : -9999;
            s_suser_hit_y1[i] = vis ? y + 30 : -9999;
            if (vis) {
                if(i==s_search_sel)ui_rounded_rect(cx+10,y,cw-20,30,6,COL_SELECTED);
                char url[256] = "";
                if (s_susers[i].avatar[0] && s_susers[i].id[0])
                    snprintf(url, sizeof(url),
                        "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                        s_susers[i].id, s_susers[i].avatar);
                draw_avatar(cx + 28, y + 12, 12, url, s_susers[i].name, COL_BLURPLE);
                ui_text_bold(cx + 48, y + 6, FS_SMALL, COL_TEXT_BRIGHT, s_susers[i].name);
            }
            y += 32;
        }
        if (y + 2 > vis_top && y < vis_bot)
            ui_rect(cx + 16, y + 2, cw - 32, 1, COL_DIVIDER);
        y += 12;
    }
    // MESSAGES section.
    if (s_search_loading && s_search_n == 0) {
        if (y < vis_bot) ui_text(cx + 16, y, FS_SMALL, COL_TEXT_MUTED, TR("Searching messages...","Buscando mensagens..."));
    } else if (s_search_n == 0) {
        if (s_suser_n == 0 && y < vis_bot)
            ui_text(cx + 16, y, FS_SMALL, COL_TEXT_MUTED, TR("No results.","Sem resultados."));
    } else {
      if (y + 14 > vis_top && y < vis_bot)
          ui_text_bold(cx + 16, y, FS_TINY, COL_TEXT_MUTED, TR("MESSAGES","MENSAGENS"));
      y += 18;
      for (int i = 0; i < s_search_n; i++) {
        message *m = &s_search_res[i];
        int vis = (y + 44 > vis_top && y < vis_bot);
        s_search_hit_y0[i] = vis ? y : -9999;
        s_search_hit_y1[i] = vis ? y + 44 : -9999;
        if (vis) {
            if(s_suser_n+i==s_search_sel)ui_rounded_rect(cx+10,y,cw-20,44,6,COL_SELECTED);
            char chn[44];
            store_lock();
            channel *c2 = store_find_channel(m->channel_id);
            snprintf(chn, sizeof(chn), "#%s", c2 ? c2->name : "channel");
            store_unlock();
            ui_text_bold(cx + 16, y, FS_SMALL, COL_TEXT_BRIGHT, m->author);
            int aw = ui_text_bold_w(FS_SMALL, m->author);
            ui_text(cx + 16 + aw + 8, y + 2, FS_TINY, COL_TEXT_MUTED, chn);
            // Snippet: strip the mention sentinels (plain drawer can't render them).
            char snip[140]; int sj = 0;
            const char *src = m->content[0] ? m->content
                            : (m->has_image ? "[image]" : m->has_poll ? "[poll]" : "[attachment]");
            for (const char *p = src; *p && sj < (int)sizeof(snip) - 1; p++)
                if (*p != '\x01' && *p != '\x02' && *p != '\n') snip[sj++] = *p;
            snip[sj] = '\0';
            ui_text_clip(cx + 16, y + 18, FS_SMALL, COL_TEXT, snip, cw - 32);
            ui_rect(cx + 16, y + 40, cw - 32, 1, COL_DIVIDER);
        }
        y += 48;
      }
    }
    // Total content height -> max scroll. y ended at content bottom (in scrolled
    // coords); undo the offset to get absolute content height.
    int content_bot = y + s_search_scroll;
    int total = content_bot - (cy + 50);
    s_search_max = total - (vis_bot - (cy + 50));
    if (s_search_max < 0) s_search_max = 0;
    // Redraw the header bar so scrolled-up rows are masked behind it.
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, hdr);
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
}

// Threads list for a text channel (topbar "Threads" button).
static void draw_threads_modal(void)
{
    if (!s_thr_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 440, ch = 380, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Threads","Tópicos"));
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
    int y = cy + 50;
    if (s_thr_loading && s_thr_n == 0)
        ui_text(cx + 16, y, FS_SMALL, COL_TEXT_MUTED, TR("Loading threads...","Carregando tópicos..."));
    else if (s_thr_n == 0)
        ui_text(cx + 16, y, FS_SMALL, COL_TEXT_MUTED, TR("No active threads.","Sem tópicos ativos."));
    else {for(int i=0;i<MAX_THR;i++)s_thr_hit_y0[i]=s_thr_hit_y1[i]=-9999;for (int i = s_thr_sel/8*8; i < s_thr_n && i<s_thr_sel/8*8+8 && y < cy + ch - 30; i++) {
        s_thr_hit_y0[i] = y; s_thr_hit_y1[i] = y + 30;
        ui_rounded_rect(cx + 12, y, cw - 24, 28, 6, i==s_thr_sel?COL_SELECTED:COL_ELEVATED);
        ui_text_bold_clip(cx + 22, y + 6, FS_SMALL, COL_TEXT_BRIGHT, s_thr[i].name, cw - 40);
        y += 34;
    }}
}

// New-post form: title + tag chips + message + Post button. Records hit rects.
static void draw_newpost(void)
{
    if (!s_np_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 460, ch = 344, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    ui_rounded_rect(cx, cy, cw, 38, 12, COL_TOPBAR);
    ui_rect(cx, cy + 26, cw, 12, COL_TOPBAR);
    ui_text_bold(cx + 16, cy + 11, FS_BODY, COL_TEXT_BRIGHT, TR("New Post","Nova publicação"));
    ui_text(cx + cw - 78, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap out = cancel","Toque fora para cancelar"));

    int y = cy + 48;
    ui_text(cx + 16, y, FS_TINY, COL_TEXT_MUTED, TR("TITLE","TÍTULO")); y += 15;
    ui_rounded_rect(cx + 16, y, cw - 32, 28, 6, COL_ELEVATED);
    ui_text_clip(cx + 24, y + 6, FS_SMALL, s_np_title[0] ? COL_TEXT : COL_TEXT_MUTED,
                 s_np_title[0] ? s_np_title : TR("Tap to enter title","Toque para digitar título"), cw - 48);
    s_np_title_r[0]=cx+16; s_np_title_r[1]=y; s_np_title_r[2]=cw-32; s_np_title_r[3]=28;
    y += 38;

    for (int i = 0; i < MAX_FTAGS; i++) s_np_tag_r[i][2] = 0;
    if (s_np_ntags > 0) {
        ui_text(cx + 16, y, FS_TINY, COL_TEXT_MUTED,
                s_np_tag_required ? "TAG (required)" : "TAG"); y += 15;
        int tx = cx + 16, ty = y;
        for (int i = 0; i < s_np_ntags; i++) {
            int w = ui_text_w(FS_SMALL, s_np_tag_names[i]) + 16;
            if (tx + w > cx + cw - 16) { tx = cx + 16; ty += 26; }
            unsigned bg = (i == s_np_tagsel) ? COL_BLURPLE : COL_ELEVATED;
            ui_rounded_rect(tx, ty, w, 22, 8, bg);
            ui_text(tx + 8, ty + 3, FS_SMALL, (i == s_np_tagsel) ? COL_WHITE : COL_TEXT,
                    s_np_tag_names[i]);
            s_np_tag_r[i][0]=tx; s_np_tag_r[i][1]=ty; s_np_tag_r[i][2]=w; s_np_tag_r[i][3]=22;
            tx += w + 6;
        }
        y = ty + 32;
    }

    ui_text(cx + 16, y, FS_TINY, COL_TEXT_MUTED, TR("MESSAGE","MENSAGEM")); y += 15;
    ui_rounded_rect(cx + 16, y, cw - 32, 44, 6, COL_ELEVATED);
    ui_text_clip(cx + 24, y + 6, FS_SMALL, s_np_content[0] ? COL_TEXT : COL_TEXT_MUTED,
                 s_np_content[0] ? s_np_content : TR("Tap to enter message (optional)","Toque para escrever (opcional)"), cw - 48);
    s_np_content_r[0]=cx+16; s_np_content_r[1]=y; s_np_content_r[2]=cw-32; s_np_content_r[3]=44;

    if (s_forum_status[0])
        ui_text(cx + 16, cy + ch - 34, FS_SMALL, COL_RED, s_forum_status);
    int pw = ui_text_bold_w(FS_BODY, TR("Post","Publicar")) + 40, px = cx + cw - pw - 16, py = cy + ch - 40;
    ui_rounded_rect(px, py, pw, 30, 8, COL_BLURPLE);
    ui_text_bold(px + (pw - ui_text_bold_w(FS_BODY, TR("Post","Publicar"))) / 2, py + 7, FS_BODY, COL_WHITE, TR("Post","Publicar"));
    s_np_post_r[0]=px; s_np_post_r[1]=py; s_np_post_r[2]=pw; s_np_post_r[3]=30;
    int *focus[11]={s_np_title_r,s_np_content_r,s_np_post_r};for(int i=0;i<s_np_ntags&&i<8;i++)focus[3+i]=s_np_tag_r[i];modal_outline(7,focus,3+s_np_ntags);
}

// "Add a Server" modal: Create My Own / Join a Server (Discord's flow).
static void draw_addserver(void)
{
    if (!s_addserver_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw=580,ch=364,cx=(SCREEN_W-cw)/2,cy=(SCREEN_H-ch)/2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Add a Server","Adicionar servidor"));
    ui_text(cx + 16, cy + 34, FS_TINY, COL_TEXT_MUTED, TR("Create your own or join with an invite.","Crie um servidor ou entre por convite."));
    struct { const char *l; int *r; unsigned col; } opt[5] = {
        { "\xE2\x9C\xA6  Create My Own", s_as_create_r, COL_BLURPLE },
        { TR("Join a Server","Entrar em servidor"), s_as_join_r, COL_ELEVATED },
        { TR("Create / move server to folder","Criar pasta / mover servidor"),s_as_folder_r[0],COL_ELEVATED },
        { TR("Rename current folder","Renomear pasta atual"),s_as_folder_r[1],COL_ELEVATED },
        { TR("Remove server from folder","Retirar servidor da pasta"),s_as_folder_r[2],COL_ELEVATED },
    };
    for (int i = 0; i < 5; i++) {
        int bx = cx + 16, by = cy + 56 + i * 52, bw = cw - 32, bh = 44;
        ui_rounded_rect(bx, by, bw, bh, 8, opt[i].col);
        ui_text_bold_clip(bx+14,by+10,FS_BODY,COL_TEXT_BRIGHT,opt[i].l,bw-28);
        opt[i].r[0]=bx; opt[i].r[1]=by; opt[i].r[2]=bw; opt[i].r[3]=bh;
    }
    int *focus[]={s_as_create_r,s_as_join_r,s_as_folder_r[0],s_as_folder_r[1],s_as_folder_r[2]};modal_outline(1,focus,5);
}

// Mention picker: scrollable list of the loaded guild members.
static void draw_mention(void)
{
    if (!s_mention_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 420, ch = 430, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    const int vis_top = cy + 44, vis_bot = cy + ch - 8;
    int y = cy + 50 - s_mention_scroll;
    if (s_mention_n == 0)
        ui_text(cx + 16, cy + 50, FS_SMALL, COL_TEXT_MUTED, TR("No members loaded (open a server).","Nenhum membro carregado."));
    for (int i = 0; i < s_mention_n; i++) {
        int vis = (y + 32 > vis_top && y < vis_bot);
        s_mention_hit_y0[i] = vis ? y : -9999;
        s_mention_hit_y1[i] = vis ? y + 32 : -9999;
        if (vis) {
            if(i==s_picker_sel)ui_rounded_rect(cx+8,y,cw-16,32,6,COL_SELECTED);
            char url[256] = "";
            if (s_mention_av[i][0] && s_mention_id[i][0])
                snprintf(url, sizeof(url),
                    "https://cdn.discordapp.com/avatars/%s/%s.png?size=64",
                    s_mention_id[i], s_mention_av[i]);
            draw_avatar(cx + 28, y + 13, 12, url, s_mention_name[i], COL_BLURPLE);
            ui_text_bold(cx + 48, y + 6, FS_SMALL, COL_TEXT_BRIGHT, s_mention_name[i]);
        }
        y += 34;
    }
    int total = (y + s_mention_scroll) - (cy + 50);
    s_mention_max = total - (vis_bot - (cy + 50));
    if (s_mention_max < 0) s_mention_max = 0;
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Mention someone","Mencionar alguém"));
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
}

// Forward picker: scrollable list of DMs + current-guild channels.
static void draw_forward(void)
{
    if (!s_forward_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 440, ch = 430, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    const int vis_top = cy + 44, vis_bot = cy + ch - 8;
    int y = cy + 50 - s_fwd_scroll;
    if (s_fwd_n == 0)
        ui_text(cx + 16, cy + 50, FS_SMALL, COL_TEXT_MUTED, TR("No channels to forward to.","Sem canais para encaminhar."));
    for (int i = 0; i < s_fwd_n; i++) {
        int vis = (y + 28 > vis_top && y < vis_bot);
        s_fwd_hit_y0[i] = vis ? y : -9999;
        s_fwd_hit_y1[i] = vis ? y + 28 : -9999;
        if (vis) {
            if(i==s_picker_sel)ui_rounded_rect(cx+8,y,cw-16,28,6,COL_SELECTED);
            char label[96];
            snprintf(label, sizeof(label), "%s%s", s_fwd_is_dm[i] ? "@" : "#", s_fwd_name[i]);
            ui_text_clip(cx + 16, y + 4, FS_SMALL, COL_TEXT_BRIGHT, label, cw - 32);
        }
        y += 30;
    }
    int total = (y + s_fwd_scroll) - (cy + 50);
    s_fwd_max = total - (vis_bot - (cy + 50));
    if (s_fwd_max < 0) s_fwd_max = 0;
    // header mask
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Forward to...","Encaminhar para..."));
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
}

static void draw_attach_sheet(void)
{
    if (!s_attach_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 440, ch = 298, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Add attachment","Adicionar anexo"));
    const char *labels[ATTACH_COUNT]={TR("Photo library","Galeria de fotos"),TR("Camera","Câmera"),TR("Record audio","Gravar áudio"),TR("Create poll","Criar enquete"),TR("Video library","Galeria de vídeos")};
    for (int i = 0; i < ATTACH_COUNT; i++) {
        int bx = cx + 16, by = cy + 44 + i * 48, bw = cw - 32, bh = 40;
        ui_rounded_rect(bx, by, bw, bh, 8, i==s_attach_sel?COL_SELECTED:COL_ELEVATED);
        ui_text(bx + 14, by + 11, FS_BODY, COL_TEXT_BRIGHT, labels[i]);
        s_attach_r[i][0] = bx; s_attach_r[i][1] = by; s_attach_r[i][2] = bw; s_attach_r[i][3] = bh;
    }
}

static const char *status_label(int st)
{
    return st == 1 ? TR("Online","Online") : st == 2 ? TR("Idle","Ausente") : st == 3 ? TR("Do Not Disturb","Não perturbe") : TR("Offline","Offline");
}
// Friends list modal (Home header "Friends"): incoming requests show Accept/Deny,
// outgoing show Cancel, friends show Remove and open the DM/profile on a row tap.
static void draw_friends(void)
{
    if(!s_friends_open)return;
    if(s_group_mode){group_draw();return;}
    ui_rect(0,0,SCREEN_W,SCREEN_H,COL_CHAT);
    ui_rect(0,0,SCREEN_W,54,COL_TOPBAR);
    char hdr[80];int count=__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE)?0:s_friends_n;snprintf(hdr,sizeof hdr,TR("Friends - %d","Amigos - %d"),count);
    ui_text_bold_clip(24,12,FS_TITLE,COL_TEXT_BRIGHT,s_friend_tab?TR("Add friend","Adicionar amigo"):hdr,630);
    ui_rounded_rect(684,7,206,40,9,s_friend_tab?COL_ELEVATED:COL_GREEN);
    pi_draw(s_friend_tab?PI_CARET_LEFT:PI_PLUS,704,27,25,COL_WHITE);
    ui_text_clip(726,15,FS_SMALL,COL_WHITE,s_friend_tab?TR("Friends","Meus amigos"):TR("Add friend","Adicionar amigo"),157);
    pi_draw(PI_X,930,27,28,COL_TEXT_BRIGHT);
    if(!s_friend_tab){ui_rounded_rect(490,7,185,40,9,COL_BLURPLE);ui_text_bold_clip(503,15,FS_SMALL,COL_WHITE,TR("New group","Novo grupo"),160);}
    if(s_friend_tab){
        ui_text_bold(24,70,FS_HEADER,COL_TEXT_BRIGHT,TR("Find people","Encontrar pessoas"));
        ui_text_wrapped(24,103,FS_SMALL,COL_TEXT_MUTED,TR("Send by exact @username or find people already seen in chats and servers.","Envie pelo @username exato ou busque pessoas já vistas em conversas e servidores."),912,FS_SMALL+5);
        ui_rounded_rect(24,140,628,54,10,COL_ELEVATED);
        pi_draw(PI_MAGNIFYING_GLASS,50,167,24,COL_TEXT_MUTED);
        ui_text_clip(78,154,FS_BODY,COL_TEXT_BRIGHT,s_friend_add_name[0]?s_friend_add_name:TR("Name or @username","Nome ou @username"),552);
        int loading=__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE);
        ui_rounded_rect(666,140,270,54,10,loading?COL_ELEVATED:COL_BLURPLE);
        ui_text_bold_clip(680,155,FS_SMALL,COL_WHITE,loading?TR("Please wait...","Aguarde..."):TR("Send by @username","Enviar pelo @username"),242);
        if(__atomic_load_n(&s_friend_result_ready,__ATOMIC_ACQUIRE)){
            int code=__atomic_load_n(&s_friend_result,__ATOMIC_RELAXED);
            if(code>=200&&code<300)ui_text(24,204,FS_SMALL,COL_GREEN,TR("Friend request sent!","Pedido de amizade enviado!"));
            else{char err[120];snprintf(err,sizeof err,TR("Request failed (HTTP %d). Check username and privacy settings.","Pedido não enviado (HTTP %d). Confira o @username e a privacidade."),code);ui_text_clip(24,204,FS_SMALL,COL_RED,err,912);}
        }
        ui_text_bold(24,249,FS_SMALL,COL_TEXT_MUTED,TR("KNOWN PEOPLE (LOCAL RESULTS)","PESSOAS CONHECIDAS (RESULTADOS LOCAIS)"));
        memset(s_known_hit,0,sizeof s_known_hit);
        if(!loading){
            int shown=0;
            for(int i=s_known_scroll;i<s_known_n&&shown<6;i++){
                int already=0;for(int j=0;j<s_friends_n;j++)if(!strcmp(s_friends[j].id,s_known[i].id)){already=1;break;}if(already)continue;
                int x=24+(shown%2)*466,y=280+(shown/2)*68;shown++;
                ui_rounded_rect(x,y,446,60,8,COL_ELEVATED);
                char url[256]="";if(s_known[i].avatar[0])snprintf(url,sizeof url,"https://cdn.discordapp.com/avatars/%s/%s.png?size=64",s_known[i].id,s_known[i].avatar);
                draw_avatar(x+30,y+30,20,url,s_known[i].name,COL_BLURPLE);
                ui_text_bold_clip(x+58,y+17,FS_BODY,COL_TEXT_BRIGHT,s_known[i].name,326);
                ui_rounded_rect(x+392,y+8,46,44,9,COL_GREEN);pi_draw(PI_PLUS,x+415,y+30,24,COL_WHITE);
                s_known_hit[i][0]=x+392;s_known_hit[i][1]=y+8;s_known_hit[i][2]=46;s_known_hit[i][3]=44;
            }
            if(!shown)ui_text_clip(24,288,FS_SMALL,COL_TEXT_MUTED,TR("No local matches. You can still send by exact username.","Sem resultados locais. Você ainda pode enviar pelo @username exato."),912);
        }
        ui_text_clip(24,514,FS_TINY,COL_TEXT_MUTED,TR("Square: type   X: send by username   Circle: back","Quadrado: digitar   X: enviar pelo @username   Círculo: voltar"),912);
        return;
    }
    const int top=FRIEND_LIST_TOP,bot=FRIEND_LIST_BOT,w=452;
    int loading=__atomic_load_n(&s_friends_loading,__ATOMIC_ACQUIRE);
    for(int i=0;i<FRIEND_PAGE_MAX;i++){s_friends_hit_y0[i]=s_friends_hit_y1[i]=-9999;s_fbtn_a[i][2]=s_fbtn_b[i][2]=0;}
    int matched=0;
    // Do not consume the array while a REST worker can replace it.
    if(!loading){
        const char *q=s_friend_query[0]=='@'?s_friend_query+1:s_friend_query;
        store_lock();for(int i=0;i<s_friends_n;i++)if(friend_match(&s_friends[i],q))matched++;store_unlock();
        s_friends_max=(((matched+1)/2)-(bot-top)/FRIEND_ROW_H)*FRIEND_ROW_H;if(s_friends_max<0)s_friends_max=0;
        if(s_friends_scroll>s_friends_max)s_friends_scroll=s_friends_max;
        int n=0,scroll=(s_friends_scroll/FRIEND_ROW_H)*FRIEND_ROW_H;
        for(int i=0;i<s_friends_n;i++){
            discord_relationship *f=&s_friends[i];
            store_lock();int match=friend_match(f,q);store_unlock();if(!match)continue;
            int x=20+(n%2)*468,y=top+(n/2)*FRIEND_ROW_H-scroll;n++;
            // Only complete rows accept taps or draw, avoiding header/footer overlap.
            if(y<top||y+FRIEND_ROW_H>bot)continue;
            ui_rounded_rect(x,y,w,FRIEND_ROW_H-5,9,COL_ELEVATED);
            char url[256]="";
            if(f->avatar[0])snprintf(url,sizeof url,"https://cdn.discordapp.com/avatars/%s/%s.png?size=64",f->id,f->avatar);
            bool partial=false;store_lock();int st=store_member_status(f->id),count=store_friend_badge(f->id,&partial);store_unlock();
            draw_avatar(x+30,y+26,20,url,f->name,COL_BLURPLE);
            draw_status_dot(x+44,y+41,st,COL_ELEVATED);
            draw_unread_badge(x+45,y+11,count,partial,COL_ELEVATED);
            int reserve=f->type==3?100:56;
            ui_text_bold_clip(x+58,y+3,FS_SMALL,COL_TEXT_BRIGHT,f->name,w-58-reserve-10);
            const char *status=f->type==3?TR("Incoming request","Pedido recebido"):f->type==4?TR("Request sent","Pedido enviado"):status_label(st);
            char sub[180];if(f->username[0])snprintf(sub,sizeof sub,"@%s  ·  %s",f->username,status);else snprintf(sub,sizeof sub,"%s",status);
            ui_text_clip(x+58,y+27,FS_TINY,COL_TEXT_MUTED,sub,w-58-reserve-10);
            int bx=x+w-46,by=y+8,bs=36;
            ui_rounded_rect(bx,by,bs,bs,8,f->type==3?COL_GREEN:COL_CHAT);
            if(f->type==3)ui_text_bold(bx+8,by+6,FS_SMALL,COL_WHITE,"\xE2\x9C\x93");
            else pi_draw(PI_X,bx+18,by+18,23,COL_TEXT_MUTED);
            s_fbtn_a[i][0]=bx;s_fbtn_a[i][1]=by;s_fbtn_a[i][2]=bs;s_fbtn_a[i][3]=bs;
            if(f->type==3){int dx=bx-44;ui_rounded_rect(dx,by,bs,bs,8,COL_CHAT);pi_draw(PI_X,dx+18,by+18,23,COL_TEXT_MUTED);s_fbtn_b[i][0]=dx;s_fbtn_b[i][1]=by;s_fbtn_b[i][2]=bs;s_fbtn_b[i][3]=bs;}
            s_friend_hit_x0[i]=x;s_friend_hit_x1[i]=x+w;s_friends_hit_y0[i]=y;s_friends_hit_y1[i]=y+FRIEND_ROW_H-5;
        }
    }
    if(loading)ui_text(24,174,FS_BODY,COL_TEXT_MUTED,TR("Loading friends...","Carregando amigos..."));
    else if(__atomic_load_n(&s_friend_load_error,__ATOMIC_ACQUIRE)&&!matched)ui_text_clip(24,174,FS_SMALL,COL_RED,TR("Could not load. Tap refresh.","Não foi possível carregar. Toque em atualizar."),912);
    else if(!matched)ui_text(24,174,FS_BODY,COL_TEXT_MUTED,TR("No matching friends.","Nenhum amigo encontrado."));
    const char *filters[]={TR("All","Todos"),TR("Online","Online"),TR("Friends","Amigos"),TR("Pending","Pendentes")};
    for(int j=0;j<4;j++){int x=20+j*200;ui_rounded_rect(x,58,190,40,8,s_friend_filter==j?COL_BLURPLE:COL_ELEVATED);int tw=ui_text_bold_w(FS_SMALL,filters[j]);ui_text_bold(x+(190-tw)/2,68,FS_SMALL,s_friend_filter==j?COL_WHITE:COL_TEXT_BRIGHT,filters[j]);}
    ui_rounded_rect(850,58,90,40,8,COL_ELEVATED);ui_text_bold_clip(860,68,FS_SMALL,COL_TEXT_BRIGHT,TR("Refresh","Atualizar"),74);
    ui_rounded_rect(20,102,920,44,9,COL_ELEVATED);
    pi_draw(PI_MAGNIFYING_GLASS,44,124,24,COL_TEXT_MUTED);
    ui_text_clip(68,112,FS_BODY,COL_TEXT_BRIGHT,s_friend_query[0]?s_friend_query:TR("Search friends by name or username","Buscar amigos por nome ou @username"),800);
    pi_draw(PI_X,912,124,22,COL_TEXT_MUTED);
    ui_rect(0,506,SCREEN_W,38,COL_TOPBAR);
    ui_text_clip(24,514,FS_TINY,COL_TEXT_MUTED,TR("Square: search | Triangle: add | START: group | Circle: close","Quadrado: buscar | Triângulo: adicionar | START: grupo | Círculo: fechar"),912);
}

// Transient toast centered near the bottom of the message pane.
static void draw_toast(void)
{
    if (!s_toast[0] || now_ms() >= s_toast_until) return;
    int pad = 12, maxw = 460;
    int tw = ui_wrap_height(FS_SMALL, s_toast, maxw, 18);  // height
    int bw = maxw + pad * 2, bh = tw + pad * 2;
    int bx = g_msg_x + (SCREEN_W - g_msg_x - bw) / 2, by = SCREEN_H - 60 - bh;
    ui_rounded_rect(bx, by, bw, bh, 8, COL_SIDEBAR);
    ui_rect(bx, by, 3, bh, COL_BLURPLE);
    ui_text_wrapped(bx + pad, by + pad, FS_SMALL, COL_TEXT_BRIGHT, s_toast, maxw, 18);
}

// Lay out (and optionally draw) a guild's role chips (colored dot + name) inside
// width `w`; returns the height consumed. Shows up to 18 roles.
static int srv_role_chips(int x0, int y0, int w, const guild *g, bool draw)
{
    if (!g || g->role_count == 0) return 0;
    int rx = x0, y = y0, rowh = 20, shown = 0;
    for (int i = 0; i < g->role_count && shown < 18; i++) {
        const char *rn = store_role_name(g->role_ids[i]);
        if (!rn || !rn[0]) continue;
        int cwd = ui_text_w(FS_TINY, rn) + 22; if (cwd > w) cwd = w;
        if (rx + cwd > x0 + w) { rx = x0; y += rowh + 4; }
        if (draw) {
            unsigned dot = store_role_color(g->role_ids[i]); if (!dot) dot = COL_TEXT_MUTED;
            ui_rounded_rect(rx, y, cwd, rowh, 9, COL_ELEVATED);
            vita2d_draw_fill_circle(rx + 9, y + rowh / 2, 3, dot);
            ui_text_clip(rx + 16, y + 3, FS_TINY, COL_TEXT, rn, cwd - 20);
        }
        rx += cwd + 6; shown++;
    }
    return shown ? (y - y0) + rowh : 0;
}

static void draw_serverinfo(void)
{
    if (!s_srvinfo_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));  // dim backdrop
    guild *g = store_find_guild(s_srvinfo_gid);
    int cw = 420, cx = (SCREEN_W - cw) / 2, bh = 116, descw = cw - 32;
    int dh = (g && g->description[0]) ? ui_wrap_height(FS_SMALL, g->description, descw, 18) : 0;
    int rh = g ? srv_role_chips(0, 0, descw, g, false) : 0;
    int ch = bh + 84 + (dh > 0 ? dh + 12 : 0) + (rh > 0 ? rh + 20 : 0) + 52;
    int cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_ELEVATED);
    if (!g) { ui_text(cx + 16, cy + 16, FS_SMALL, COL_TEXT_MUTED, TR("Server unavailable","Servidor indisponível")); return; }

    draw_profile_banner(cx, cy, cw, bh, g->id, g->banner, COL_BLURPLE);
    char iurl[256] = "";
    if (g->icon[0])
        snprintf(iurl, sizeof(iurl),
                 "https://cdn.discordapp.com/icons/%s/%s.png?size=128", g->id, g->icon);
    draw_guild_icon(cx + 46, cy + bh, 28, iurl, g->name, COL_BLURPLE);

    int ty = cy + bh + 14;
    ui_text_bold_clip(cx + 88, ty, FS_HEADER, COL_TEXT_BRIGHT, g->name, cw - 88 - 16);
    ty += 24;
    if (g->member_count > 0) {
        char meta[64]; snprintf(meta, sizeof(meta), "\xE2\x97\x8B %d Members", g->member_count);
        ui_text(cx + 88, ty, FS_TINY, COL_TEXT_MUTED, meta);
    }
    if (g->premium_tier > 0) {
        char bp[40]; snprintf(bp, sizeof(bp), "Boost Lv %d  \xC2\xB7  %d boosts",
                              g->premium_tier, g->premium_subscription_count);
        ui_rounded_rect(cx + 88, ty + 18, 150, 16, 4, 0xFFFA73FFu);
        ui_text(cx + 94, ty + 19, FS_TINY, COL_WHITE, bp);
        ty += 22;
    }
    ty += 24;
    if (dh > 0) { ui_text_wrapped(cx + 16, ty, FS_SMALL, COL_TEXT_MUTED, g->description, descw, 18);
                  ty += dh + 10; }
    if (rh > 0) {
        ui_text_bold(cx + 16, ty, FS_TINY, COL_TEXT_MUTED, TR("ROLES","CARGOS")); ty += 16;
        srv_role_chips(cx + 16, ty, descw, g, true);
    }
    ui_text(cx + cw - 84, cy + 12, FS_TINY, COL_WHITE, TR("tap to close","Fechar"));

    // Action buttons. Invite is gated on the Create Invite permission (only shown
    // if our role allows it); Mark Read / Mute / Leave are personal actions.
    s_srvbtn_invite[2] = s_srvbtn_read[2] = s_srvbtn_mute[2] = s_srvbtn_leave[2] = 0;
    struct { int *r; const char *l; unsigned col; int show; } btn[4] = {
        { s_srvbtn_invite, TR("Invite","Convidar"),    COL_BLURPLE,  (g->my_perms & PERM_CREATE_INVITE) != 0 },
        { s_srvbtn_read,   TR("Mark Read","Marcar lido"), COL_ELEVATED, 1 },
        { s_srvbtn_mute,   TR("Mute","Mudo"),      COL_ELEVATED, 1 },
        { s_srvbtn_leave,  s_srv_confirm_leave ? TR("Confirm?","Confirmar?") : TR("Leave","Sair"), COL_RED, 1 },
    };
    int nvis = 0; for (int i = 0; i < 4; i++) if (btn[i].show) nvis++;
    int brow = cy + ch - 40, gap = 8;
    int bw = (cw - 32 - gap * (nvis - 1)) / (nvis > 0 ? nvis : 1), bh2 = 28, k = 0;
    for (int i = 0; i < 4; i++) {
        if (!btn[i].show) continue;
        int bx = cx + 16 + k++ * (bw + gap);
        ui_rounded_rect(bx, brow, bw, bh2, 6, btn[i].col);
        int lx = bx + (bw - (int)strlen(btn[i].l) * 6) / 2; if (lx < bx + 4) lx = bx + 4;
        ui_text(lx, brow + 7, FS_TINY, COL_WHITE, btn[i].l);
        btn[i].r[0] = bx; btn[i].r[1] = brow; btn[i].r[2] = bw; btn[i].r[3] = bh2;
    }
    int *focus[]={s_srvbtn_invite,s_srvbtn_read,s_srvbtn_mute,s_srvbtn_leave};modal_outline(6,focus,4);
}

// Role picker: assign/remove the profile member's roles (Manage Roles).
static void draw_rolepick(void)
{
    if (!s_rolepick_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB0));
    int cw = 360, ch = 380, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - ch) / 2;
    ui_rounded_rect(cx, cy, cw, ch, 12, COL_SIDEBAR);
    guild *g = store_find_guild(s_rp_gid);
    int vis_top = cy + 44, vis_bot = cy + ch - 8;
    int y = cy + 48 - s_rolepick_scroll;
    s_n_rp_hit = 0;
    if (g) for (int i = 0; i < g->role_count; i++) {
        const char *rn = store_role_name(g->role_ids[i]);
        if (!rn || !rn[0]) continue;
        if (y + 26 > vis_top && y < vis_bot) {
            int has = prof_has_role(g->role_ids[i]);
            unsigned dot = store_role_color(g->role_ids[i]); if (!dot) dot = COL_TEXT_MUTED;
            vita2d_draw_fill_circle(cx + 24, y + 13, 4, dot);
            ui_text_clip(cx + 40, y + 6, FS_SMALL, COL_TEXT, rn, cw - 40 - 46);
            ui_rounded_rect(cx + cw - 38, y + 3, 20, 20, 5, has ? COL_GREEN : COL_ELEVATED);
            if (has) ui_text(cx + cw - 34, y + 3, FS_TINY, COL_WHITE, "\xE2\x9C\x93");
            if (s_n_rp_hit < 64) { s_rp_hit[s_n_rp_hit].y0 = y; s_rp_hit[s_n_rp_hit].y1 = y + 26;
                snprintf(s_rp_hit[s_n_rp_hit].rid, 24, "%s", g->role_ids[i]);
                s_rp_hit[s_n_rp_hit].has = has; s_n_rp_hit++; }
        }
        y += 28;
    }
    ui_rect(cx, cy, cw, 40, COL_TOPBAR);  // header on top masks scroll
    ui_text_bold(cx + 16, cy + 12, FS_BODY, COL_TEXT_BRIGHT, TR("Manage Roles","Gerenciar cargos"));
    ui_text(cx + cw - 74, cy + 14, FS_TINY, COL_TEXT_MUTED, TR("tap to close","Fechar"));
}

// Generic confirmation modal (Keep / destructive action).
static void draw_confirm(void)
{
    if (!s_confirm_open) return;
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xC0));
    int cw = 360, chh = 150, cx = (SCREEN_W - cw) / 2, cy = (SCREEN_H - chh) / 2;
    ui_rounded_rect(cx, cy, cw, chh, 12, COL_ELEVATED);
    ui_text_wrapped(cx + 20, cy + 22, FS_SMALL, COL_TEXT_BRIGHT, s_confirm_msg, cw - 40, 20);
    int bw = 150, bh = 34, by = cy + chh - 48;
    int bxl = cx + 20, bxr = cx + cw - 20 - bw;
    ui_rounded_rect(bxl, by, bw, bh, 6, COL_SIDEBAR);
    ui_text(bxl + bw / 2 - 18, by + 9, FS_SMALL, COL_TEXT_BRIGHT, TR("Keep","Manter"));
    ui_rounded_rect(bxr, by, bw, bh, 6, COL_RED);
    ui_text(bxr + bw / 2 - ui_text_w(FS_SMALL, s_confirm_yes) / 2, by + 9, FS_SMALL, COL_WHITE, s_confirm_yes);
    s_confirm_no_r[0]=bxl;  s_confirm_no_r[1]=by;  s_confirm_no_r[2]=bw;  s_confirm_no_r[3]=bh;
    s_confirm_yes_r[0]=bxr; s_confirm_yes_r[1]=by; s_confirm_yes_r[2]=bw; s_confirm_yes_r[3]=bh;
    int *focus[]={s_confirm_no_r,s_confirm_yes_r};modal_outline(3,focus,2);
}

// Live message box shown while the inline (libime) keyboard is up. The box and
// wrapping live in inlinekbd_draw; here we only decide the header.
static void draw_inline_composer(void)
{
    if (!s_compose_active) return;

    char hdr[160];
    if (s_compose_reply[0]) {
        snprintf(hdr, sizeof(hdr), TR("Replying","Respondendo"));
    } else if (s_have_open) {
        bool dm = (s_open_ch.type == CH_DM || s_open_ch.type == CH_GROUP_DM);
        snprintf(hdr, sizeof(hdr), TR("Message %s%s","Mensagem para %s%s"), dm ? "" : "#", s_open_ch.name);
    } else {
        snprintf(hdr, sizeof(hdr), TR("Message","Mensagem"));
    }
    inlinekbd_draw(hdr);
}

// Personal notes are explicitly local, per account, and saved only on confirmation.
static void open_personal_note(void){
    char uid[24],path[128],legacy[128],note[1024]={0},next[1024]={0};
    unsigned char key[32],*buf=NULL;size_t n=0;
    store_lock();snprintf(uid,sizeof uid,"%s",store_me_id());store_unlock();
    if(!tokenstore_account_key(uid,"personal-notes",key)){
        set_toast(TR("Unlock vault to use local notes","Abra o cofre para usar notas locais"));return;
    }
    snprintf(path,sizeof path,"ux0:data/discord/account/notes/%s.vdp",uid);
    snprintf(legacy,sizeof legacy,"ux0:data/discord/account/notes/%s.txt",uid);
    int rc=privatefile_read(path,key,sizeof note-1,&buf,&n);
    if(rc<0){set_toast(TR("Encrypted note unreadable","Nota criptografada ilegível"));goto done;}
    if(rc==1){memcpy(note,buf,n);mbedtls_platform_zeroize(buf,n+1);free(buf);buf=NULL;}
    else {
        SceUID fd=sceIoOpen(legacy,SCE_O_RDONLY,0);
        if(fd>=0){
            int r=sceIoRead(fd,note,sizeof note-1);unsigned char extra;
            bool ok=r>=0&&sceIoRead(fd,&extra,1)==0;sceIoClose(fd);
            if(!ok){set_toast(TR("Legacy note could not be read","Nota antiga não pôde ser lida"));goto done;}
            note[r]=0;
        }
    }
    if(!ime_get_text(TR("Personal notes (encrypted)","Notas pessoais (criptografadas)"),note,next,sizeof next))goto done;
    bool ok=privatefile_write(path,key,(const unsigned char*)next,strlen(next));
    if(ok)ok=privatefile_read(path,key,sizeof next-1,&buf,&n)==1&&n==strlen(next)&&!memcmp(buf,next,n);
    if(ok){sceIoRemove(legacy);sceIoSync("ux0:",0);}
    set_toast(ok?TR("Encrypted note saved","Nota criptografada salva"):TR("Could not save note","Não foi possível salvar a nota"));
done:
    if(buf){mbedtls_platform_zeroize(buf,n+1);free(buf);}
    mbedtls_platform_zeroize(key,sizeof key);mbedtls_platform_zeroize(note,sizeof note);mbedtls_platform_zeroize(next,sizeof next);
}
static int discover_worker(SceSize sz,void *arg){
    (void)sz;(void)arg;static discord_discovery_guild rows[DISC_MAX];
    int n=discord_discover(s_discover_query,rows,DISC_MAX,s_token,s_cacert);
    if(n>=0){memcpy(s_discover,rows,n*sizeof *rows);s_discover_n=n;s_discover_http=200;}
    else{s_discover_n=0;s_discover_http=-1;}
    __atomic_store_n(&s_discover_busy,0,__ATOMIC_RELEASE);return sceKernelExitDeleteThread(0);
}
static void discover_start(const char *query){
    s_discover_open=true;s_discover_scroll=0;s_discover_sel=-1;
    if(__atomic_load_n(&s_discover_busy,__ATOMIC_ACQUIRE))return;
    snprintf(s_discover_query,sizeof s_discover_query,"%s",query?query:"");
    s_discover_n=0;s_discover_http=0;
    __atomic_store_n(&s_discover_busy,1,__ATOMIC_RELEASE);
    SceUID th=sceKernelCreateThread("cl_discover",discover_worker,0x60,0x80000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(th<0||sceKernelStartThread(th,0,NULL)<0){if(th>=0)sceKernelDeleteThread(th);s_discover_http=-1;__atomic_store_n(&s_discover_busy,0,__ATOMIC_RELEASE);}
}
static void discover_touch(int x,int y,int dy,bool tap){
    if(!tap){s_discover_scroll-=dy;if(s_discover_scroll<0)s_discover_scroll=0;return;}
    if(y<44){if(x<58){s_discover_open=false;return;}if(x>SCREEN_W-230){char q[100];if(!s_discover_busy&&ime_get_text(TR("Find communities","Buscar comunidades"),s_discover_query,q,sizeof q))discover_start(q);return;}}
    if(x<194){if(y>=65&&y<111)discover_start("");else if(y>=111&&y<158) {s_addserver_open=1;}return;}
    if(s_discover_busy)return;
    if(y>=44&&y<84&&x>=204&&x<204+6*83){
        const char *q[]={"","gaming","music","entertainment","technology","education"};int i=(x-204)/83;if(i>=0&&i<6)discover_start(q[i]);return;
    }
    int col=(x-204)/248,row=(y-286+s_discover_scroll)/204;
    if(x>=204&&y>=84&&y-286+s_discover_scroll>=0&&col>=0&&col<3&&row>=0){
        int i=row*3+col;
        if(i<s_discover_n&&(x-204)%248<238&&(y-286+s_discover_scroll)%204<194){
            if(s_discover[i].invite[0]){
                if(s_discover_sel!=i){s_discover_sel=i;set_toast(TR("Tap again to join","Toque novamente para entrar"));return;}
                snprintf(s_join_code,sizeof s_join_code,"%s",s_discover[i].invite);
                SceUID th=sceKernelCreateThread("cl_join",join_worker,0x60,0x40000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
                if(th>=0&&sceKernelStartThread(th,0,NULL)>=0){s_discover_open=false;s_discover_sel=-1;}else if(th>=0)sceKernelDeleteThread(th);
            }else set_toast(TR("No public invite available","Sem convite público disponível"));
        }
    }
}
static void discover_draw(void){
    ui_rect(0,0,SCREEN_W,SCREEN_H,COL_CHAT);
    ui_rect(0,0,194,SCREEN_H,COL_SIDEBAR);
    pi_draw(PI_CARET_LEFT,25,25,28,COL_TEXT_BRIGHT);
    ui_text_bold(42,14,FS_TITLE,COL_TEXT_BRIGHT,TR("Discover","Descubra"));
    ui_rounded_rect(8,65,178,42,8,COL_SELECTED);ui_text_bold(20,78,FS_BODY,COL_TEXT_BRIGHT,TR("Servers","Servidores"));
    ui_text(20,124,FS_BODY,COL_TEXT_MUTED,TR("Join by invite","Entrar por convite"));
    int busy=__atomic_load_n(&s_discover_busy,__ATOMIC_ACQUIRE);
    int max=((busy?0:s_discover_n+2)/3)*204+286-SCREEN_H+12;if(max<0)max=0;if(s_discover_scroll>max)s_discover_scroll=max;if(s_discover_scroll<0)s_discover_scroll=0;
    int hy=84-s_discover_scroll;
    if(hy+150>84){
        for(int i=0;i<40;i++){int r=35-i/2,g=60-i,b=120-i*2;ui_rect(194+i*20,hy,20,150,RGBA8(r,g,b,255));}
        ui_text_bold_clip(216,hy+30,28,COL_WHITE,TR("FIND YOUR COMMUNITY","ENCONTRE SUA COMUNIDADE"),SCREEN_W-236);
        ui_text_clip(216,hy+76,FS_BODY,COL_WHITE,TR("Find a place to play, learn and meet people.","Encontre um lugar para jogar, aprender e conhecer pessoas."),SCREEN_W-236);
        ui_text_bold(210,hy+168,FS_HEADER,COL_TEXT_BRIGHT,s_discover_query[0]?TR("Search results","Resultados da busca"):TR("Featured servers","Servidores em destaque"));
    }
    if(!busy)for(int i=0;i<s_discover_n;i++){
        discord_discovery_guild *g=&s_discover[i];int x=204+(i%3)*248,y=286+(i/3)*204-s_discover_scroll,w=238;
        if(y+194<84||y>SCREEN_H)continue;
        ui_rounded_rect(x,y,w,194,9,i==s_discover_sel?COL_SELECTED:COL_ELEVATED);
        if(g->splash[0]){char url[256];snprintf(url,sizeof url,"https://cdn.discordapp.com/discovery-splashes/%s/%s.png?size=256",g->id,g->splash);
            vita2d_texture *t=imagecache_get_anim(url,now_ms());if(t){float tw=vita2d_texture_get_width(t),th=vita2d_texture_get_height(t);if(tw>0&&th>0){float sc=(float)w/tw;float sh=86/sc;if(sh>th)sh=th;vita2d_draw_texture_part_scale(t,x,y,0,0,tw,sh,sc,sc);}}}
        char icon[256]="";if(g->icon[0])snprintf(icon,sizeof icon,"https://cdn.discordapp.com/icons/%s/%s.png?size=64",g->id,g->icon);draw_guild_icon(x+27,y+82,19,icon,g->name,COL_BLURPLE);
        ui_text_bold_clip(x+12,y+107,FS_BODY,COL_TEXT_BRIGHT,g->name,w-24);ui_text_clip(x+12,y+133,FS_SMALL,COL_TEXT_MUTED,g->description,w-24);
        char counts[96];snprintf(counts,sizeof counts,"%d online  /  %d %s",g->online,g->members,TR("members","membros"));ui_text_clip(x+12,y+169,FS_TINY,COL_GREEN,counts,w-24);
    }
    if(busy||s_discover_http<0||(!s_discover_n&&s_discover_http==200))ui_text_wrapped(210,286,FS_BODY,COL_TEXT_MUTED,busy?TR("Loading communities...","Carregando comunidades..."):s_discover_http<0?TR("Discovery unavailable. Tap Servers to retry.","Descubra indisponível. Toque em Servidores para tentar novamente."):TR("No results.","Sem resultados."),SCREEN_W-230,23);
    ui_rect(194,0,SCREEN_W-194,84,COL_TOPBAR);
    ui_text_bold(209,14,FS_BODY,COL_TEXT_BRIGHT,TR("Discover","Descubra"));
    ui_rounded_rect(SCREEN_W-230,7,218,30,8,COL_ELEVATED);
    ui_text_clip(SCREEN_W-218,14,FS_SMALL,COL_TEXT_MUTED,s_discover_query[0]?s_discover_query:TR("Search communities","Buscar comunidades"),196);
    const char *tabs[]={TR("Home","Início"),"Gamer",TR("Music","Música"),TR("Fun","Lazer"),"Tech",TR("Study","Estudo")};
    for(int i=0;i<6;i++)ui_text_clip(204+i*83,54,FS_SMALL,COL_TEXT_BRIGHT,tabs[i],80);
    ui_rect(194,83,SCREEN_W-194,1,COL_DIVIDER);
}

typedef struct {char id[24], token[128], ca[256];} call_identity_job;
static volatile int s_call_identity_busy;
static char s_call_identity_recent[32][24];
static unsigned s_call_identity_at[32],s_call_identity_slot;
static int call_identity_worker(SceSize sz,void *arg){
    if(sz==sizeof(call_identity_job)&&arg){
        call_identity_job job;memcpy(&job,arg,sizeof job);
        discord_get_user_profile(job.id,"",job.token,job.ca,NULL,0,NULL,NULL);
        volatile char *wipe=job.token;for(unsigned i=0;i<sizeof job.token;i++)wipe[i]=0;
    }
    __atomic_store_n(&s_call_identity_busy,0,__ATOMIC_RELEASE);
    return sceKernelExitDeleteThread(0);
}
static void call_identity_request(const char *id){
    if(!id||!*id||!s_token[0]||__atomic_load_n(&s_call_identity_busy,__ATOMIC_ACQUIRE))return;
    unsigned now=(unsigned)now_ms();
    for(int i=0;i<32;i++)if(!strcmp(s_call_identity_recent[i],id)&&now-s_call_identity_at[i]<60000)return;
    call_identity_job job;snprintf(job.id,sizeof job.id,"%s",id);snprintf(job.token,sizeof job.token,"%s",s_token);snprintf(job.ca,sizeof job.ca,"%s",s_cacert);
    SceUID th=sceKernelCreateThread("cl_call_user",call_identity_worker,0x50,0x100000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(th<0)return;
    __atomic_store_n(&s_call_identity_busy,1,__ATOMIC_RELEASE);
    if(sceKernelStartThread(th,sizeof job,&job)<0){sceKernelDeleteThread(th);__atomic_store_n(&s_call_identity_busy,0,__ATOMIC_RELEASE);return;}
    unsigned slot=s_call_identity_slot++%32;snprintf(s_call_identity_recent[slot],24,"%s",id);s_call_identity_at[slot]=now;
}
/* Lightweight Discord-style call surface. No extra framebuffers or textures
 * are allocated for the animation; avatars use the existing image cache. */
typedef struct {char id[24],name[80],avatar[40];int self,joined,muted,deafened,speaking,streaming,waiting,local_muted;} call_tile;
static void call_channel_info(const char *cid,char name[80],char uid[24],char av[40]){
    name[0]=uid[0]=av[0]=0;store_lock();channel *ch=store_find_channel(cid);
    if(ch){snprintf(name,80,"%s",ch->name);snprintf(uid,24,"%s",ch->recipient_id);snprintf(av,40,"%s",ch->avatar);}
    store_unlock();
    if(!name[0])snprintf(name,80,"%s",TR("Voice call","Chamada de voz"));
}
static void call_avatar_url(const char *id,const char *av,char url[256]){
    url[0]=0;if(!id[0])return;
    if(av[0])snprintf(url,256,"https://cdn.discordapp.com/avatars/%s/%s.png?size=128",id,av);
    else snprintf(url,256,"https://cdn.discordapp.com/embed/avatars/%u.png",(unsigned)((strtoull(id,NULL,10)>>22)%6));
}
static int call_tiles(const char *cid,call_tile *out,int max){
    voice_peer peers[12];int n=voice_peers(cid,peers,12),count=0,remote=0,have_self=0;
    char me[24],name[80],uid[24],av[40];
    store_lock();snprintf(me,sizeof me,"%s",store_me_id());store_unlock();
    call_channel_info(cid,name,uid,av);
    for(int i=0;i<n&&count<max;i++){
        call_tile *t=&out[count++];memset(t,0,sizeof *t);
        snprintf(t->id,sizeof t->id,"%s",peers[i].id);t->self=!strcmp(t->id,me);t->joined=1;
        if(t->self)have_self=1;else remote++;
        store_lock();int known=store_user_identity(t->id,t->name,t->avatar);store_unlock();
        if(!known){snprintf(t->name,sizeof t->name,"%s",TR("Participant","Participante"));call_identity_request(t->id);}
        t->deafened=t->self?voice_deafened():peers[i].deafened;
        t->muted=(t->self?(voice_audio_muted()||voice_audio_ptt_blocked()):peers[i].muted)||t->deafened;
        t->local_muted=!t->self&&voice_peer_is_muted(t->id);
        t->speaking=!t->muted&&!t->local_muted&&voice_peer_speaking(t->id);t->streaming=peers[i].streaming;
    }
    if(!have_self&&me[0]&&count<max){
        call_tile *t=&out[count++];memset(t,0,sizeof *t);t->self=1;
        snprintf(t->id,sizeof t->id,"%s",me);
        store_lock();snprintf(t->name,sizeof t->name,"%s",store_me_name());snprintf(t->avatar,sizeof t->avatar,"%s",store_me_avatar());store_unlock();
        t->muted=voice_audio_muted();t->deafened=voice_deafened();
    }
    if(!remote&&voice_outgoing_waiting()&&count<max){
        call_tile *t=&out[count++];memset(t,0,sizeof *t);t->waiting=1;
        snprintf(t->id,sizeof t->id,"%s",uid);snprintf(t->name,sizeof t->name,"%s",name);snprintf(t->avatar,sizeof t->avatar,"%s",av);
    }
    for(int i=1;i<count;i++)if(out[i].self){call_tile self=out[i];memmove(out+1,out,(size_t)i*sizeof *out);out[0]=self;break;}
    return count;
}
static void call_center_text(int cx,int y,int fs,unsigned col,const char *s,int width){
    int w=ui_text_w(fs,s);if(w>width)w=width;
    ui_text_clip(cx-w/2,y,fs,col,s,w);
}
static void call_avatar_tile(const call_tile *t,int x,int y,int r,int width,int labels){
    char url[256];call_avatar_url(t->id,t->avatar,url);
    const unsigned bg=RGBA8(12,12,15,255);
    if(t->waiting){
        unsigned phase=(unsigned)(now_ms()%1350);
        float progress=(float)phase/1350.0f;
        int pulse=r+3+(int)(progress*13.0f);
        unsigned alpha=(unsigned)(220.0f*(1.0f-progress));
        vita2d_draw_fill_circle(x,y,pulse,RGBA8(255,255,255,alpha));
        vita2d_draw_fill_circle(x,y,r+2,bg);
    }else if(t->speaking)vita2d_draw_fill_circle(x,y,r+4,RGBA8(35,165,90,255));
    draw_avatar(x,y,r,url,t->name,COL_BLURPLE);
    if(t->muted||t->deafened){
        vita2d_draw_fill_circle(x+r-5,y+r-5,12,bg);
        vita2d_draw_fill_circle(x+r-5,y+r-5,10,COL_RED);
        pi_draw(t->deafened?PI_HEADPHONES_SLASH:PI_MICROPHONE_SLASH,x+r-5,y+r-5,14,COL_WHITE);
    }
    if(t->local_muted){vita2d_draw_fill_circle(x-r+5,y+r-5,12,bg);vita2d_draw_fill_circle(x-r+5,y+r-5,10,COL_RED);pi_draw(PI_SPEAKER_SLASH,x-r+5,y+r-5,14,COL_WHITE);}
    if(labels)call_center_text(x,y+r+7,FS_SMALL,COL_TEXT_BRIGHT,t->name,width);
    if(t->streaming){
        /* This is the remote user's advertised state, not a video subscription. */
        vita2d_draw_fill_circle(x-r+5,y-r+5,11,bg);
        vita2d_draw_fill_circle(x-r+5,y-r+5,8,COL_RED);
        pi_draw(PI_MONITOR,x-r+5,y-r+5,12,COL_WHITE);
    }
}
static bool call_compact_visible(void){
    return voice_active()&&s_have_open&&!s_forum_view&&!strcmp(s_open_ch.id,voice_channel_id())&&
           !s_call_panel&&!s_settings_open&&!s_friends_open&&!s_discover_open&&!s_inbox_mode;
}
static void call_small_button(int *r,int x,int y,int w,int h,phosphor_icon icon,unsigned bg){
    r[0]=x;r[1]=y;r[2]=w;r[3]=h;
    ui_rounded_rect(x,y,w,h,9,bg);pi_draw(icon,x+w/2,y+h/2,22,COL_WHITE);
}
static bool call_compact_touch(int x,int y,bool tap){
    int *p=s_call_compact_rect;
    if(!call_compact_visible()||p[2]<=0||x<p[0]||x>=p[0]+p[2]||y<p[1]||y>=p[1]+p[3])return false;
    if(tap)for(int i=0;i<4;i++){
        int *r=s_call_compact_buttons[i];
        if(x<r[0]||x>=r[0]+r[2]||y<r[1]||y>=r[1]+r[3])continue;
        if(i==0){if(voice_audio_mic_available()&&(!voice_audio_muted()||voice_media_ready()))voice_set_muted(!voice_audio_muted());}
        else if(i==1)voice_set_deafened(!voice_deafened());
        else if(i==2){s_call_panel=true;s_call_controls=false;s_call_hang_armed=0;}
        else if(i==3){voice_leave();s_call_hang_armed=0;}
        break;
    }
    return true;
}
static const char *call_e2ee_label(void){switch(voice_e2ee_state()){case 2:return TR("E2EE: keys established","E2EE: chaves estabelecidas");case 1:return TR("E2EE: negotiating / rekeying","E2EE: negociando / renovando");case 3:return TR("E2EE unavailable","E2EE indisponível");default:return TR("E2EE: no active call","E2EE: sem chamada ativa");}}
static unsigned call_e2ee_color(void){int s=voice_e2ee_state();return s==2?COL_GREEN:s==3?COL_RED:COL_TEXT_MUTED;}
static void draw_call_compact(int x,int w){
    if(w<160)return;
    int y=TOPBAR_H+1,cx=x+w/2;
    s_call_compact_rect[0]=x;s_call_compact_rect[1]=y;s_call_compact_rect[2]=w;s_call_compact_rect[3]=CALL_COMPACT_H;
    ui_rect(x,y,w,CALL_COMPACT_H,RGBA8(12,12,15,255));
    const char *status=voice_outgoing_waiting()?TR("Calling...","Chamando..."):voice_media_ready()?TR("Voice connected","Chamada conectada"):voice_status();
    char status_clock[160];
    if(voice_clock_started()){unsigned sec=voice_elapsed_seconds();snprintf(status_clock,sizeof status_clock,"%s | %s%02u:%02u",status,voice_clock_global()?"":TR("Local ","Local "),sec/60,sec%60);status=status_clock;}
    call_center_text(cx,y+3,FS_TINY,COL_TEXT_MUTED,status,w-12);
    call_center_text(cx,y+19,FS_TINY,call_e2ee_color(),call_e2ee_label(),w-12);
    call_tile tiles[12];int n=call_tiles(voice_channel_id(),tiles,12);
    int shown=n>4?4:n,step=w/(shown?shown:1);if(step>100)step=100;
    for(int i=0;i<shown;i++){
        int px=cx+(2*i-shown+1)*step/2;
        call_avatar_tile(&tiles[i],px,y+62,25,step-4,0);
        call_center_text(px,y+92,FS_TINY,COL_TEXT_BRIGHT,tiles[i].name,step-5);
    }
    if(n>shown){char extra[24];snprintf(extra,sizeof extra,"+%d",n-shown);ui_text_clip(x+w-37,y+35,FS_TINY,COL_TEXT_MUTED,extra,32);}
    int bw=w<230?34:42,gap=6,start=cx-(4*bw+3*gap)/2;
    call_small_button(s_call_compact_buttons[0],start,y+117,bw,42,voice_audio_muted()?PI_MICROPHONE_SLASH:PI_MICROPHONE,voice_audio_muted()?COL_RED:COL_ELEVATED);
    call_small_button(s_call_compact_buttons[1],start+bw+gap,y+117,bw,42,voice_deafened()?PI_HEADPHONES_SLASH:PI_HEADPHONES,voice_deafened()?COL_RED:COL_ELEVATED);
    call_small_button(s_call_compact_buttons[2],start+2*(bw+gap),y+117,bw,42,PI_MONITOR,COL_ELEVATED);
    call_small_button(s_call_compact_buttons[3],start+3*(bw+gap),y+117,bw,42,PI_PHONE_DISCONNECT,COL_RED);
}
static void draw_call_panel(void){
    imagecache_frame_begin();
    ui_rect(0,0,SCREEN_W,SCREEN_H,RGBA8(12,12,15,255));
    char name[80],uid[24],av[40];call_channel_info(voice_channel_id(),name,uid,av);
    ui_text_bold_clip(24,18,FS_TITLE,COL_TEXT_BRIGHT,name,660);
    const char *call_status=voice_outgoing_waiting()?TR("Calling... waiting for answer","Chamando... aguardando resposta"):voice_status();
    char clock_status[160];
    if(voice_clock_started()){unsigned sec=voice_elapsed_seconds();if(sec>=3600)snprintf(clock_status,sizeof clock_status,"%s | %u:%02u:%02u",call_status,sec/3600,(sec/60)%60,sec%60);else snprintf(clock_status,sizeof clock_status,"%s | %02u:%02u",call_status,sec/60,sec%60);call_status=clock_status;}
    ui_text_clip(24,52,FS_BODY,COL_TEXT_MUTED,call_status,SCREEN_W-244);
    pi_draw(PI_SHIELD,33,78,18,call_e2ee_color());
    ui_text_clip(49,69,FS_TINY,call_e2ee_color(),call_e2ee_label(),SCREEN_W-240);
    if(voice_media_ready()){ui_rounded_rect(704,10,168,44,9,COL_ELEVATED);ui_text_clip(714,23,FS_SMALL,COL_TEXT_BRIGHT,TR("Lock screen","Bloquear tela"),148);}
    ui_rounded_rect(SCREEN_W-76,10,60,44,9,COL_ELEVATED);pi_draw(PI_CARET_LEFT,SCREEN_W-46,32,26,COL_TEXT_BRIGHT);
    int ping=voice_ping_ms();char quality[96];if(ping>=0)snprintf(quality,sizeof quality,"RTT %d ms",ping);else snprintf(quality,sizeof quality,"RTT --");
    ui_text_clip(SCREEN_W-170,65,FS_TINY,ping>=250?COL_RED:COL_TEXT_MUTED,quality,150);
    call_tile tiles[12];int n=call_tiles(voice_channel_id(),tiles,12);s_call_hit_n=n;
    if(s_call_sel>=n)s_call_sel=n?n-1:0;
    memset(s_call_tiles,0,sizeof s_call_tiles);memset(s_call_gains,0,sizeof s_call_gains);memset(s_call_mutes,0,sizeof s_call_mutes);
    if(strcmp(s_call_zoom_channel,voice_channel_id())){s_call_zoom[0]=0;snprintf(s_call_zoom_channel,24,"%s",voice_channel_id());}
    int zoom=-1;for(int i=0;i<n;i++)if(s_call_zoom[0]&&!strcmp(s_call_zoom,tiles[i].id))zoom=i;
    if(zoom<0)s_call_zoom[0]=0;else s_call_sel=zoom;
    s_call_cols=n<=2?(n?n:1):n<=4?2:n<=6?3:4;
    memset(s_call_hit,0,sizeof s_call_hit);memset(s_call_tile_ids,0,sizeof s_call_tile_ids);
    for(int i=0;i<n;i++){
        snprintf(s_call_tile_ids[i],24,"%s",tiles[i].id);
        if(zoom>=0&&i!=zoom)continue;
        int large=zoom>=0||n<=2,w,h,left,top;
        if(zoom>=0||n<=6){vf_grid_rect r=vf_grid_tile(zoom>=0?1:(unsigned)n,zoom>=0?0:(unsigned)i);left=r.x;top=r.y+30;w=r.w;h=r.h;}
        else {w=216;h=112;left=24+(i%4)*232;top=96+(i/4)*120;}
        int *r=s_call_tiles[i];r[0]=left;r[1]=top;r[2]=w;r[3]=h;
        snprintf(s_call_hit[i],24,"%s",tiles[i].self||!tiles[i].joined?"":tiles[i].id);
        if(i==s_call_sel&&!s_call_controls){ui_rounded_rect(left,top,w,h,12,RGBA8(30,30,36,255));focus_outline(r);}
        int rr=large?74:h>=170?36:25;if(w<160)rr=25;
        ui_rounded_rect(left+3,top+3,w-6,h-6,10,RGBA8(22,22,26,255));
        if(i==s_call_sel&&!s_call_controls)focus_outline(r);
        call_avatar_tile(&tiles[i],left+w/2,top+(large?126:h>=170?52:32),rr,w-8,1);
        if(s_call_hit[i][0]){
            int *g=s_call_gains[i];g[0]=left+12;g[1]=top+h-19;g[2]=w-84;g[3]=8;
            int muted=voice_peer_is_muted(tiles[i].id);
            int *mr=s_call_mutes[i];mr[0]=left+w-38;mr[1]=top+5;mr[2]=32;mr[3]=32;
            ui_rounded_rect(mr[0],mr[1],mr[2],mr[3],7,muted?COL_RED:COL_ELEVATED);
            pi_draw(muted?PI_SPEAKER_SLASH:PI_SPEAKER_HIGH,mr[0]+16,mr[1]+16,20,COL_WHITE);
            int gain=voice_peer_volume(tiles[i].id);ui_rounded_rect(g[0],g[1],g[2],8,4,COL_ELEVATED);
            if(gain)ui_rounded_rect(g[0],g[1],g[2]*gain/200,8,4,muted?COL_RED:COL_BLURPLE);
            char v[24];if(muted)snprintf(v,sizeof v,"%s",TR("Muted","Mudo"));else snprintf(v,sizeof v,"%d%%",gain);ui_text_clip(g[0]+g[2]+4,g[1]-5,FS_TINY,muted?COL_RED:COL_TEXT_BRIGHT,v,64);
        }
    }
    if(!n)call_center_text(SCREEN_W/2,196,FS_BODY,COL_TEXT_MUTED,TR("Waiting for voice states","Aguardando participantes"),SCREEN_W-48);
    ui_text_clip(24,456,FS_TINY,COL_TEXT_MUTED,TR("D-pad: select | X: zoom | Square: mute | L/R: volume | START: controls","Direcional: selecionar | X: ampliar | Quadrado: silenciar | L/R: volume | START: controles"),912);
    if(!g_settings.push_to_talk&&voice_media_ready())ui_text_clip(705,456,FS_TINY,COL_TEXT_MUTED,TR("SELECT: lock screen","SELECT: bloquear tela"),230);
    ui_rounded_rect(400,SCREEN_H-60,230,48,10,COL_ELEVATED);
    ui_text_bold_clip(412,SCREEN_H-46,FS_SMALL,COL_TEXT_BRIGHT,TR("Camera lab (local)","Câmera (teste local)"),206);
    ui_rounded_rect(20,SCREEN_H-60,156,48,10,vf_call_button_bg(0,voice_audio_muted()));
    pi_draw(voice_audio_muted()?PI_MICROPHONE_SLASH:PI_MICROPHONE,42,SCREEN_H-36,26,vf_call_button_fg(0,voice_audio_muted()));
    ui_text_clip(62,SCREEN_H-46,FS_SMALL,COL_WHITE,voice_audio_muted()?TR("Unmute","Ativar mic"):TR("Mute","Silenciar"),106);
    ui_rounded_rect(190,SCREEN_H-60,194,48,10,vf_call_button_bg(0,voice_deafened()));
    pi_draw(voice_deafened()?PI_HEADPHONES_SLASH:PI_HEADPHONES,213,SCREEN_H-36,26,vf_call_button_fg(0,voice_deafened()));
    ui_text_clip(234,SCREEN_H-46,FS_SMALL,COL_WHITE,voice_deafened()?TR("Undeafen","Ativar áudio"):TR("Deafen","Silenciar tudo"),142);
    ui_rounded_rect(SCREEN_W-198,SCREEN_H-60,178,48,10,vf_call_button_bg(1,0));
    ui_text_bold_clip(SCREEN_W-186,SCREEN_H-46,FS_SMALL,COL_WHITE,s_call_hang_armed?TR("Confirm leave","Confirmar saída"):TR("Leave call","Encerrar"),154);
    int rects[5][4]={{20,SCREEN_H-60,156,48},{190,SCREEN_H-60,194,48},{400,SCREEN_H-60,230,48},{SCREEN_W-198,SCREEN_H-60,178,48},{0,0,0,0}};
#ifdef TPC_INTEGRATED_BG
    if(party_installer_enabled()){
    rects[4][0]=642;rects[4][1]=SCREEN_H-60;rects[4][2]=112;rects[4][3]=48;
    ui_rounded_rect(642,SCREEN_H-60,112,48,10,COL_BLURPLE);
    ui_text_bold_clip(650,SCREEN_H-46,FS_SMALL,COL_WHITE,bg_handoff_armed?TR("Confirm","Confirmar"):TR("Play","Jogar"),100);
    }else if(s_call_control==4)s_call_control=3;
#endif
    memcpy(s_call_control_rect,rects,sizeof rects);
    if(s_call_controls)focus_outline(s_call_control_rect[s_call_control]);
    draw_toast();
}
static void draw_incoming_call(const char *cid){
    char name[80],uid[24],av[40],url[256];
    call_channel_info(cid,name,uid,av);call_avatar_url(uid,av,url);
    ui_rect(0,0,SCREEN_W,SCREEN_H,RGBA8(12,12,15,255));
    call_center_text(480,48,FS_TITLE,COL_TEXT_BRIGHT,TR("Incoming call","Chamada recebida"),880);
    draw_avatar(480,157,60,url,name,COL_BLURPLE);
    call_center_text(480,230,FS_HEADER,COL_TEXT_BRIGHT,name,860);
    ui_rounded_rect(270,290,200,60,12,COL_GREEN);pi_draw(PI_PHONE,302,320,26,COL_WHITE);
    ui_text_bold_clip(329,308,FS_BODY,COL_WHITE,TR("Accept (X)","Atender (X)"),130);
    ui_rounded_rect(490,290,200,60,12,COL_RED);pi_draw(PI_PHONE_DISCONNECT,522,320,26,COL_WHITE);
    ui_text_bold_clip(549,308,FS_BODY,COL_WHITE,TR("Dismiss (O)","Dispensar (O)"),130);
    call_center_text(480,378,FS_SMALL,COL_TEXT_MUTED,TR("Microphone starts muted","Microfone inicia silenciado"),860);
}
static void draw_pad_options(void){
    ui_rect(0,0,SCREEN_W,SCREEN_H,COL_CHAT);
    ui_rounded_rect(210,38,540,466,14,COL_ELEVATED);
    ui_text_bold(238,57,FS_TITLE,COL_TEXT_BRIGHT,TR("Options","Opções"));
    int n=pad_options_count();
    if(s_pad_option_sel>=n)s_pad_option_sel=n-1;
    const char *labels[]={voice_active()?TR("Voice chat card","Cartão da chamada"):TR("Start voice chat","Iniciar chamada de voz"),TR("Settings","Configurações"),TR("Friends","Amigos"),TR("Notifications","Notificações"),TR("Show / hide channels","Mostrar / ocultar canais"),TR("Attach file","Anexar arquivo"),TR("Refresh conversation","Atualizar conversa")};
    const phosphor_icon icons[]={PI_PHONE,PI_GEAR,PI_USERS,PI_CHAT_CIRCLE,PI_LIST,PI_IMAGE,PI_CHAT_CIRCLE};
    memset(s_pad_option_rect,0,sizeof s_pad_option_rect);
    for(int i=0;i<n;i++){
        int action=pad_option_action(i),y=100+i*49;
        int *r=s_pad_option_rect[i];r[0]=234;r[1]=y;r[2]=492;r[3]=43;
        ui_rounded_rect(r[0],r[1],r[2],r[3],8,i==s_pad_option_sel?COL_SELECTED:COL_CHAT);
        if(i==s_pad_option_sel)focus_outline(r);
        pi_draw(icons[action],260,y+21,24,COL_TEXT_BRIGHT);
        ui_text_clip(286,y+13,FS_BODY,COL_TEXT_BRIGHT,labels[action],426);
    }
    ui_text_clip(238,461,FS_SMALL,COL_TEXT_MUTED,TR("X: confirm | O: back","X: confirmar | O: voltar"),480);
}
void browser_draw(void)
{
    s_call_compact_rect[2]=0;s_bot_hit_n=0;
    if(voice_mic_test_active()&&(!s_settings_open||s_settings_page!=2))voice_mic_test_stop();
    char incoming[24];if(voice_incoming(incoming)){audio_player_close();if(voice_mic_test_active())voice_mic_test_stop();draw_incoming_call(incoming);return;}
    if(!voice_active()){s_call_panel=false;s_call_hang_armed=0;s_call_zoom[0]=s_call_zoom_channel[0]=0;}
    if(s_call_panel){draw_call_panel();return;}
    if(s_pad_options){draw_pad_options();return;}
    imagecache_frame_begin();  // reset the "a GIF drew this frame" dirty signal
    ui_prime_glyphs();  // one-time; inside the draw frame (safe on Vita3K)
    if(s_inbox_mode==2||s_inbox_mode==3){draw_inbox();draw_toast();return;}
    if(s_friends_open){
        draw_friends();draw_confirm();draw_toast();
        if(s_friend_edit)inlinekbd_draw(s_friend_edit==1?TR("Search friends","Buscar amigos"):TR("Discord username","Nome de usuário do Discord"));
        return;
    }
    // Settings is opaque and full-screen; don't render the chat behind it.
    if(s_settings_open){
        draw_settings();draw_accounts();draw_confirm();draw_toast();return;
    }
    g_msg_x = SIDE_X + (s_channels_collapsed ? 0 : SIDE_W);  // channel drawer state

    int gcount = 0;
    store_lock();
    guild *gs = store_guilds(&gcount);
    bool home = (s_guild < 0);
    guild *g = (!home && s_guild < gcount) ? &gs[s_guild] : NULL;
    build_rows(g, home);
    store_unlock();

    // right panel: the member list in a guild, or the friends list in DM/home --
    // unless collapsed via the header arrow / R button.
    s_member_w = s_members_collapsed ? 0 : MEMBER_W;

    if(s_discover_open)discover_draw();else{
        draw_rail(gs,gcount);draw_sidebar(g,home);draw_messages();
        if(call_compact_visible())draw_call_compact(g_msg_x,SCREEN_W-s_member_w-g_msg_x);
        if(s_member_w){if(home)draw_friends_panel();else draw_members();}
    }
    if(s_inbox_mode==1){draw_notification_panel();draw_toast();return;}
    draw_action_menu();
    draw_profile_popout();
    draw_settings();
    draw_pins();
    draw_threads_modal();
    draw_search();
    draw_newpost();
    draw_attach_sheet();
    draw_addserver();
    draw_forward();
    draw_mention();
    draw_accounts();
    draw_friends();
    draw_serverinfo();
    draw_rolepick();
    draw_confirm();
    draw_lightbox();
    draw_toast();
    if(!s_menu&&!s_prof_open&&!s_settings_open&&!s_compose_active&&!s_discover_open&&!s_search_open&&!s_friends_open&&!s_lightbox_open&&!s_confirm_open&&!s_forward_open&&!s_mention_open){preview_pump();draw_preview();}
    draw_inline_composer();  // on top: the live message box under the keyboard
    if(audio_player_visible())audio_player_draw();
}
