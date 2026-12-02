#include "model/settings.h"
#include "ui/inlinekbd.h"
#include "util/clipboard.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include "console.h"

#include <string.h>
#include <stdint.h>
#include <stdio.h>

#include <vita2d.h>
#include <psp2/libime.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/sysmodule.h>

// <= SCE_IME_MAX_TEXT_LENGTH (2048); Discord's message cap is 2000.
#define IME_MAXLEN 2000

// Kept alive for the whole session; libime writes into them asynchronously.
// The initial and input buffers are distinct.
static uint8_t    s_work[SCE_IME_WORK_BUFFER_SIZE] __attribute__((aligned(4)));
static SceWChar16 s_initial[IME_MAXLEN + 1];
static SceWChar16 s_text16[IME_MAXLEN + 1];
static char       s_text8[(IME_MAXLEN + 1) * 4];

static bool s_open;
static bool s_secret,s_format;
static int s_format_sel,s_format_y=-1;
static int s_caret_units,s_paste_ticks,s_paste_status;
static const char *const format_mark[]={"**","*","__","~~","`","||"};
static const char *const format_label[]={"B","I","U","S","Code","Spoiler"};
static int s_limit=IME_MAXLEN;
static bool s_dialog;
static int s_pending_dialog;
static bool s_abort;
static bool s_done;
static bool s_committed;
static bool s_inline_live;
static int s_close_result,s_close_attempts;
static int s_dialog_abort_ticks;
static int  s_caret_tick;  // drives the blinking caret in inlinekbd_draw
static int  s_caret_byte;  // caret position as a byte offset into s_text8
static int  s_kbd_top;  // keyboard panel top (screen y) from CHANGE_SIZE; 0=unknown

// UTF-16 -> UTF-8 (surrogate-pair aware).
static void utf16_to_utf8(const SceWChar16 *src, uint8_t *dst)
{
    for(int i=0;i<IME_MAXLEN && src[i];i++){
        uint32_t cp=src[i];
        if(cp>=0xd800&&cp<=0xdbff&&i+1<IME_MAXLEN&&src[i+1]>=0xdc00&&src[i+1]<=0xdfff){
            cp=0x10000+((cp-0xd800)<<10)+(src[++i]-0xdc00);
        }else if(cp>=0xd800&&cp<=0xdfff)cp=0xfffd;
        if(cp<0x80)*dst++=cp;
        else if(cp<0x800){*dst++=0xc0|(cp>>6);*dst++=0x80|(cp&63);}
        else if(cp<0x10000){*dst++=0xe0|(cp>>12);*dst++=0x80|((cp>>6)&63);*dst++=0x80|(cp&63);}
        else {*dst++=0xf0|(cp>>18);*dst++=0x80|((cp>>12)&63);*dst++=0x80|((cp>>6)&63);*dst++=0x80|(cp&63);}
    }
    *dst=0;
}

static void utf8_to_utf16(const uint8_t *src, SceWChar16 *dst)
{
    size_t n = 0;
    while (*src && n < IME_MAXLEN) {
        uint32_t cp = *src++;
        unsigned extra = 0;
        uint32_t minimum = 0;
        if (cp < 0x80) {}
        else if (cp >= 0xC2 && cp <= 0xDF) { cp &= 31; extra = 1; minimum = 0x80; }
        else if (cp >= 0xE0 && cp <= 0xEF) { cp &= 15; extra = 2; minimum = 0x800; }
        else if (cp >= 0xF0 && cp <= 0xF4) { cp &= 7; extra = 3; minimum = 0x10000; }
        else cp = 0xFFFD;
        for (unsigned i = 0; i < extra; i++) {
            if ((*src & 0xC0) != 0x80) { cp = 0xFFFD; minimum = 0; break; }
            cp = (cp << 6) | (*src++ & 63);
        }
        if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
        if (cp > 0xFFFF) {
            if (n + 2 > IME_MAXLEN) break;
            cp -= 0x10000; dst[n++] = 0xD800 | (cp >> 10);
            dst[n++] = 0xDC00 | (cp & 1023);
        } else dst[n++] = (SceWChar16)cp;
    }
    dst[n] = 0;
}

static bool dialog_open(void)
{
    SceImeDialogParam p;
    sceImeDialogParamInit(&p);
    p.supportedLanguages = 0;
    p.languagesForced = SCE_FALSE;
    p.type = SCE_IME_TYPE_DEFAULT;
    p.textBoxMode = s_secret?SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD:SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    p.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    p.title = (const SceWChar16 *)u"Discord";
    p.maxTextLength = s_limit;
    p.initialText = s_initial;
    p.inputTextBuffer = s_text16;
    int r = sceImeDialogInit(&p);
    console_logf("[ime] fallback dialog init 0x%08X", (unsigned)r);
    if (r < 0) return false;
    s_dialog = s_open = true;
    return true;
}

void inlinekbd_present(void)
{
    if (s_dialog && s_open) { vita2d_common_dialog_update(); vita2d_wait_rendering_done(); }
}

// UTF-8 byte length of the first `units` UTF-16 code units of `s`. Maps the
// caret index (UTF-16 units) to a byte offset in the UTF-8 text.
static int u16_prefix_bytes(const SceWChar16 *s, int units)
{
    int bytes = 0;
    if(units>IME_MAXLEN)units=IME_MAXLEN;
    for (int i = 0; i < units && s[i]; i++) {
        SceWChar16 c = s[i];
        if ((c & 0xFC00) == 0xD800 && i + 1 < units && (s[i + 1] & 0xFC00) == 0xDC00) {
            bytes += 4; i++;  // surrogate pair: 2 units, 4 bytes
        } else if (c < 0x80)  bytes += 1;
        else if (c < 0x800)   bytes += 2;
        else                  bytes += 3;
    }
    return bytes;
}

// Event handler; fires synchronously from inside sceImeUpdate() on the same
// thread. Reads state and sets flags.
static void ime_handler(void *arg, const SceImeEventData *e)
{
    (void)arg;
    switch (e->id) {
    case SCE_IME_EVENT_UPDATE_TEXT:
        utf16_to_utf8(s_text16, (uint8_t *)s_text8);  // whole buffer -> UTF-8 view
        s_caret_units=(int)e->param.text.caretIndex;
        s_caret_byte = u16_prefix_bytes(s_text16, s_caret_units);
        break;
    case SCE_IME_EVENT_UPDATE_CARET:  // arrow keys move the caret
        s_caret_units=(int)e->param.caretIndex;
        s_caret_byte = u16_prefix_bytes(s_text16, s_caret_units);
        break;
    case SCE_IME_EVENT_CHANGE_SIZE:  // keyboard panel geometry
        s_kbd_top = (int)e->param.rect.y;
        break;
    case SCE_IME_EVENT_PRESS_ENTER:
        s_committed = true;  s_done = true;
        break;
    case SCE_IME_EVENT_PRESS_CLOSE:
        s_committed = false; s_done = true;
        break;
    default:
        break;
    }
}

static bool open_mode(const char *initial_utf8,bool system,bool secret,int limit)
{
    if (s_open) return false;
    s_format=false;s_format_sel=0;s_format_y=-1;s_secret=secret;s_limit=limit>0&&limit<=IME_MAXLEN?limit:IME_MAXLEN;
    sceSysmoduleLoadModule(SCE_SYSMODULE_IME);

    s_done = s_committed = false;
    s_dialog = false; s_pending_dialog=0; s_abort=false;
    s_inline_live=false;s_close_result=s_close_attempts=s_dialog_abort_ticks=0;
    s_caret_tick = 0;
    s_kbd_top = 0;  // re-learned via CHANGE_SIZE
    memset(s_initial,0,sizeof s_initial);
    memset(s_text16,0,sizeof s_text16);
    if (initial_utf8 && initial_utf8[0]) utf8_to_utf16((const uint8_t *)initial_utf8, s_initial);
    memcpy(s_text16, s_initial, sizeof s_text16);
    if (s_initial[0]) utf16_to_utf8(s_initial, (uint8_t *)s_text8);  // seed the UTF-8 view with the draft
    else s_text8[0] = 0;
    s_caret_byte = (int)strlen(s_text8);  // caret starts at the end of the draft
    s_caret_units=0;while(s_caret_units<s_limit&&s_text16[s_caret_units])s_caret_units++;
    s_paste_ticks=s_paste_status=0;

    SceImeParam p;
    sceImeParamInit(&p);  // sets sdkVersion
    p.supportedLanguages = 0;  // all languages
    p.languagesForced    = SCE_FALSE;
    p.type               = SCE_IME_TYPE_DEFAULT;
    p.option             = SCE_IME_OPTION_NO_ASSISTANCE|(secret?SCE_IME_OPTION_NO_AUTO_CAPITALIZATION:0);  // compact keyboard, no predictive bar
    p.work               = s_work;
    p.arg                = NULL;
    p.handler            = ime_handler;
    p.filter             = NULL;
    p.initialText        = s_initial;  // distinct from inputTextBuffer
    p.maxTextLength      = s_limit;
    p.inputTextBuffer    = s_text16;
    p.enterLabel         = SCE_IME_ENTER_LABEL_SEND;

    vita2d_wait_rendering_done();
    if(system)return dialog_open();
    int r=sceImeOpen(&p);
    console_logf("[ime] inline open 0x%08X",(unsigned)r);
    s_open=true;
    if(r>=0)s_inline_live=true;
    else if((uint32_t)r==(uint32_t)SCE_IME_ERROR_ALREADY_OPENED){s_inline_live=true;s_close_result=-2;} // close stale native instance before fallback
    else s_pending_dialog=3;
    return true;
}

bool inlinekbd_open(const char *initial_utf8){return open_mode(initial_utf8,false,false,IME_MAXLEN);}
bool inlinekbd_open_system(const char *initial_utf8){return open_mode(initial_utf8,true,false,IME_MAXLEN);}
bool inlinekbd_open_login(const char *initial_utf8,bool secret,int limit){return open_mode(initial_utf8,false,secret,limit);}
void inlinekbd_wipe(void){if(s_open)return;volatile uint8_t *a=(volatile uint8_t*)s_initial,*b=(volatile uint8_t*)s_text16,*c=(volatile uint8_t*)s_text8,*w=(volatile uint8_t*)s_work;for(size_t i=0;i<sizeof s_initial;i++)a[i]=0;for(size_t i=0;i<sizeof s_text16;i++)b[i]=0;for(size_t i=0;i<sizeof s_text8;i++)c[i]=0;for(size_t i=0;i<sizeof s_work;i++)w[i]=0;s_secret=false;s_caret_byte=0;}
bool inlinekbd_system_modal(void){return s_dialog||s_pending_dialog>0;}

// Finish only after the native keyboard has actually closed. A failed update
// must not create a second IME while the first one is still alive.
static int finish_inline(void)
{
    vita2d_wait_rendering_done();
    int rc=sceImeClose();
    if(rc>=0||(uint32_t)rc==(uint32_t)SCE_IME_ERROR_NOT_OPENED){
        int result=s_close_result;
        utf16_to_utf8(s_text16,(uint8_t *)s_text8);
        console_logf("[ime] close rc=0x%08X result=%d",(unsigned)rc,result);
        s_inline_live=false;s_close_result=0;s_close_attempts=0;
        s_done=s_committed=false;
        if(result==-2){memcpy(s_initial,s_text16,sizeof s_initial);s_pending_dialog=3;return 0;}
        s_open=false;return result;
    }
    if((++s_close_attempts%30)==1)console_logf("[ime] close retry rc=0x%08X",(unsigned)rc);
    // Allow libime to process its outstanding requests before retrying next frame.
    int ur=sceImeUpdate();
    if((uint32_t)ur==(uint32_t)SCE_IME_ERROR_NOT_OPENED){
        int result=s_close_result;
        utf16_to_utf8(s_text16,(uint8_t *)s_text8);
        s_inline_live=false;s_close_result=0;s_close_attempts=0;
        s_done=s_committed=false;
        if(result==-2){memcpy(s_initial,s_text16,sizeof s_initial);s_pending_dialog=3;return 0;}
        s_open=false;return result;
    }
    return 0;
}
void inlinekbd_request_finish(int commit)
{
    if(!s_open)return;
    if(s_pending_dialog){s_pending_dialog=0;s_open=false;return;}
    if(s_dialog){
        if(!commit&&!s_abort){s_abort=true;s_dialog_abort_ticks=0;sceImeDialogAbort();}
        return;
    }
    if(s_close_result){
        // A later button must not change an already accepted Send into Cancel.
        // It can still cancel an automatic fallback that has not opened yet.
        if(!commit&&s_close_result==-2)s_close_result=-1;
        return;
    }
    if(commit)utf16_to_utf8(s_text16,(uint8_t*)s_text8);
    s_close_result=commit?1:-1;
}
int inlinekbd_pump(void)
{
    if(!s_open)return -1;
    if(s_close_result&&s_inline_live)return finish_inline();
    if(s_pending_dialog){
        if(--s_pending_dialog>0)return 0;
        vita2d_wait_rendering_done();
        s_open=false;
        return dialog_open()?0:-1;
    }
    if(s_dialog){
        int status=sceImeDialogGetStatus();
        if(status==SCE_COMMON_DIALOG_STATUS_NONE){
            utf16_to_utf8(s_text16,(uint8_t *)s_text8);
            s_open=s_dialog=false;return -1;
        }
        if(status!=SCE_COMMON_DIALOG_STATUS_FINISHED){
            if(s_abort&&++s_dialog_abort_ticks%30==0)sceImeDialogAbort();
            return 0;
        }
        SceImeDialogResult result={0};
        int r=sceImeDialogGetResult(&result);
        bool ok=!s_abort&&r>=0&&result.button==SCE_IME_DIALOG_BUTTON_ENTER;
        utf16_to_utf8(s_text16,(uint8_t*)s_text8);
        vita2d_wait_rendering_done();
        int tr=sceImeDialogTerm();
        if(tr<0&&sceImeDialogGetStatus()!=SCE_COMMON_DIALOG_STATUS_NONE){
            if((++s_dialog_abort_ticks%30)==1)console_logf("[ime] dialog term retry 0x%08X",(unsigned)tr);
            return 0;
        }
        console_logf("[ime] dialog finished result=%d term=0x%08X",ok,(unsigned)tr);
        s_open=s_dialog=false;return ok?1:-1;
    }
    int update=sceImeUpdate();
    if(s_done){
        inlinekbd_request_finish(s_committed);return finish_inline();
    }
    if(update<0){
        console_logf("[ime] update failed 0x%08X",(unsigned)update);
        if((uint32_t)update==(uint32_t)SCE_IME_ERROR_NOT_OPENED){
            utf16_to_utf8(s_text16,(uint8_t *)s_text8);
            s_inline_live=false;s_open=false;return -1;
        }
        memcpy(s_initial,s_text16,sizeof s_initial);
        s_close_result=-2;return finish_inline();
    }
    return 0;
}
void inlinekbd_enable_formatting(void){if(s_open&&!s_secret)s_format=true;}
static void apply_paste(void){
    if(!s_format||s_secret||!s_inline_live||s_dialog||s_close_result)return;
    int n=0;while(n<s_limit&&s_text16[n])n++;
    int at=s_caret_units<0?0:s_caret_units>n?n:s_caret_units,new_at=at;
    SceWChar16 text[IME_MAXLEN+1];memcpy(text,s_text16,(size_t)(n+1)*sizeof *text);
    int added=clipboard_insert_local(text,n,at,s_limit,&new_at);
    s_paste_ticks=150;s_paste_status=added;
    if(added<=0)return;
    int rc=sceImeSetText(text,n+added);
    if(rc<0){s_paste_status=-1;console_logf("[ime] paste set text failed 0x%08x",(unsigned)rc);return;}
    memcpy(s_text16,text,(size_t)(n+added+1)*sizeof *text);utf16_to_utf8(s_text16,(uint8_t*)s_text8);
    SceImeCaret caret={0};caret.index=new_at;
    int cr=sceImeSetCaret(&caret);s_caret_units=new_at;s_caret_byte=u16_prefix_bytes(s_text16,new_at);
    if(cr<0)console_logf("[ime] paste caret failed 0x%08x",(unsigned)cr);
}
static void apply_format(int fmt){
    if(!s_format||!s_inline_live||s_dialog||s_close_result||fmt<0||fmt>=7)return;
    if(fmt==6){apply_paste();return;}
    int n=0;while(n<s_limit&&s_text16[n])n++;
    int mark=(int)strlen(format_mark[fmt]);if(n+2*mark>s_limit)return;
    SceWChar16 text[IME_MAXLEN+1];for(int i=0;i<mark;i++)text[i]=(unsigned char)format_mark[fmt][i];
    memcpy(text+mark,s_text16,n*sizeof *text);
    for(int i=0;i<mark;i++)text[mark+n+i]=(unsigned char)format_mark[fmt][i];text[n+2*mark]=0;
    int rc=sceImeSetText(text,n+2*mark);
    if(rc<0){console_logf("[ime] format set text failed 0x%08x",(unsigned)rc);return;}
    memcpy(s_text16,text,(n+2*mark+1)*sizeof *text);utf16_to_utf8(s_text16,(uint8_t*)s_text8);
    SceImeCaret caret={0};caret.index=n+mark;int cr=sceImeSetCaret(&caret);s_caret_units=(int)caret.index;s_caret_byte=u16_prefix_bytes(s_text16,s_caret_units);
    if(cr<0)console_logf("[ime] format caret failed 0x%08x",(unsigned)cr);
}
int inlinekbd_format_input(unsigned pressed,unsigned held){
    if(!s_format||!s_inline_live||s_dialog||s_close_result||!(pressed&SCE_CTRL_START))return 0;
    if(held&SCE_CTRL_LTRIGGER){s_format_sel=(s_format_sel+1)%7;return 1;}
    if(held&SCE_CTRL_RTRIGGER){apply_format(s_format_sel);return 1;}
    return 0;
}
void inlinekbd_format_touch(int x,int y){
    if(!s_format||s_close_result||s_format_y<0||y<s_format_y||y>=s_format_y+25||x<40||x>=40+7*92)return;
    s_format_sel=(x-40)/92;apply_format(s_format_sel);
}
const char *inlinekbd_text(void){return s_text8;}
bool inlinekbd_active(void){return s_open;}
void inlinekbd_close(void){inlinekbd_request_finish(0);}


#define KB_MAXLINES 128  // cap on total wrapped lines

// Char-wrap s_text8 to `maxw` px and draw a `maxlines`-tall window bottom-
// anchored at `y_bottom`. The window follows the caret; placeholder when empty.
static void draw_live_text(int x, int y_bottom, int maxw, int size,
                           int line_h, int maxlines)
{
    if (maxlines < 1) maxlines = 1;

    const char *t = s_text8;
    int total = (int)strlen(t);

    // Wrap into line spans [start,len) over the original text.
    static struct { int start, len; } L[KB_MAXLINES];
    int nL = 0, ls = 0, last_space = -1;
    for (int i = 0; t[i] && nL < KB_MAXLINES - 1; ) {
        unsigned char c = (unsigned char)t[i];
        int cl = (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;

        if (c == '\n') { L[nL].start = ls; L[nL].len = i - ls; nL++; i++; ls = i; last_space = -1; continue; }

        int seglen = (i + cl) - ls;
        int over = 0;
        if (i > ls) {
            char tmp[384];
            if (seglen >= (int)sizeof(tmp)) over = 1;
            else { memcpy(tmp, t + ls, seglen); tmp[seglen] = 0; over = ui_text_w(size, tmp) > maxw; }
        }
        if (over) {  // break before this codepoint
            if (last_space > ls) {  // at the last word boundary
                L[nL].start = ls; L[nL].len = last_space - ls; nL++;
                ls = last_space + 1;  // skip the space
            } else {  // one long token: hard char break
                L[nL].start = ls; L[nL].len = i - ls; nL++;
                ls = i;
            }
            last_space = -1;
            continue;  // re-measure this codepoint on the new line
        }
        if (c == ' ') last_space = i;
        i += cl;
    }
    L[nL].start = ls; L[nL].len = total - ls; nL++;  // trailing (caret) line

    int caret = s_caret_byte;
    if (caret < 0) caret = 0;
    if (caret > total) caret = total;

    int caret_line = nL - 1;
    for (int k = 0; k < nL; k++)
        if (caret >= L[k].start && caret <= L[k].start + L[k].len) { caret_line = k; break; }

    // Visible window: tail by default, scrolled up if the caret is above it.
    int vis = nL < maxlines ? nL : maxlines;
    int first = nL - vis;
    if (caret_line < first) first = caret_line;
    if (first < 0) first = 0;

    bool empty = (total == 0);
    for (int k = 0; k < vis; k++) {
        int li = first + k;
        int ty = y_bottom - (vis - k) * line_h;

        char buf[384];
        int len = L[li].len; if (len > (int)sizeof(buf) - 1) len = sizeof(buf) - 1;
        memcpy(buf, t + L[li].start, len); buf[len] = 0;

        if (empty && li == caret_line) ui_text(x, ty, size, COL_TEXT_MUTED, TR("Type here\xE2\x80\xA6","Digite aqui..."));
        else                           ui_text(x, ty, size, COL_TEXT, buf);

        if (li == caret_line && ((s_caret_tick / 28) & 1) == 0) {
            int off = caret - L[li].start;
            if (off < 0) off = 0;
            if (off > len) off = len;
            char pre[384]; memcpy(pre, t + L[li].start, off); pre[off] = 0;
            int cxp = x + (off > 0 ? ui_text_w(size, pre) : 0);
            ui_rect(cxp + 1, ty + 2, 2, size, COL_TEXT_BRIGHT);
        }
    }
}

void inlinekbd_draw(const char *header)
{
    if (!s_open || s_dialog || s_pending_dialog || s_close_result) return;
    ui_prime_glyphs();
    s_caret_tick++;

    // Dim behind the panel.
    ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xB2));

    // Keyboard top from CHANGE_SIZE; assume ~300 until it arrives.
    int kbd_top = (s_kbd_top > 120 && s_kbd_top < SCREEN_H) ? s_kbd_top : 300;

    const int bx = 24, bw = SCREEN_W - 48;  // near full width
    const int pad = 16, head_h = 38, foot_h = 32, line_h = FS_BODY+6, size = FS_BODY;
    int bh = 204;  // ~6 visible lines
    if (bh > kbd_top - 28) bh = kbd_top - 28;  // fit the space above the keyboard
    int by = (kbd_top - bh) / 2;  // centered: equal gap top and bottom
    if (by < 14) by = 14;

    ui_rounded_rect(bx, by, bw, bh, 12, RGBA8(0x2b, 0x2d, 0x31, 0xFF));
    ui_rect(bx, by + head_h - 1, bw, 1, COL_DIVIDER);

    if (header && header[0])
        ui_text_bold_clip(bx + pad, by + 9, FS_SMALL, COL_TEXT_BRIGHT, header, bw - 2 * pad - 74);
    // Live char count, top-right in the header row (only while typing).
    const char *t = inlinekbd_text();
    if (t && t[0]) {
        char cnt[24];
        int units = 0; while (units < IME_MAXLEN && s_text16[units]) units++;
        snprintf(cnt, sizeof(cnt), "%d/%d", units,s_limit);
        ui_text(bx + bw - pad - ui_text_w(FS_TINY, cnt), by + 12, FS_TINY, COL_TEXT_MUTED, cnt);
    }

    int content_bottom = by + bh - foot_h;
    if(s_format&&s_inline_live&&!s_dialog){
        s_format_y=by+bh-54;content_bottom=s_format_y-3;
        for(int i=0;i<6;i++){int x=40+i*92;ui_rounded_rect(x,s_format_y,86,25,5,i==s_format_sel?COL_BLURPLE:COL_ELEVATED);ui_text_clip(x+9,s_format_y+4,FS_SMALL,COL_TEXT_BRIGHT,format_label[i],68);}
        int px=40+6*92;
        ui_rounded_rect(px,s_format_y,86,25,5,s_format_sel==6?COL_BLURPLE:COL_ELEVATED);
        ui_text_clip(px+9,s_format_y+4,FS_SMALL,clipboard_has_local()?COL_TEXT_BRIGHT:COL_TEXT_MUTED,TR("Paste","Colar"),68);
        ui_text_clip(686,s_format_y+5,FS_TINY,COL_TEXT_MUTED,"L+START / R+START",222);
        if(s_paste_ticks>0){s_paste_ticks--;const char *msg=s_paste_status>0?TR("Pasted","Colado"):s_paste_status==0?TR("Nothing copied","Nada copiado"):s_paste_status==-2?TR("Text limit reached","Limite de texto"):TR("Paste failed","Falha ao colar");ui_text_clip(590,by+bh-22,FS_TINY,COL_TEXT_MUTED,msg,302);}
    }else s_format_y=-1;
    ui_text(bx+pad,by+bh-22,FS_TINY,COL_TEXT_MUTED,TR("START: close   SELECT: confirm","START: fechar   SELECT: confirmar"));
    int maxlines = (content_bottom - (by + head_h)) / line_h;
    if(s_secret){
        char masked[65];int units=0;while(units<s_limit&&s_text16[units])units++;
        int n=units>64?64:units;memset(masked,'*',n);masked[n]=0;
        ui_text_clip(bx+pad,by+head_h+22,size,COL_TEXT_BRIGHT,n?masked:TR("Enter password or code","Digite a senha ou código"),bw-2*pad);
    }else draw_live_text(bx + pad, content_bottom - 3, bw - 2 * pad - 6, size, line_h, maxlines);
}
