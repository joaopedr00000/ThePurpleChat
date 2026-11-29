#ifndef CORDLESS_UI_INLINEKBD_H
#define CORDLESS_UI_INLINEKBD_H

#include <stdbool.h>

// Inline (bottom-half) software keyboard via libime: renders only the keyboard
// panel while the app keeps drawing its own UI. Open, pump each frame, close.

// Open with an initial UTF-8 string. Returns false on failure.
bool inlinekbd_open(const char *initial_utf8);
bool inlinekbd_open_system(const char *initial_utf8);
bool inlinekbd_open_login(const char *initial_utf8,bool secret,int limit);
void inlinekbd_wipe(void); // call after copying credentials, once closed
bool inlinekbd_system_modal(void);

// Pump once per frame on the render thread, after end_drawing + swap. Returns
// 0 active, 1 Enter/Send pressed (read inlinekbd_text()), -1 closed/cancelled.
int  inlinekbd_pump(void);
void inlinekbd_request_finish(int commit); // nonblocking; pump until closed
// Pump fallback CommonDialog before swapping the framebuffer.
void inlinekbd_present(void);
bool inlinekbd_active(void);
void inlinekbd_enable_formatting(void);
int inlinekbd_format_input(unsigned pressed,unsigned held);
void inlinekbd_format_touch(int x,int y);

const char *inlinekbd_text(void);  // current UTF-8 text
void        inlinekbd_close(void);  // force close (idempotent)

// Draw the floating composer box (dim backdrop, rounded panel, live text);
// `header` labels the box. Call inside a draw frame. No-op when not open.
void        inlinekbd_draw(const char *header);

#endif  // CORDLESS_UI_INLINEKBD_H
