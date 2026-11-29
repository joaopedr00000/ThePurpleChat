#ifndef VD_RECORD_H
#define VD_RECORD_H
// Returns a user-confirmed WAV attachment; caller owns the buffer.
int record_voice_attachment(unsigned char **data,int *len);
#endif
