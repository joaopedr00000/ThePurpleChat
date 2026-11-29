#ifndef TPC_LOG_FORMAT_H
#define TPC_LOG_FORMAT_H
#include <stdarg.h>
#include <stddef.h>
/* Only numeric formatting is permitted. String/pointer/character arguments
   are never evaluated by the logger. Formats must be source literals. */
void log_format(char *out,size_t cap,const char *fmt,va_list ap);
#endif
