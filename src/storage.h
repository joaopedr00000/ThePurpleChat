#ifndef TPC_STORAGE_H
#define TPC_STORAGE_H
#include <stdbool.h>
/* Prepare the new app directories only. Never touch legacy app data. */
bool storage_prepare(void);
#endif
