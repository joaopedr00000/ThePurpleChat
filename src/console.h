#ifndef CORDLESS_CONSOLE_H
#define CORDLESS_CONSOLE_H
#include <vita2d.h>
#ifdef __cplusplus
extern "C" {
#endif
void console_init(vita2d_pgf *font);
void console_pump(void);
int console_io_error(void);
int console_io_stage(void);
int console_writer_error(void);
unsigned console_written_bytes(void);
void console_current_name(char *out,unsigned cap);
void console_export_name(char *out,unsigned cap);
void console_logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void console_dbgf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void console_set_verbose(int on);
int console_verbose(void);
int console_perf_logging(void);
void console_set_perf_logging(int on);
/* Requests are processed by the writer or main-loop fallback. 0 idle, 1 pending,
   2 completed, -1 failed. Export is local; never uploaded automatically. */
int console_request_export(void);
int console_request_clear(void);
int console_request_status(void);
void console_draw(void);
#ifdef __cplusplus
}
#endif
#ifndef CONSOLE_IMPLEMENTATION
/* Reject runtime-provided formats, even when they contain no % conversion.
   Source string arguments are omitted by log_format as a second safeguard. */
#define console_logf(fmt,...) console_logf(__builtin_constant_p(fmt)?(fmt):"[log] dynamic format omitted", ##__VA_ARGS__)
#define console_dbgf(fmt,...) console_dbgf(__builtin_constant_p(fmt)?(fmt):"[log] dynamic format omitted", ##__VA_ARGS__)
#endif
#endif
