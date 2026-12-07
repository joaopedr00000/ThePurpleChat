#include "model/store.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include <psp2/kernel/threadmgr.h>

// Global presence-map capacity (~156 bytes per entry).
#if defined(TPC_NATIVE_LAB) && defined(TPC_BG_LAB4)
#define PRESENCE_MAX 64
#define USER_MAX 128
#define ROLE_MAX 32
#define NOTE_MAX 8
#else
#define PRESENCE_MAX 4096
#define USER_MAX 2048
#define ROLE_MAX 4096
#define NOTE_MAX 256
#endif

typedef struct {
    guild   guilds[MAX_GUILDS];
    int     guild_count;
    channel dms[MAX_DMS];
    int     dm_count;
    unsigned short dm_unread[MAX_DMS]; // bounded; no extra per-guild allocations
    bool dm_unread_partial[MAX_DMS];
    char dm_counted[MAX_DMS][24];
    bool    ready;
    store_notice notice;

    char    open_channel[24];
    unsigned open_generation;
    message messages[MAX_MESSAGES];
    int     message_count;
    bool    msg_loading;

    char    me_name[96];
    char    me_username[96];
    char    me_id[24];
    char    me_avatar[40];

    unsigned  msg_rev;
    char      typing_name[80];
    char      typing_channel[24];
    long long typing_at;

    member_row members[MAX_MEMBERS];
    int        member_count;
    char       member_guild[24];

    // Friends (relationship type 1 from READY): name/id/avatar only; status
    // comes from the presence map below.
    member_row friends[MAX_FRIENDS];
    int        friend_count;
    struct {char id[24],name[80],avatar[40];} users[USER_MAX];
    unsigned users_count,users_next;

    // Global role map (ids are unique snowflakes).
    struct { char id[24]; char name[40]; unsigned color; } roles[ROLE_MAX];
    int        role_count;

    // Presence by user id, seeded from READY_SUPPLEMENTAL and updated by
    // PRESENCE_UPDATE.
    struct { char id[24]; int status; char activity[128]; } presence[PRESENCE_MAX];
    int        presence_count;

    // Blocked user ids (relationship type 2), from READY + live updates.
    char       blocked[128][24];
    int        blocked_count;

    // Personal notes on users (from READY `notes`, edited via the profile popout).
    struct { char id[24]; char text[256]; } notes[NOTE_MAX];
    int        notes_count;

    // Saved sidebar order (guild ids) from the user's settings (guild_folders).
    // Empty until fetched; the rail then uses load order.
    char       guild_order[MAX_GUILDS][24];
    int        guild_order_n;
    guild_folder_entry guild_folders[MAX_GUILDS];int guild_folders_n;
} store_t;

static store_t *S;
static SceUID   s_mutex;

void store_init(void)
{
    S = calloc(1, sizeof(*S));
    s_mutex = sceKernelCreateMutex("cordless_store", 0, 0, NULL);
}

#ifdef TPC_BG_LAB4
int store_bg_initialized(void){return S!=NULL&&s_mutex>=0;}
#endif

void store_notice_set(const char *cid,const char *mid,const char *author,const char *preview){if(!cid||!mid)return;snprintf(S->notice.cid,24,"%s",cid);snprintf(S->notice.mid,24,"%s",mid);snprintf(S->notice.author,80,"%s",author?author:"");snprintf(S->notice.preview,192,"%s",preview?preview:"");store_touch();}
int store_notice_take(store_notice *out){if(!S->notice.mid[0]||!out)return 0;*out=S->notice;memset(&S->notice,0,sizeof S->notice);return 1;}
void store_lock(void)   { sceKernelLockMutex(s_mutex, 1, NULL); }
void store_unlock(void) { sceKernelUnlockMutex(s_mutex, 1); }

guild *store_guilds(int *count_out)
{
    if (count_out) *count_out = S->guild_count;
    return S->guilds;
}

void store_clear_guilds(void)
{
    S->guild_count = 0;
    S->guild_order_n=S->guild_folders_n=0;
    S->users_count=S->users_next=0;
    S->ready = false;
    memset(&S->notice,0,sizeof S->notice);
}

guild *store_add_guild(const char *id, const char *name, const char *icon)
{
    // Dedupe by id: reuse the slot and let the caller repopulate its channels.
    if (id && id[0])
        for (int i = 0; i < S->guild_count; i++)
            if (strcmp(S->guilds[i].id, id) == 0) {
                guild *g = &S->guilds[i];
                if (name && name[0]) snprintf(g->name, sizeof(g->name), "%s", name);
                snprintf(g->icon, sizeof(g->icon), "%s", icon ? icon : "");
                g->channel_count = 0;
                return g;
            }
    if (S->guild_count >= MAX_GUILDS) return NULL;
    guild *g = &S->guilds[S->guild_count++];
    memset(g, 0, sizeof(*g));
    snprintf(g->id, sizeof(g->id), "%s", id ? id : "");
    snprintf(g->name, sizeof(g->name), "%s", name ? name : "");
    snprintf(g->icon, sizeof(g->icon), "%s", icon ? icon : "");
    return g;
}

void store_add_channel(guild *g, const char *id, const char *name,
                       int type, int position, const char *parent_id,
                       const char *last_message_id)
{
    if (!g || g->channel_count >= MAX_CHANNELS) return;
    channel *c = &g->channels[g->channel_count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->id, sizeof(c->id), "%s", id ? id : "");
    snprintf(c->name, sizeof(c->name), "%s", name ? name : "");
    c->type = type;
    c->position = position;
    if (parent_id) snprintf(c->parent_id, sizeof(c->parent_id), "%s", parent_id);
    if (last_message_id)
        snprintf(c->last_message_id, sizeof(c->last_message_id), "%s", last_message_id);
}

bool store_ready(void)          { return S->ready; }
void store_set_ready(bool r)    { S->ready = r; }

// Saved sidebar order (guild ids). Written once by the settings-fetch thread.
void store_set_guild_order(const char (*ids)[24], int n)
{
    if (n < 0) n = 0;
    if (n > MAX_GUILDS) n = MAX_GUILDS;
    store_lock();
    for (int i = 0; i < n; i++) snprintf(S->guild_order[i], 24, "%s", ids[i]);
    S->guild_order_n = n;
    store_unlock();
}
void store_set_guild_folders(const guild_folder_entry *entries,int n){
    if(n<0)n=0;if(n>MAX_GUILDS)n=MAX_GUILDS;
    store_lock();memcpy(S->guild_folders,entries,n*sizeof *entries);S->guild_folders_n=n;store_unlock();
}
const guild_folder_entry *store_guild_folder(const char *id){
    if(!id)return NULL;for(int i=0;i<S->guild_folders_n;i++)if(!strcmp(S->guild_folders[i].guild_id,id))return &S->guild_folders[i];return NULL;
}
int store_guild_order_count(void) { return S->guild_order_n; }
const char *store_guild_order_id(int i)
{
    return (i >= 0 && i < S->guild_order_n) ? S->guild_order[i] : NULL;
}

void store_clear_dms(void) { S->dm_count = 0; memset(S->dm_unread,0,sizeof S->dm_unread);memset(S->dm_unread_partial,0,sizeof S->dm_unread_partial);memset(S->dm_counted,0,sizeof S->dm_counted); }

static bool store_id_newer(const char *a,const char *b);
static void clear_dm_slot(int i){
    S->dm_unread[i]=0;S->dm_unread_partial[i]=false;S->dm_counted[i][0]=0;
    memset(&S->dms[i],0,sizeof S->dms[i]);
}
void store_add_dm(const char *id, const char *name, int type,
                  const char *avatar, const char *recipient_id,
                  const char *last_message_id)
{
    if(!id||!*id||strlen(id)>=sizeof S->dms[0].id||(type!=CH_DM&&type!=CH_GROUP_DM))return;
    int slot=-1;
    for(int i=0;i<S->dm_count;i++)if(!strcmp(S->dms[i].id,id)){slot=i;break;}
    if(slot<0){
        if(S->dm_count<MAX_DMS)slot=S->dm_count++;
        else {
            /* Keep open/unread conversations; recycle only the oldest read one. */
            for(int i=0;i<S->dm_count;i++){
                channel *d=&S->dms[i];
                if(d->unread||!strcmp(d->id,S->open_channel))continue;
                const char *age=d->last_message_id[0]?d->last_message_id:d->id;
                if(slot<0||store_id_newer(S->dms[slot].last_message_id[0]?S->dms[slot].last_message_id:S->dms[slot].id,age))slot=i;
            }
            if(slot<0)return;
            const char *old=S->dms[slot].last_message_id[0]?S->dms[slot].last_message_id:S->dms[slot].id;
            if(!store_id_newer(last_message_id&&*last_message_id?last_message_id:id,old))return;
        }
        clear_dm_slot(slot);
        snprintf(S->dms[slot].id,sizeof S->dms[slot].id,"%s",id);
        snprintf(S->dms[slot].name,sizeof S->dms[slot].name,"%s",type==CH_GROUP_DM?"Group DM":"Direct Message");
    }
    channel *c=&S->dms[slot];
    c->type=type;
    if(name&&*name)snprintf(c->name,sizeof c->name,"%s",name);
    if(avatar)snprintf(c->avatar,sizeof c->avatar,"%s",avatar);
    if(recipient_id&&*recipient_id)snprintf(c->recipient_id,sizeof c->recipient_id,"%s",recipient_id);
    if(store_id_newer(last_message_id,c->last_message_id))snprintf(c->last_message_id,sizeof c->last_message_id,"%s",last_message_id);
    store_touch();
}
void store_remove_dm(const char *id){
    if(!id||!*id)return;
    for(int i=0;i<S->dm_count;i++)if(!strcmp(S->dms[i].id,id)){
        size_t n=(size_t)(S->dm_count-i-1);
        memmove(&S->dms[i],&S->dms[i+1],n*sizeof S->dms[0]);
        memmove(&S->dm_unread[i],&S->dm_unread[i+1],n*sizeof S->dm_unread[0]);
        memmove(&S->dm_unread_partial[i],&S->dm_unread_partial[i+1],n*sizeof S->dm_unread_partial[0]);
        memmove(&S->dm_counted[i],&S->dm_counted[i+1],n*sizeof S->dm_counted[0]);
        clear_dm_slot(--S->dm_count);store_touch();return;
    }
}

channel *store_dms(int *count_out)
{
    if (count_out) *count_out = S->dm_count;
    return S->dms;
}

void store_set_open_channel(const char *channel_id)
{
    S->open_generation++;
    snprintf(S->open_channel, sizeof(S->open_channel), "%s",
             channel_id ? channel_id : "");
}
const char *store_open_channel(void) { return S->open_channel; }
unsigned store_open_generation(void){return S->open_generation;}

void store_clear_messages(void) { S->message_count = 0; S->msg_rev++; }

void store_update_message(const char *id, const char *content)
{
    if (!id) return;
    for (int i = 0; i < S->message_count; i++) {
        if (strcmp(S->messages[i].id, id) == 0) {
            if (content)
                snprintf(S->messages[i].content, sizeof(S->messages[i].content),
                         "%s", content);
            S->messages[i].edited = true;
            S->msg_rev++;
            return;
        }
    }
}

void store_delete_message(const char *id)
{
    if (!id) return;
    for (int i = 0; i < S->message_count; i++) {
        if (strcmp(S->messages[i].id, id) == 0) {
            memmove(&S->messages[i], &S->messages[i + 1],
                    sizeof(message) * (S->message_count - i - 1));
            S->message_count--;
            S->msg_rev++;
            return;
        }
    }
}

static bool rx_match(const reaction *r, const char *name, const char *id)
{
    if (id && id[0]) return strcmp(r->emoji_id, id) == 0;
    return r->emoji_id[0] == 0 && strcmp(r->name, name ? name : "") == 0;
}

void store_reaction_add(const char *msg_id, const char *name, const char *id,
                        bool animated, bool me)
{
    if (!msg_id) return;
    for (int i = 0; i < S->message_count; i++) {
        message *m = &S->messages[i];
        if (strcmp(m->id, msg_id) != 0) continue;
        for (int j = 0; j < m->reaction_count; j++) {
            if (rx_match(&m->reactions[j], name, id)) {
                m->reactions[j].count++;
                if (me) m->reactions[j].me = true;
                S->msg_rev++;
                return;
            }
        }
        if (m->reaction_count < MAX_REACTIONS) {
            reaction *r = &m->reactions[m->reaction_count++];
            memset(r, 0, sizeof(*r));
            snprintf(r->name, sizeof(r->name), "%s", name ? name : "");
            snprintf(r->emoji_id, sizeof(r->emoji_id), "%s", id ? id : "");
            r->animated = animated;
            r->count = 1;
            r->me = me;
            S->msg_rev++;
        }
        return;
    }
}

void store_reaction_remove(const char *msg_id, const char *name, const char *id,
                           bool me)
{
    if (!msg_id) return;
    for (int i = 0; i < S->message_count; i++) {
        message *m = &S->messages[i];
        if (strcmp(m->id, msg_id) != 0) continue;
        for (int j = 0; j < m->reaction_count; j++) {
            if (rx_match(&m->reactions[j], name, id)) {
                if (--m->reactions[j].count <= 0) {
                    memmove(&m->reactions[j], &m->reactions[j + 1],
                            sizeof(reaction) * (m->reaction_count - j - 1));
                    m->reaction_count--;
                } else if (me) {
                    m->reactions[j].me = false;
                }
                S->msg_rev++;
                return;
            }
        }
        return;
    }
}

void store_reaction_clear(const char *msg_id)
{
    if (!msg_id) return;
    for (int i = 0; i < S->message_count; i++) {
        if (strcmp(S->messages[i].id, msg_id) == 0) {
            S->messages[i].reaction_count = 0;
            S->msg_rev++;
            return;
        }
    }
}

unsigned store_msg_rev(void) { return S->msg_rev; }
void     store_touch(void)   { S->msg_rev++; }

void store_set_typing(const char *channel_id, const char *name, long long at_ms)
{
    snprintf(S->typing_channel, sizeof(S->typing_channel), "%s", channel_id ? channel_id : "");
    snprintf(S->typing_name, sizeof(S->typing_name), "%s", name ? name : "Someone");
    S->typing_at = at_ms;
}
const char *store_typing_name(void)    { return S->typing_name; }
const char *store_typing_channel(void) { return S->typing_channel; }
long long   store_typing_at(void)      { return S->typing_at; }

void store_push_message(const message *src)
{
    message *m;
    if (S->message_count < MAX_MESSAGES) {
        m = &S->messages[S->message_count++];
    } else {
        // drop oldest: shift down
        memmove(&S->messages[0], &S->messages[1],
                sizeof(message) * (MAX_MESSAGES - 1));
        m = &S->messages[MAX_MESSAGES - 1];
    }
    *m = *src;
    S->msg_rev++;
}

// Insert one older message at the front (scroll-back). No-op when full.
bool store_prepend_message(const message *src)
{
    if (S->message_count >= MAX_MESSAGES) return false;
    memmove(&S->messages[1], &S->messages[0],
            sizeof(message) * S->message_count);
    S->messages[0] = *src;
    S->message_count++;
    S->msg_rev++;
    return true;
}

const char *store_oldest_message_id(void)
{
    return S->message_count > 0 ? S->messages[0].id : "";
}

message *store_messages(int *count_out)
{
    if (count_out) *count_out = S->message_count;
    return S->messages;
}

void store_set_msg_loading(bool loading) { S->msg_loading = loading; }
bool store_msg_loading(void)             { return S->msg_loading; }

void store_set_me(const char *username, const char *global_name, const char *id,
                  const char *avatar)
{
    const char *disp = (global_name && global_name[0]) ? global_name : username;
    snprintf(S->me_name, sizeof(S->me_name), "%s", disp ? disp : "");
    snprintf(S->me_username,sizeof S->me_username,"%s",username?username:"");
    snprintf(S->me_id, sizeof(S->me_id), "%s", id ? id : "");
    if (avatar) snprintf(S->me_avatar, sizeof(S->me_avatar), "%s", avatar);
}
const char *store_me_username(void){return S->me_username;}
const char *store_me_name(void)   { return S->me_name; }
const char *store_me_id(void)     { return S->me_id; }
const char *store_me_avatar(void) { return S->me_avatar; }

// color is Discord's RGB int (0 = default); stored converted to our ABGR.
void store_add_role(const char *id, const char *name, unsigned rgb)
{
    if (!id) return;
    unsigned abgr = rgb ? (0xFF000000u | ((rgb & 0xFF) << 16) | (rgb & 0xFF00) |
                           ((rgb >> 16) & 0xFF)) : 0;
    for (int i = 0; i < S->role_count; i++)  // dedupe: refresh name/color
        if (strcmp(S->roles[i].id, id) == 0) {
            snprintf(S->roles[i].name, 40, "%s", name ? name : "");
            S->roles[i].color = abgr; return;
        }
    if (S->role_count >= ROLE_MAX) return;
    snprintf(S->roles[S->role_count].id, 24, "%s", id);
    snprintf(S->roles[S->role_count].name, 40, "%s", name ? name : "");
    S->roles[S->role_count].color = abgr;
    S->role_count++;
}

const char *store_role_name(const char *id)
{
    if (!id) return NULL;
    for (int i = 0; i < S->role_count; i++)
        if (strcmp(S->roles[i].id, id) == 0) return S->roles[i].name;
    return NULL;
}

// Returns the role's ABGR color, or 0 if unknown / no color.
unsigned store_role_color(const char *id)
{
    if (!id) return 0;
    for (int i = 0; i < S->role_count; i++)
        if (strcmp(S->roles[i].id, id) == 0) return S->roles[i].color;
    return 0;
}

void store_members_begin(const char *guild_id)
{
    S->member_count = 0;
    snprintf(S->member_guild, sizeof(S->member_guild), "%s", guild_id ? guild_id : "");
}

void store_add_member_group(const char *label, int count)
{
    if (S->member_count >= MAX_MEMBERS) return;
    member_row *r = &S->members[S->member_count++];
    memset(r, 0, sizeof(*r));
    r->is_group = true;
    snprintf(r->text, sizeof(r->text), "%s", label ? label : "");
    r->count = count;
}

void store_add_member(const char *name, const char *id, const char *avatar, int status)
{
    if (S->member_count >= MAX_MEMBERS) return;
    member_row *r = &S->members[S->member_count++];
    memset(r, 0, sizeof(*r));
    snprintf(r->text, sizeof(r->text), "%s", name ? name : "?");
    snprintf(r->id, sizeof(r->id), "%s", id ? id : "");
    snprintf(r->avatar, sizeof(r->avatar), "%s", avatar ? avatar : "");
    r->status = status;
}

member_row *store_members(int *count_out)
{
    if (count_out) *count_out = S->member_count;
    return S->members;
}
const char *store_members_guild(void) { return S->member_guild; }

void store_friends_begin(void) { S->friend_count = 0; }

void store_add_friend(const char *name, const char *id, const char *avatar)
{
    if (S->friend_count >= MAX_FRIENDS) return;
    member_row *r = &S->friends[S->friend_count++];
    memset(r, 0, sizeof(*r));
    snprintf(r->text,   sizeof(r->text),   "%s", name   ? name   : "?");
    snprintf(r->id,     sizeof(r->id),     "%s", id     ? id     : "");
    snprintf(r->avatar, sizeof(r->avatar), "%s", avatar ? avatar : "");
}

member_row *store_friends(int *count_out)
{
    if (count_out) *count_out = S->friend_count;
    return S->friends;
}

int store_member_status(const char *user_id)
{
    if (!user_id || !user_id[0]) return -1;
    for (int i = 0; i < S->member_count; i++)
        if (!S->members[i].is_group && strcmp(S->members[i].id, user_id) == 0)
            return S->members[i].status;
    // Fall back to the global presence map (covers DM avatars, etc.).
    for (int i = 0; i < S->presence_count; i++)
        if (strcmp(S->presence[i].id, user_id) == 0)
            return S->presence[i].status;
    return -1;
}

// All these helpers require the caller to hold store_lock.
void store_user_cache(const char *id,const char *name,const char *avatar){
    if(!id||!*id||!name||!*name||!strcmp(name,"?")||!strcmp(id,name))return;
    unsigned slot=S->users_count;
    for(unsigned i=0;i<S->users_count;i++)if(!strcmp(S->users[i].id,id)){slot=i;break;}
    if(slot==S->users_count){
        if(S->users_count<USER_MAX)S->users_count++;
        else slot=S->users_next++%USER_MAX;
        memset(&S->users[slot],0,sizeof S->users[slot]);
    }
    snprintf(S->users[slot].id,sizeof S->users[slot].id,"%s",id);
    snprintf(S->users[slot].name,sizeof S->users[slot].name,"%s",name);
    if(avatar)snprintf(S->users[slot].avatar,sizeof S->users[slot].avatar,"%s",avatar);
}
static int copy_identity(const char *id,const char *nm,const char *av,char name[80],char avatar[40]){
    if(!nm||!*nm||!strcmp(nm,"?")||!strcmp(nm,id))return 0;
    snprintf(name,80,"%s",nm);snprintf(avatar,40,"%s",av?av:"");return 1;
}
int store_user_identity(const char *id,char name[80],char avatar[40]){
    name[0]=avatar[0]=0;if(!id||!*id)return 0;
    if(!strcmp(id,S->me_id))return copy_identity(id,S->me_name,S->me_avatar,name,avatar);
    for(int i=0;i<S->friend_count;i++)if(!strcmp(id,S->friends[i].id)&&copy_identity(id,S->friends[i].text,S->friends[i].avatar,name,avatar))return 1;
    for(int i=0;i<S->dm_count;i++)if(S->dms[i].type==CH_DM&&!strcmp(id,S->dms[i].recipient_id)&&strcmp(S->dms[i].name,"Direct Message")&&copy_identity(id,S->dms[i].name,S->dms[i].avatar,name,avatar))return 1;
    for(int i=0;i<S->member_count;i++)if(!S->members[i].is_group&&!strcmp(id,S->members[i].id)&&copy_identity(id,S->members[i].text,S->members[i].avatar,name,avatar))return 1;
    for(unsigned i=0;i<S->users_count;i++)if(!strcmp(id,S->users[i].id)&&copy_identity(id,S->users[i].name,S->users[i].avatar,name,avatar))return 1;
    for(int i=S->message_count-1;i>=0;i--)if(!strcmp(id,S->messages[i].author_id)&&copy_identity(id,S->messages[i].author,S->messages[i].avatar,name,avatar))return 1;
    return 0;
}

static int known_match(const char *name,const char *q){
    if(!q||!*q)return 0;
    for(const char *s=name;*s;s++){const char *a=s,*b=q;while(*a&&*b){unsigned x=(unsigned char)*a,y=(unsigned char)*b;if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y)break;a++;b++;}if(!*b)return 1;}
    return 0;
}
static void known_add(const char *id,const char *name,const char *avatar,const char *q,store_known_user *out,int *n,int max){
    if(*n>=max||!id||!*id||!name||!*name||!strcmp(id,S->me_id)||store_is_blocked(id)||!known_match(name,q))return;
    for(int i=0;i<*n;i++)if(!strcmp(out[i].id,id))return;
    store_known_user *u=&out[(*n)++];snprintf(u->id,sizeof u->id,"%s",id);snprintf(u->name,sizeof u->name,"%s",name);snprintf(u->avatar,sizeof u->avatar,"%s",avatar?avatar:"");
}
int store_search_known_users(const char *query,store_known_user *out,int max){
    int n=0;if(!query||!*query||!out||max<=0)return 0;
    for(int i=0;i<S->dm_count&&n<max;i++)if(S->dms[i].type==CH_DM)known_add(S->dms[i].recipient_id,S->dms[i].name,S->dms[i].avatar,query,out,&n,max);
    for(int i=0;i<S->member_count&&n<max;i++)if(!S->members[i].is_group)known_add(S->members[i].id,S->members[i].text,S->members[i].avatar,query,out,&n,max);
    for(unsigned i=0;i<S->users_count&&n<max;i++)known_add(S->users[i].id,S->users[i].name,S->users[i].avatar,query,out,&n,max);
    for(int i=S->message_count-1;i>=0&&n<max;i--)known_add(S->messages[i].author_id,S->messages[i].author,S->messages[i].avatar,query,out,&n,max);
    return n;
}

const char *store_member_nick(const char *user_id)
{
    if (!user_id || !user_id[0]) return NULL;
    for (int i = 0; i < S->member_count; i++)
        if (!S->members[i].is_group && strcmp(S->members[i].id, user_id) == 0)
            return S->members[i].text;
    return NULL;
}

bool store_set_presence(const char *user_id, int status)
{
    if (!user_id || !user_id[0]) return false;
    bool changed = false;
    for (int i = 0; i < S->member_count; i++)
        if (!S->members[i].is_group && strcmp(S->members[i].id, user_id) == 0
            && S->members[i].status != status) {
            S->members[i].status = status;
            changed = true;
        }
    // Upsert into the presence map.
    for (int i = 0; i < S->presence_count; i++)
        if (strcmp(S->presence[i].id, user_id) == 0) {
            if (S->presence[i].status != status) { S->presence[i].status = status; changed = true; }
            return changed;
        }
    if (S->presence_count < PRESENCE_MAX) {
        snprintf(S->presence[S->presence_count].id,
                 sizeof(S->presence[0].id), "%s", user_id);
        S->presence[S->presence_count].status = status;
        S->presence_count++;
        changed = true;
    }
    return changed;
}

void store_set_activity(const char *user_id, const char *activity)
{
    if (!user_id || !user_id[0]) return;
    for (int i = 0; i < S->presence_count; i++)
        if (strcmp(S->presence[i].id, user_id) == 0) {
            snprintf(S->presence[i].activity, sizeof(S->presence[0].activity),
                     "%s", activity ? activity : "");
            return;
        }
    if (S->presence_count < PRESENCE_MAX) {
        snprintf(S->presence[S->presence_count].id, sizeof(S->presence[0].id), "%s", user_id);
        S->presence[S->presence_count].status = 0;
        snprintf(S->presence[S->presence_count].activity,
                 sizeof(S->presence[0].activity), "%s", activity ? activity : "");
        S->presence_count++;
    }
}
const char *store_member_activity(const char *user_id)
{
    if (!user_id || !user_id[0]) return NULL;
    for (int i = 0; i < S->presence_count; i++)
        if (strcmp(S->presence[i].id, user_id) == 0)
            return S->presence[i].activity[0] ? S->presence[i].activity : NULL;
    return NULL;
}

void store_clear_notes(void) { S->notes_count = 0; }
void store_set_note(const char *user_id, const char *note)
{
    if (!user_id || !user_id[0]) return;
    for (int i = 0; i < S->notes_count; i++)
        if (strcmp(S->notes[i].id, user_id) == 0) {
            if(!note||!*note){S->notes[i]=S->notes[--S->notes_count];memset(&S->notes[S->notes_count],0,sizeof S->notes[0]);}
            else snprintf(S->notes[i].text, sizeof(S->notes[0].text), "%s", note);
            return;
        }
    if(note&&*note&&S->notes_count < (int)(sizeof S->notes/sizeof S->notes[0])) {
        snprintf(S->notes[S->notes_count].id, 24, "%s", user_id);
        snprintf(S->notes[S->notes_count].text, sizeof(S->notes[0].text), "%s", note ? note : "");
        S->notes_count++;
    }
}
const char *store_get_note(const char *user_id)
{
    if (!user_id || !user_id[0]) return NULL;
    for (int i = 0; i < S->notes_count; i++)
        if (strcmp(S->notes[i].id, user_id) == 0)
            return S->notes[i].text[0] ? S->notes[i].text : NULL;
    return NULL;
}

void store_clear_blocked(void) { S->blocked_count = 0; }
void store_set_blocked(const char *user_id, bool blocked)
{
    if (!user_id || !user_id[0]) return;
    for (int i = 0; i < S->blocked_count; i++)
        if (strcmp(S->blocked[i], user_id) == 0) {
            if (!blocked) {  // remove: swap with last
                S->blocked[i][0] = '\0';
                snprintf(S->blocked[i], 24, "%s", S->blocked[S->blocked_count - 1]);
                S->blocked_count--;
            }
            return;
        }
    if (blocked && S->blocked_count < 128)
        snprintf(S->blocked[S->blocked_count++], 24, "%s", user_id);
}
bool store_is_blocked(const char *user_id)
{
    if (!user_id || !user_id[0]) return false;
    for (int i = 0; i < S->blocked_count; i++)
        if (strcmp(S->blocked[i], user_id) == 0) return true;
    return false;
}

channel *store_find_channel(const char *id)
{
    if (!id || !id[0]) return NULL;
    for (int g = 0; g < S->guild_count; g++)
        for (int c = 0; c < S->guilds[g].channel_count; c++)
            if (strcmp(S->guilds[g].channels[c].id, id) == 0)
                return &S->guilds[g].channels[c];
    for (int d = 0; d < S->dm_count; d++)
        if (strcmp(S->dms[d].id, id) == 0) return &S->dms[d];
    return NULL;
}

guild *store_find_guild(const char *id)
{
    if (!id || !id[0]) return NULL;
    for (int g = 0; g < S->guild_count; g++)
        if (strcmp(S->guilds[g].id, id) == 0) return &S->guilds[g];
    return NULL;
}

void store_set_channel_hidden(const char *id, bool hidden)
{
    channel *c = store_find_channel(id);
    if (c) c->hidden = hidden;
}

// Remove a channel/thread by id from whichever guild holds it.
void store_remove_channel(const char *id)
{
    if (!id || !id[0]) return;
    for (int g = 0; g < S->guild_count; g++) {
        guild *gu = &S->guilds[g];
        for (int c = 0; c < gu->channel_count; c++)
            if (strcmp(gu->channels[c].id, id) == 0) {
                memmove(&gu->channels[c], &gu->channels[c + 1],
                        sizeof(channel) * (gu->channel_count - c - 1));
                gu->channel_count--;
                return;
            }
    }
}

void store_remove_guild(const char *id)
{
    if (!id || !id[0]) return;
    for (int g = 0; g < S->guild_count; g++)
        if (strcmp(S->guilds[g].id, id) == 0) {
            memmove(&S->guilds[g], &S->guilds[g + 1],
                    sizeof(guild) * (S->guild_count - g - 1));
            S->guild_count--;
            return;
        }
}

/* Call with store_lock held. Unknown historical totals are lower bounds,
 * not manufactured exact counts. No additional network or image requests. */
static int dm_slot(const channel *c){
    for(int i=0;i<S->dm_count;i++)if(c==&S->dms[i])return i;
    return -1;
}
void store_seed_dm_unread(channel *c,int count,bool exact){
    int i=dm_slot(c);if(i<0)return;
    if(count<0)count=0;
    if(!c->unread&&count==0){S->dm_unread[i]=0;S->dm_unread_partial[i]=false;snprintf(S->dm_counted[i],24,"%s",c->last_read_id);return;}
    if(!count)count=1;
    S->dm_unread[i]=(unsigned short)(count>100?100:count);
    S->dm_unread_partial[i]=!exact||count>99;
    c->unread=true;
    snprintf(S->dm_counted[i],24,"%s",c->last_message_id);
}
int store_dm_badge(const channel *c,bool *partial){
    if(partial)*partial=false;
    int i=dm_slot(c);if(i<0||!c->unread)return 0;
    int n=S->dm_unread[i];
    if(partial)*partial=S->dm_unread_partial[i]||!n;
    return n?n:1;
}
int store_total_dm_badge(bool *partial){
    int total=0;if(partial)*partial=false;
    for(int i=0;i<S->dm_count;i++){bool p=false;int n=store_dm_badge(&S->dms[i],&p);total+=n;if(partial&&p)*partial=true;}
    return total>100?100:total;
}
int store_friend_badge(const char *uid,bool *partial){
    if(partial)*partial=false;
    if(!uid||!*uid)return 0;
    for(int i=0;i<S->dm_count;i++)if(S->dms[i].type==CH_DM&&!strcmp(S->dms[i].recipient_id,uid))
        return store_dm_badge(&S->dms[i],partial);
    return 0;
}
static bool store_id_newer(const char *a,const char *b){
    if(!a||!*a)return false;if(!b||!*b)return true;
    size_t x=strlen(a),y=strlen(b);return x!=y?x>y:strcmp(a,b)>0;
}
void store_ack_read(const char *id,const char *mid){
    channel *c=store_find_channel(id);if(!c||!mid||!*mid)return;
    if(store_id_newer(c->last_read_id,mid))return;
    if(!store_id_newer(c->last_message_id,mid)){
        store_mark_read(id);
        if(store_id_newer(mid,c->last_read_id))snprintf(c->last_read_id,sizeof c->last_read_id,"%s",mid);
    }else if(store_id_newer(mid,c->last_read_id)){
        snprintf(c->last_read_id,sizeof c->last_read_id,"%s",mid);
        /* A partial acknowledgement does not reveal remaining message count. */
        if(c->unread)store_seed_dm_unread(c,1,false);
        store_touch();
    }
}
void store_mark_read(const char *id)
{
    channel *c = store_find_channel(id);
    if (c) { c->unread = false; c->mentions = 0;
             int i=dm_slot(c);if(i>=0){S->dm_unread[i]=0;S->dm_unread_partial[i]=false;}
             // mark read up to the newest message
             snprintf(c->last_read_id, sizeof(c->last_read_id), "%s", c->last_message_id);
             store_touch(); }
}

void store_bump_unread(const char *id, const char *last_message_id, bool mention)
{
    channel *c = store_find_channel(id);
    if (!c) return;
    int i=dm_slot(c);
    if(i>=0){
        if(!store_id_newer(last_message_id,c->last_read_id)||!store_id_newer(last_message_id,S->dm_counted[i]))return;
        snprintf(S->dm_counted[i],24,"%s",last_message_id);
        if(c->unread&&!S->dm_unread[i]){S->dm_unread[i]=1;S->dm_unread_partial[i]=true;}
        if(S->dm_unread[i]<100)S->dm_unread[i]++;
    }
    c->unread = true;
    if (mention&&c->mentions<9999) c->mentions++;
    if (store_id_newer(last_message_id,c->last_message_id))
        snprintf(c->last_message_id, sizeof(c->last_message_id), "%s", last_message_id);
    store_touch();
}
