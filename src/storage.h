#ifndef TPC_STORAGE_H
#define TPC_STORAGE_H
#include <stdbool.h>
/* Prepare only this app's directories and perform the explicitly requested
   one-time legacy reset, before opening credentials or starting workers. */
bool storage_prepare(void);
#endif
