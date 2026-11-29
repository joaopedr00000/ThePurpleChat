#ifndef VD_PRIVATEFILE_H
#define VD_PRIVATEFILE_H
#include <stdbool.h>
#include <stddef.h>
/* Authenticated local file, bound to its path and to the supplied scoped key.
 * read: 1 success, 0 missing, -1 corrupt/IO error. Caller owns returned buffer. */
int privatefile_read(const char *path,const unsigned char key[32],size_t max,unsigned char **out,size_t *n);
bool privatefile_write(const char *path,const unsigned char key[32],const unsigned char *data,size_t n);
#endif
