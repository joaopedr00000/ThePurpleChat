#include "ui/ime.h"
#include "ui/inlinekbd.h"
#include "console.h"

#include <stdio.h>
#include <string.h>
#include <psp2/ime_dialog.h>

#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/kernel/threadmgr.h>

// Blocking text entry on the inline libime keyboard (inlinekbd.c): render a
// frame, swap, pump the keyboard outside the GXM scene each loop. START cancels.
bool ime_get_text(const char *title, const char *initial,
                  char *out, size_t out_cap)
{
    console_dbgf("[ime] get_text '%s'", title ? title : "");
    if (!inlinekbd_open_system(initial ? initial : "")) {
        console_logf("[ime] open FAILED");
        return false;
    }

    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    unsigned prevb = pad.buttons;

    int r = 0, frames = 0;
    for (;;) {
        frames++;
        SceCtrlData cur;
        sceCtrlPeekBufferPositive(0, &cur, 1);
        unsigned pressed = cur.buttons & ~prevb;
        prevb = cur.buttons;
        SceTouchData td;
        sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);

        vita2d_start_drawing();
        vita2d_clear_screen();
        inlinekbd_draw(title);
        vita2d_end_drawing();
        inlinekbd_present();
        vita2d_swap_buffers();

        r = inlinekbd_pump();  // sceImeUpdate, outside the GXM scene
        if (r != 0) break;  // 1 = Enter/Send, -1 = Close

        if (pressed & SCE_CTRL_START) {
            console_logf("[ime] START cancel requested (%d frames)", frames);
            inlinekbd_request_finish(0);
            // Keep presenting/pumping until the native dialog has terminated.
            // Returning here used to leave a live IME behind.
        }
    }
    console_dbgf("[ime] get_text done r=%d frames=%d", r, frames);

    bool ok = false;
    if (r == 1) {
        snprintf(out, out_cap, "%s", inlinekbd_text());
        ok = out[0] != '\0';
    } else if (out_cap) {
        out[0] = '\0';
    }

    // Wait for the dismiss finger to lift; bounded.
    for (int i = 0; i < 150; i++) {
        SceTouchData t2;
        if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t2, 1) < 0 || t2.reportNum == 0) break;
        sceKernelDelayThread(8000);
    }
    return ok;
}

bool ime_get_secret(const char *title, char *out, size_t cap)
{
    if (!out || cap < 2) return false;
    out[0]=0;
    SceWChar16 title16[80]={0}, input[257]={0}, initial[1]={0};
    for (size_t i=0; title && title[i] && i<79; ++i) title16[i]=(unsigned char)title[i];
    SceImeDialogParam p; sceImeDialogParamInit(&p);
    p.type=SCE_IME_TYPE_DEFAULT;
    p.dialogMode=SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    p.textBoxMode=SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD;
    p.title=title16; p.initialText=initial; p.inputTextBuffer=input; p.maxTextLength=256;
    if (sceImeDialogInit(&p)<0) return false;
    bool aborted=false,finished=false;
    SceCtrlData pad={0};sceCtrlPeekBufferPositive(0,&pad,1);
    unsigned previous=pad.buttons;
    int ticks=0;
    for(;;){
        int status=sceImeDialogGetStatus();
        if(status==SCE_COMMON_DIALOG_STATUS_FINISHED){finished=true;break;}
        if(status==SCE_COMMON_DIALOG_STATUS_NONE)break;
        memset(&pad,0,sizeof pad);sceCtrlPeekBufferPositive(0,&pad,1);
        if((pad.buttons&~previous)&SCE_CTRL_START)aborted=true;
        previous=pad.buttons;
        if(aborted&&ticks++%30==0)sceImeDialogAbort();
        vita2d_start_drawing(); vita2d_clear_screen(); vita2d_end_drawing();
        vita2d_common_dialog_update(); vita2d_wait_rendering_done();vita2d_swap_buffers();
        sceKernelDelayThread(8000);
    }
    SceImeDialogResult result={0};
    bool ok=finished&&!aborted&&sceImeDialogGetResult(&result)>=0 && result.button==SCE_IME_DIALOG_BUTTON_ENTER;
    while(sceImeDialogGetStatus()!=SCE_COMMON_DIALOG_STATUS_NONE){
        vita2d_wait_rendering_done();
        if(sceImeDialogTerm()>=0)break;
        vita2d_start_drawing();vita2d_clear_screen();vita2d_end_drawing();
        vita2d_common_dialog_update();vita2d_wait_rendering_done();vita2d_swap_buffers();
        sceKernelDelayThread(8000);
    }
    size_t n=0;
    if (ok) for (size_t i=0;i<256 && input[i];++i) {
        unsigned cp=input[i];
        if (cp>=0xD800 && cp<=0xDBFF && i+1<256 && input[i+1]>=0xDC00 && input[i+1]<=0xDFFF) {
            unsigned hi=cp; unsigned lo=input[++i]; cp=0x10000+((hi-0xD800)<<10)+(lo-0xDC00);
        } else if (cp>=0xD800 && cp<=0xDFFF) { ok=false; break; }
        unsigned char b[4]; size_t k;
        if(cp<0x80){b[0]=cp;k=1;}
        else if(cp<0x800){b[0]=0xC0|(cp>>6);b[1]=0x80|(cp&63);k=2;}
        else if(cp<0x10000){b[0]=0xE0|(cp>>12);b[1]=0x80|((cp>>6)&63);b[2]=0x80|(cp&63);k=3;}
        else {b[0]=0xF0|(cp>>18);b[1]=0x80|((cp>>12)&63);b[2]=0x80|((cp>>6)&63);b[3]=0x80|(cp&63);k=4;}
        if(n+k>=cap){ok=false;break;} memcpy(out+n,b,k);n+=k;
    }
    out[n]=0;
    volatile SceWChar16 *v=input; for(size_t i=0;i<257;i++)v[i]=0;
    if(!ok||!n){volatile char *o=out;for(size_t i=0;i<cap;i++)o[i]=0;return false;}
    return true;
}
