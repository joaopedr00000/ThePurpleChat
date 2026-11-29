#include "api/discord.h"
#include "gateway/gateway.h"
#include "net_common.h"
#include "console.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include <psp2/kernel/threadmgr.h>
#define ME "900000000000000001"
#define P1 "900000000000000002"
#define P2 "900000000000000003"
#define P3 "900000000000000004"
#define P4 "900000000000000005"
#define DM "900000000000001001"
#define TEAM "900000000000001004"
#define AV1 "11111111111111111111111111111111"
#define AV2 "22222222222222222222222222222222"
#define AV3 "33333333333333333333333333333333"
#define AV4 "44444444444444444444444444444444"
#define AV5 "55555555555555555555555555555555"
#define MURL "https://demo.invalid/"
static const char *ids[]={ME,P1,P2,P3,P4};
static const char *names[]={"Alex Demo","Luna","Kai","Maya","Noah"};
static const char *avatars[]={AV1,AV2,AV3,AV4,AV5};
static unsigned serial=1000;
static message history[80];static int hn;
static char bio_text[640]="PS Vita enthusiast | Homebrew developer | Offline demo profile";
static void set(char *p,size_t n,const char *s){snprintf(p,n,"%s",s?s:"");}
static void make(message *m,const char *cid,int who,const char *txt){
 memset(m,0,sizeof *m);snprintf(m->id,sizeof m->id,"900000000000%06u",++serial);
 set(m->channel_id,sizeof m->channel_id,cid);set(m->author_id,sizeof m->author_id,ids[who]);set(m->author,sizeof m->author,names[who]);set(m->avatar,sizeof m->avatar,avatars[who]);
 set(m->content,sizeof m->content,txt);snprintf(m->timestamp,sizeof m->timestamp,"2026-11-29T18:%02u:00.000Z",serial%60);
}
static void remember(const message *m){
 if(hn==80){memmove(history,history+1,79*sizeof *history);hn--;}history[hn++]=*m;
 if(!strcmp(store_open_channel(),m->channel_id))store_push_message(m);
}
static void msg(const char *cid,int who,const char *txt){message m;make(&m,cid,who,txt);remember(&m);}
static int find_msg(const char *mid){for(int i=0;i<hn;i++)if(!strcmp(history[i].id,mid))return i;return -1;}
static void seed_chat(const char *cid){
 for(int i=0;i<hn;i++)if(!strcmp(history[i].channel_id,cid))return;
 msg(cid,1,"Hey! Welcome to the PS Vita community.");
 msg(cid,2,"The entire interface runs on the Vita. Looks great!");
 msg(cid,0,"Testing the chat, voice controls and media playback today.");
 message m;make(&m,cid,3,"Check out the new favorites and notifications!");
 m.is_reply=true;m.type=19;set(m.reply_author,sizeof m.reply_author,"Alex Demo");set(m.reply_content,sizeof m.reply_content,"Testing the chat, voice controls and media playback today.");
 if(hn)set(m.reply_to_id,sizeof m.reply_to_id,history[hn-1].id);m.reaction_count=2;
 set(m.reactions[0].name,sizeof m.reactions[0].name,"💜");m.reactions[0].count=7;
 set(m.reactions[1].name,sizeof m.reactions[1].name,"👍");m.reactions[1].count=4;remember(&m);
 make(&m,cid,2,"Here is a screenshot from our homebrew showcase.");m.has_image=true;set(m.image_url,sizeof m.image_url,MURL "sample.jpg");m.img_w=480;m.img_h=272;remember(&m);
 make(&m,cid,4,"A short local video demo");m.has_video=true;m.has_file=true;set(m.file_name,sizeof m.file_name,"vita-demo.mp4");set(m.video_url,sizeof m.video_url,MURL "sample.mp4");m.file_size=180000;remember(&m);
 make(&m,cid,1,"Voice message");m.has_audio=true;m.has_file=true;set(m.file_name,sizeof m.file_name,"voice-demo.wav");set(m.video_url,sizeof m.video_url,MURL "sample.wav");m.file_size=96000;remember(&m);
 make(&m,cid,3,"");m.has_poll=true;set(m.poll_question,sizeof m.poll_question,"What should we play next?");m.poll_answer_count=3;m.poll_total=12;
 const char *ans[]={"Gravity Rush","Persona 4 Golden","LittleBigPlanet"};for(int i=0;i<3;i++){m.poll_answers[i].id=i+1;set(m.poll_answers[i].text,sizeof m.poll_answers[i].text,ans[i]);m.poll_answers[i].count=5-i;}remember(&m);
 make(&m,cid,4,"");m.has_embed=true;m.embed_color=0xfffa8c88;set(m.embed_title,sizeof m.embed_title,"ThePurpleChat | Offline showcase");set(m.embed_desc,sizeof m.embed_desc,"A fictional community for recording the real Vita interface. No Discord connection.");remember(&m);
 msg(cid,1,"Ready to record? Join the voice channel whenever you like.");
}
static void members_locked(const char *gid){store_members_begin(gid);store_add_member_group("ONLINE",3);for(int i=0;i<3;i++)store_add_member(names[i],ids[i],avatars[i],i==2?2:1);store_add_member_group("AWAY / OFFLINE",2);for(int i=3;i<5;i++)store_add_member(names[i],ids[i],avatars[i],i==3?3:0);}
static void guild_seed(const char *id,const char *name,const char *icon,int base){
 guild *g=store_add_guild(id,name,icon);if(!g)return;g->member_count=128;g->my_perms=~0ULL;g->premium_tier=2;g->premium_subscription_count=7;
 const char *cn[]={"WELCOME","announcements","general","screenshots","homebrew","suggestions","VOICE CHANNELS","Lounge","Gaming","Music"};
 int types[]={4,5,0,0,0,15,4,2,2,2};char cat[24]="";
 for(int i=0;i<10;i++){char ch[24];snprintf(ch,sizeof ch,"900000000000%06d",base+i);store_add_channel(g,ch,cn[i],types[i],i,types[i]==4?"":cat,"900000000000999999");if(types[i]==4)set(cat,sizeof cat,ch);}
 g->channels[2].unread=true;g->channels[2].mentions=2;
}
int gateway_start(const char *token,const char *ca){
 (void)token;(void)ca;store_lock();store_clear_guilds();store_clear_dms();store_friends_begin();
 for(int i=0;i<5;i++){store_user_cache(ids[i],names[i],avatars[i]);if(i)store_add_friend(names[i],ids[i],avatars[i]);store_set_presence(ids[i],i==4?0:i==3?3:i==2?2:1);}
 store_set_activity(P1,"Playing Gravity Rush");store_set_activity(P2,"Playing PS Vita");store_set_note(P1,"Fictional friend from the homebrew community.");
 guild_seed("900000000000000101","PS Vita Community",AV2,2000);guild_seed("900000000000000102","CangacoDev Lab",AV3,2100);guild_seed("900000000000000103","Retro Gaming",AV4,2200);
 store_add_dm(DM,"Luna",CH_DM,AV2,P1,"900000000000999999");store_add_dm("900000000000001002","Kai",CH_DM,AV3,P2,"900000000000999998");store_add_dm("900000000000001003","Maya",CH_DM,AV4,P3,"900000000000999997");store_add_dm(TEAM,"Vita Dev Team",CH_GROUP_DM,AV5,"","900000000000999996");
 channel *d=store_find_channel(DM);if(d){d->mentions=2;store_seed_dm_unread(d,3,true);}d=store_find_channel(TEAM);if(d)store_seed_dm_unread(d,5,true);
 members_locked("900000000000000101");store_set_ready(true);store_unlock();return 0;
}
void gateway_stop(void){}
bool gateway_auth_failed(void){return false;}
const char *gateway_status(void){return "Offline demo";}
void gateway_request_members(const char *gid,const char *cid){(void)cid;store_lock();members_locked(gid);store_unlock();}
void gateway_set_status(const char *status){store_lock();store_set_presence(store_me_id(),!strcmp(status,"online")?1:!strcmp(status,"idle")?2:!strcmp(status,"dnd")?3:0);store_unlock();}
void gateway_set_custom_status(const char *text){store_lock();store_set_activity(store_me_id(),text);store_unlock();}
void gateway_voice_update(const char *g,const char *c){(void)g;(void)c;}
void gateway_voice_set_muted(int muted){(void)muted;}
void gateway_voice_set_flags(int muted,int deafened){(void)muted;(void)deafened;}
static int send(const char *cid,const char *txt,const char *reply,int media){
 store_lock();seed_chat(cid);message m;make(&m,cid,0,txt);
 set(m.author,sizeof m.author,store_me_name());set(m.author_id,sizeof m.author_id,store_me_id());set(m.avatar,sizeof m.avatar,store_me_avatar());
 if(reply&&*reply){m.type=19;m.is_reply=true;set(m.reply_to_id,sizeof m.reply_to_id,reply);int k=find_msg(reply);if(k>=0){set(m.reply_author,sizeof m.reply_author,history[k].author);set(m.reply_content,sizeof m.reply_content,history[k].content);}}
 if(media==1){m.has_image=true;set(m.image_url,sizeof m.image_url,MURL "sample.jpg");m.img_w=480;m.img_h=272;}
 if(media==2||media==3){m.has_file=true;m.has_video=media==2;m.has_audio=media==3;set(m.file_name,sizeof m.file_name,media==2?"vita-demo.mp4":"voice-demo.wav");set(m.video_url,sizeof m.video_url,media==2?MURL "sample.mp4":MURL "sample.wav");m.file_size=96000;}
 remember(&m);store_unlock();return 200;
}

const char *discord_user_agent(void){return "ThePurpleChat Offline Demo";}
int discord_superprops_json(char *out, size_t cap){if(cap)set(out,cap,"{}");return 2;}
int discord_superprops_b64(char *out, size_t cap){if(cap)set(out,cap,"e30=");return 4;}
int discord_auth_preflight(const char *cacert_path, char *fingerprint, size_t fp_cap,
                           char *cookies, size_t ck_cap){if(fp_cap)fingerprint[0]=0;if(ck_cap)cookies[0]=0;return -1;}
int discord_get_me(const char *token, const char *cacert_path,
                   discord_user *user){memset(user,0,sizeof *user);int alt=token&&!strcmp(token,"demo-b");set(user->id,sizeof user->id,alt?P4:ME);set(user->username,sizeof user->username,alt?"noah_demo":"alex_demo");set(user->global_name,sizeof user->global_name,alt?"Noah Demo":"Alex Demo");set(user->avatar,sizeof user->avatar,alt?AV5:AV1);return 200;}
int discord_get_messages(const char *channel_id, const char *around_id,
                         const char *token, const char *cacert_path,unsigned generation){store_lock();if(generation==store_open_generation()&&!strcmp(channel_id,store_open_channel())){store_clear_messages();seed_chat(channel_id);store_clear_messages();for(int i=0;i<hn;i++)if(!strcmp(history[i].channel_id,channel_id))store_push_message(&history[i]);store_set_msg_loading(false);}store_unlock();return 200;}
int discord_get_messages_before(const char *channel_id, const char *before_id,
                                const char *token, const char *cacert_path,unsigned generation){return 0;}
int discord_ring_call(const char *channel_id,const char *token,const char *cacert_path){return 204;}
int discord_discover(const char *query,discord_discovery_guild *out,int cap,const char *token,const char *ca){if(cap<1)return 0;memset(out,0,sizeof *out);set(out->id,sizeof out->id,"900000000000000104");set(out->name,sizeof out->name,"Vita Creators");set(out->description,sizeof out->description,"Fictional local homebrew community");set(out->icon,sizeof out->icon,AV5);out->online=42;out->members=128;return 1;}
int discord_send_message(const char *channel_id, const char *content,
                         const char *token, const char *cacert_path){return send(channel_id,content,NULL,0);}
int discord_send_video(const char *channel_id,const char *file_path,
                       const char *token,const char *cacert_path,
                       discord_upload_progress progress){for(int i=0;i<=10;i++){if(progress)progress(i*100,1000);sceKernelDelayThread(160000);}return send(channel_id,"",NULL,2);}
int discord_send_file(const char *channel_id, const char *content,
                      const char *file_path, const char *token,
                      const char *cacert_path){return send(channel_id,content,NULL,1);}
int discord_send_bytes(const char *channel_id, const char *content,
                       const void *data, int len, const char *filename,
                       const char *token, const char *cacert_path){return send(channel_id,content,NULL,filename&&strstr(filename,".wav")?3:1);}
int discord_send_reply(const char *channel_id, const char *content,
                       const char *reply_to_id, const char *token,
                       const char *cacert_path){return send(channel_id,content,reply_to_id,0);}
int discord_edit_message(const char *channel_id, const char *message_id,
                         const char *content, const char *token,
                         const char *cacert_path){store_lock();int k=find_msg(message_id);if(k>=0){set(history[k].content,sizeof history[k].content,content);history[k].edited=true;}store_update_message(message_id,content);store_unlock();return 200;}
int discord_delete_message_api(const char *channel_id, const char *message_id,
                               const char *token, const char *cacert_path){store_lock();int k=find_msg(message_id);if(k>=0){memmove(history+k,history+k+1,(hn-k-1)*sizeof *history);hn--;}store_delete_message(message_id);store_unlock();return 204;}
int discord_react(const char *channel_id, const char *message_id,
                  const char *emoji, bool add, const char *token,
                  const char *cacert_path){store_lock();if(add)store_reaction_add(message_id,emoji,"",false,true);else store_reaction_remove(message_id,emoji,"",true);store_unlock();return 204;}
int discord_ack_message(const char *channel_id, const char *message_id,
                        const char *token, const char *cacert_path){return 204;}
int discord_get_user_profile(const char *user_id, const char *guild_id,
                             const char *token, const char *cacert_path,
                             char *bio, size_t bio_cap, unsigned *accent,
                             discord_profile_extra *extra){set(bio,bio_cap,"Homebrew enthusiast and retro gamer. Fictional demo profile.");if(accent)*accent=0x9b87f5;if(extra)memset(extra,0,sizeof *extra);return 200;}
int discord_set_bio(const char *bio, const char *token, const char *cacert_path){set(bio_text,sizeof bio_text,bio);return 200;}
int discord_set_global_name(const char *name, const char *token, const char *cacert_path){store_lock();char uid[24],av[40];set(uid,sizeof uid,store_me_id());set(av,sizeof av,store_me_avatar());store_set_me("alex_demo",name,uid,av);store_unlock();return 200;}
int discord_set_avatar(const char *file_path, const char *token, const char *cacert_path){return 200;}
int discord_create_poll(const char *channel_id,const char *question,const char answers[][56],int count,int hours,int multi,const char *token,const char *ca){store_lock();message m;make(&m,channel_id,0,"");m.has_poll=true;set(m.poll_question,sizeof m.poll_question,question);m.poll_answer_count=count>MAX_POLL_ANSWERS?MAX_POLL_ANSWERS:count;for(int i=0;i<m.poll_answer_count;i++){m.poll_answers[i].id=i+1;set(m.poll_answers[i].text,sizeof m.poll_answers[i].text,answers[i]);}remember(&m);store_unlock();return 200;}
int discord_poll_vote(const char *channel_id, const char *message_id, int answer_id,
                      const char *token, const char *cacert_path){store_lock();int n=0;message *ms=store_messages(&n);for(int i=0;i<n;i++)if(!strcmp(ms[i].id,message_id)){for(int a=0;a<ms[i].poll_answer_count;a++)if(ms[i].poll_answers[a].id==answer_id){if(!ms[i].poll_answers[a].me){ms[i].poll_answers[a].me=true;ms[i].poll_answers[a].count++;ms[i].poll_total++;}break;}int k=find_msg(message_id);if(k>=0)history[k]=ms[i];store_touch();break;}store_unlock();return 204;}
int discord_create_forum_post(const char *forum_id, const char *title,
                              const char *content, const char *tag_id,
                              const char *token, const char *cacert_path){return send(forum_id,content,NULL,0);}
int discord_get_forum_tags(const char *forum_id, char ids[][24], char names[][40],
                           int max, const char *token, const char *cacert_path){if(max<1)return 0;set(ids[0],24,"900000000000000300");set(names[0],40,"Showcase");return 1;}
int discord_pin_message(const char *channel_id, const char *message_id, int pin,
                        const char *token, const char *cacert_path){return 204;}
int discord_get_pins(const char *channel_id, message *out, int max,
                     const char *token, const char *cacert_path){store_lock();seed_chat(channel_id);int n=0;for(int i=0;i<hn&&n<max&&n<2;i++)if(!strcmp(history[i].channel_id,channel_id))out[n++]=history[i];store_unlock();return n;}
int discord_get_active_threads(const char *guild_id, const char *parent_id,
                               channel *out, int max, const char *token,
                               const char *cacert_path){if(max<1)return 0;memset(out,0,sizeof *out);set(out->id,sizeof out->id,"900000000000003001");set(out->parent_id,sizeof out->parent_id,parent_id);set(out->name,sizeof out->name,"Vita showcase thread");out->type=CH_PUBLIC_THREAD;return 1;}
int discord_search_messages(int guild_scope, const char *scope_id, const char *query,
                            message *out, int max, const char *token,
                            const char *cacert_path){store_lock();int n=0;for(int i=0;i<hn&&n<max;i++)if((guild_scope||!strcmp(scope_id,history[i].channel_id))&&(!query[0]||strstr(history[i].content,query)))out[n++]=history[i];store_unlock();return n;}
int discord_get_relationships(discord_relationship *out, int max,
                              const char *token, const char *cacert_path){int n=0;for(int i=1;i<5&&n<max;i++){memset(&out[n],0,sizeof *out);set(out[n].id,sizeof out[n].id,ids[i]);set(out[n].name,sizeof out[n].name,names[i]);set(out[n].username,sizeof out[n].username,names[i]);set(out[n].avatar,sizeof out[n].avatar,avatars[i]);out[n++].type=1;}return n;}
int discord_friend_add(const char *username, const char *token, const char *cacert_path){return 204;}
int discord_friend_accept(const char *user_id, const char *token, const char *cacert_path){return 204;}
int discord_friend_remove(const char *user_id, const char *token, const char *cacert_path){return 204;}
int discord_friend_block(const char *user_id, const char *token, const char *cacert_path){store_lock();store_set_blocked(user_id,true);store_unlock();return 204;}
int discord_set_note(const char *user_id, const char *note,
                     const char *token, const char *cacert_path){store_lock();store_set_note(user_id,note);store_unlock();return 204;}
int discord_join_invite(const char *code, const char *token, const char *cacert_path){store_lock();guild_seed("900000000000000104","Vita Creators",AV5,2300);store_unlock();return 200;}
int discord_leave_guild(const char *guild_id, const char *token, const char *cacert_path){store_lock();store_remove_guild(guild_id);store_unlock();return 204;}
int discord_create_group_dm(const char recipients[][24],int count,char *out,size_t cap,const char *token,const char *ca){set(out,cap,"900000000000001005");store_lock();store_add_dm(out,"New Demo Group",CH_GROUP_DM,AV5,"","");store_unlock();return 200;}
int discord_open_dm(const char *recipient_id, char *out, size_t cap,
                    const char *token, const char *cacert_path){const char *c=!strcmp(recipient_id,P1)?DM:!strcmp(recipient_id,P2)?"900000000000001002":!strcmp(recipient_id,P3)?"900000000000001003":"900000000000001006";set(out,cap,c);store_lock();if(!store_find_channel(c))store_add_dm(c,"Noah",CH_DM,AV5,recipient_id,"");store_unlock();return 200;}
int discord_set_guild_muted(const char *guild_id, int muted,
                            const char *token, const char *cacert_path){return 204;}
int discord_create_invite(const char *channel_id, char *out_code, size_t cap,
                          const char *token, const char *cacert_path){set(out_code,cap,"DEMO-ONLY");return 200;}
int discord_kick_member(const char *guild_id, const char *user_id,
                        const char *token, const char *cacert_path){return 204;}
int discord_ban_member(const char *guild_id, const char *user_id,
                       const char *token, const char *cacert_path){return 204;}
int discord_timeout_member(const char *guild_id, const char *user_id,
                           const char *iso_until, const char *token, const char *cacert_path){return 204;}
int discord_member_role(const char *guild_id, const char *user_id, const char *role_id,
                        int add, const char *token, const char *cacert_path){return 204;}
int discord_create_guild(const char *name, const char *token, const char *cacert_path){store_lock();guild_seed("900000000000000105",name,AV1,2400);store_unlock();return 201;}
int discord_get_invite(const char *code, discord_invite *out,
                       const char *token, const char *cacert_path){memset(out,0,sizeof *out);set(out->code,sizeof out->code,"DEMO-ONLY");set(out->guild_id,sizeof out->guild_id,"900000000000000104");set(out->name,sizeof out->name,"Vita Creators");out->members=128;out->online=42;return 200;}
int discord_create_thread(const char *channel_id, const char *message_id,
                          const char *name, const char *token, const char *cacert_path){store_lock();int n=0;guild *gs=store_guilds(&n);for(int i=0;i<n;i++){for(int j=0;j<gs[i].channel_count;j++)if(!strcmp(gs[i].channels[j].id,channel_id)){store_add_channel(&gs[i],"900000000000003001",name,CH_PUBLIC_THREAD,50,channel_id,"");break;}}store_unlock();return 201;}
int discord_crosspost(const char *channel_id, const char *message_id,
                      const char *token, const char *cacert_path){return 200;}
int discord_forward_message(const char *to_channel_id, const char *from_channel_id,
                            const char *message_id, const char *token,
                            const char *cacert_path){store_lock();int k=find_msg(message_id);char text[2048];set(text,sizeof text,k>=0?history[k].content:"Forwarded demo message");store_unlock();return send(to_channel_id,text,NULL,0);}
void discord_json_to_message(json_t *m, message *out){memset(out,0,sizeof *out);}
void discord_call_summary(message *out,const char *ended_timestamp,int ended){out->call_ended=ended!=0;}
void discord_call_participants(message *out,json_t *call){(void)out;(void)call;}

void demo_notification(void){store_lock();const char *c=strcmp(store_open_channel(),DM)?DM:"900000000000001002";message m;make(&m,c,!strcmp(c,DM)?1:2,"Hey! Ready for the Vita showcase?");remember(&m);store_bump_unread(c,m.id,true);store_notice_set(c,m.id,m.author,m.content);store_unlock();}
