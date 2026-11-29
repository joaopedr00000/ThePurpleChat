#ifndef VD_UPDATER_H
#define VD_UPDATER_H
typedef enum { UP_IDLE,UP_CHECKING,UP_DOWNLOADING,UP_VERIFYING,UP_READY,UP_CURRENT,UP_FAILED,UP_MANUAL,UP_CANCELLED } update_state;
int update_recover_startup(void); // before graphics or workers
void update_confirm_boot(void); // after first rendered frame
void update_start(const char *ca);
update_state update_poll(int *percent);
void update_cancel(void);
void update_commit(void); // after shutdown; does not return on successful restart
#endif
