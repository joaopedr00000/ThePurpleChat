#ifndef CORDLESS_TLS_HTTPS_GET_H
#define CORDLESS_TLS_HTTPS_GET_H

#include <stddef.h>  // size_t

// HTTPS GET over mbedTLS: follows redirects, malloc's the body into *out (caller
// frees) on 200. Returns 0 on success, <0 on error. Serialize with net_lock.
int https_get_mbedtls(const char *url, const char *cacert_path,
                      unsigned char **out, int *out_len, long *http_code,
                      int max_bytes);

// General HTTPS request over mbedTLS (Host/Content-Length/Connection auto-added).
// Returns 0 if a response arrived (any status), <0 on failure; *out malloc'd, caller frees.
int https_request(const char *method, const char *url, const char *cacert_path,
                  const char *const *headers, const unsigned char *body, int body_len,
                  unsigned char **out, int *out_len, long *http_code, int max_bytes);

// Like https_request, but fills `cookie_jar` (a zeroed buffer, cap `cookie_cap`) with
// the Set-Cookie name=value pairs "; "-joined into a ready-to-send Cookie header.
int https_request_cookies(const char *method, const char *url, const char *cacert_path,
                          const char *const *headers, const unsigned char *body, int body_len,
                          unsigned char **out, int *out_len, long *http_code, int max_bytes,
                          char *cookie_jar, size_t cookie_cap);

// Streaming request body. Reader returns bytes read, or <=0 on failure.
typedef int (*https_body_reader)(void *ctx,unsigned char *buf,int capacity);
typedef void (*https_body_progress)(void *ctx,int sent,int total);
int https_request_stream(const char *method,const char *url,const char *ca,
                         const char *const *headers,int body_len,
                         https_body_reader reader,https_body_progress progress,void *ctx,
                         long *http_code,int max_bytes);

// Dedicated release transport: authenticated HTTPS, bounded GitHub redirects,
// progress and cancellation. Callback returns nonzero to continue.
typedef int (*https_update_progress)(int received,int total);
int https_get_update(const char *url,const char *ca,unsigned char **out,int *len,int max_bytes,https_update_progress progress);
/* Bounded original attachment download, with no auth headers or redirects.
 * The sink returns nonzero on success; progress returns nonzero to continue. */
typedef int (*https_file_sink)(void *ctx,const unsigned char *data,int len);
typedef int (*https_file_progress)(void *ctx,int received,int total);
int https_get_attachment(const char *url,const char *ca,int expected,
                         https_file_sink sink,https_file_progress progress,void *ctx,long *http_code);
#endif  // CORDLESS_TLS_HTTPS_GET_H
