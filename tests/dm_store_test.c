#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "model/store.h"
int main(void){
 store_init();store_lock();
 store_add_dm("100","first",CH_DM,"a","200","300");
 store_bump_unread("100","300",false);
 bool partial=false;channel *c=store_find_channel("100");assert(c&&store_dm_badge(c,&partial)==1);
 store_bump_unread("100","300",false);assert(store_dm_badge(c,&partial)==1);
 store_add_dm("100","renamed",CH_DM,NULL,NULL,"299");
 int n=0;store_dms(&n);assert(n==1&&!strcmp(c->name,"renamed")&&!strcmp(c->last_message_id,"300")&&store_dm_badge(c,&partial)==1);
 store_add_dm("101","second",CH_GROUP_DM,"","201","301");store_bump_unread("101","302",false);
 store_add_dm("101",NULL,CH_GROUP_DM,NULL,NULL,"303");store_bump_unread("101","303",false);store_bump_unread("101","303",false);
 assert(store_dm_badge(store_find_channel("101"),&partial)==2&&store_total_dm_badge(&partial)==3);
 store_remove_dm("100");c=store_find_channel("101");assert(c&&store_dm_badge(c,&partial)==2);
 store_mark_read("101");store_bump_unread("101","302",false);assert(!c->unread);
 store_add_dm("102",NULL,CH_DM,NULL,NULL,NULL);store_bump_unread("102","400",false);assert(store_find_channel("102")->unread);
 store_clear_dms();for(int i=0;i<MAX_DMS;i++){char id[24];snprintf(id,sizeof id,"%d",1000+i);store_add_dm(id,NULL,CH_DM,NULL,NULL,NULL);}
 store_set_open_channel("1000");store_add_dm("9999","new",CH_DM,NULL,NULL,"9999");assert(store_find_channel("1000")&&store_find_channel("9999")&&!store_find_channel("1001"));
 store_unlock();return 0;
}
