#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/apputil.h>
#include <psp2/kernel/clib.h>  // sceClibMspace*
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/sysmem.h>  // sceKernelAllocMemBlock
#include <psp2/kernel/rng.h>
#include <jansson.h>

#include "console.h"
#include "storage.h"
#include "net_common.h"
#include "update/updater.h"
#include "update/notice.h"
#include "tls/https_get.h"
#include "tls/ca_bundle.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include "ui/qr.h"
#include "ui/ime.h"
#include "ui/inlinekbd.h"
#include "util/clipboard.h"
#include "voice/voice.h"
#include "voice/voice_audio.h"
#ifdef TPC_INTEGRATED_BG
#include "bg_lab4/protocol.h"
#include "party_lab/foreground.h"
#ifndef TPC_SHELL_VOICE_UI
#include <psp2/bgapputil.h>
#endif
#endif
#include "ui/imagecache.h"
#include "auth/remoteauth.h"
#include "auth/native_login.h"
#include <psp2/gxm.h>
#include <psp2/power.h>
#include "auth/tokenstore.h"
#include "api/discord.h"
#include "gateway/gateway.h"
#include "model/store.h"
#include "model/settings.h"
#include "party_lab/installer.h"
#include "media/sounds.h"
#include "ui/browser.h"
#include "qrcodegen.h"

// Leave more USER_RW headroom for the optional SceShell voice service.
// 01.55 trial: reduce foreground heap reservation by 32 MiB; hardware
// regression tests of large READY payloads, images and videos are required.
#ifdef TPC_SHELL_VOICE_UI
unsigned int _newlib_heap_size_user = 160 * 1024 * 1024;
#else
unsigned int _newlib_heap_size_user = 192 * 1024 * 1024;
#endif

typedef enum {
    ST_BOOT, ST_NONET, ST_QR, ST_VALIDATING, ST_HOME
} app_state;

static vita2d_pgf *g_font;
static char         g_cacert[256];
static char         g_token[128];
static discord_user g_me;
static ra_session   g_login;
static bool         g_login_active;
static app_state    g_state;
static char         g_msg[160];  // transient status line
static bool         g_workers_started;
static bool         g_app_started;  // gateway + browser initialised
static int          s_web_login_btn[4],s_import_btn[4];
static int          s_qrtoken_btn[4];  // "Log in with token" button hit rect
static account_t    s_qr_accts[ACCOUNTS_MAX];  // saved accounts on the login screen
static int          s_qr_nacct;
static int          s_qracct_hit[ACCOUNTS_MAX][4];  // per-row hit rects

static void begin_qr_login(void);  // fwd

static bool load_token_txt(char *out, size_t cap)
{
    SceUID fd = sceIoOpen("ux0:data/discord/account/token.txt", SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    char buf[256];
    int r = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (r <= 0) return false;
    buf[r] = '\0';
    // trim trailing whitespace/newlines
    for (int i = r - 1; i >= 0 && (buf[i] == '\n' || buf[i] == '\r' ||
                                   buf[i] == ' ' || buf[i] == '\t'); i--)
        buf[i] = '\0';
    if (buf[0] == '\0' || (size_t)strlen(buf) >= cap) return false;
    snprintf(out, cap, "%s", buf);
    return true;
}

// 200 keeps the token, 401 clears it, anything else retries.
static int g_validate_tries;
static SceUID g_validate_thread = -1;
static int g_validate_result, g_validate_done;
static bool g_validate_cancel;
static bool g_manual_pending;
static bool g_web_pending;
static int g_alt_pending;
static SceUID g_native_thread=-1;
static int g_native_done,g_native_step;
static unsigned g_mfa_method,g_mfa_failures;
static unsigned long long g_mfa_started;
static bool g_mfa_select,g_native_cancel;
static unsigned long long g_native_retry_at;
static nl_result g_native_result;
static nl_session g_native;
static char g_native_login[256],g_native_secret[1025];
static bool g_login_form;
static int g_form_focus,g_login_edit; // 1=email, 2=password, 3=2FA
static char g_form_login[256],g_form_password[1025];
static unsigned long long g_validate_next, g_gateway_started;
static unsigned long long clock_ms(void) { return sceKernelGetProcessTimeWide()/1000ull; }
static int validation_worker(SceSize args, void *arg) {
    (void)args; (void)arg;
    g_validate_result = discord_get_me(g_token, g_cacert, &g_me);
    __atomic_store_n(&g_validate_done, 1, __ATOMIC_RELEASE);
    return 0;
}  // consecutive attempts on the current token

// Mount photo0: and load the shutter-sound PRX for the import dialogs.
static void media_import_init(void)
{
    sceSysmoduleLoadModule(SCE_SYSMODULE_PHOTO_EXPORT);  // 0x0016
    sceSysmoduleLoadModule(SCE_SYSMODULE_SHUTTER_SOUND);  // 0x0027 - camera dialog dep
    SceAppUtilInitParam initp; SceAppUtilBootParam bootp;
    memset(&initp, 0, sizeof initp);
    memset(&bootp, 0, sizeof bootp);
    int ar = sceAppUtilInit(&initp, &bootp);
    int pr = sceAppUtilPhotoMount();
    console_dbgf("[media] appUtilInit=0x%08X photoMount=0x%08X", (unsigned)ar, (unsigned)pr);
}

static void validate_token(void)
{
    if (g_validate_thread < 0) {
        if (clock_ms() < g_validate_next) return;
        g_validate_tries++;
        __atomic_store_n(&g_validate_done, 0, __ATOMIC_RELAXED);
        g_validate_thread = sceKernelCreateThread("login_validate", validation_worker, 0x40, 0x100000, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
        if (g_validate_thread >= 0 && sceKernelStartThread(g_validate_thread, 0, NULL) >= 0) return;
        if (g_validate_thread >= 0) sceKernelDeleteThread(g_validate_thread);
        g_validate_thread = -1; g_validate_tries = 0; begin_qr_login();
        snprintf(g_msg, sizeof g_msg, TR("Login worker failed; retry.","Falha de login. Tente novamente.")); return;
    }
    if (!__atomic_load_n(&g_validate_done, __ATOMIC_ACQUIRE)) return;
    sceKernelWaitThreadEnd(g_validate_thread, NULL, NULL); sceKernelDeleteThread(g_validate_thread); g_validate_thread = -1;
    int code = g_validate_result;
    if (g_validate_cancel) { g_validate_cancel = false; g_validate_tries = 0; begin_qr_login(); return; }
    console_logf("[app] /users/@me -> HTTP %d (try %d)", code, g_validate_tries);

    if (code == 200) {
        g_validate_tries = 0;
        /* No password is needed in normal encrypted storage mode. Retry
           opening it after a successful login if startup storage was unavailable. */
        if(!tokenstore_unlocked()&&tokenstore_protection()==TOKENSTORE_AUTOMATIC)
            tokenstore_open(NULL,true);
        bool saved=tokenstore_unlocked()&&tokenstore_save_account(g_token,
            g_me.global_name[0]?g_me.global_name:g_me.username,g_me.id,g_me.avatar);
        if(saved){sceIoRemove("ux0:data/discord/account/token.txt");console_logf("[vault] session saved (encrypted)");}
        else console_logf("[vault] session not saved");
        snprintf(g_msg, sizeof(g_msg), "");
        if (!g_app_started) {
            imagecache_set_account(g_me.id);
            store_set_me(g_me.username, g_me.global_name, g_me.id, g_me.avatar);
            if (gateway_start(g_token, g_cacert) != 0) { begin_qr_login(); snprintf(g_msg, sizeof g_msg, TR("Gateway worker failed; retry saved account.","Falha no gateway. Tente a conta salva.")); return; }
            g_gateway_started = clock_ms();
            browser_init(g_token, g_cacert);
            g_app_started = true;
        }
        g_state = ST_HOME;
        if(!saved)browser_notify(tokenstore_protection()==TOKENSTORE_PASSWORD?
            TR("Vault locked: session not saved","Cofre fechado: sessão não salva"):
            TR("Storage error: session not saved","Erro no armazenamento: sessão não salva"));
    } else if (code == 401) {
        g_validate_tries = 0;
        console_logf("[app] token rejected (401) -- clearing saved login");
        tokenstore_clear();
        // drop the rejected token.txt too
        sceIoRemove("ux0:data/discord/account/token.txt");
        g_token[0] = '\0';
        snprintf(g_msg, sizeof(g_msg), TR("Saved login expired - add a fresh token.","Sessão expirada. Entre novamente."));
        begin_qr_login();
    } else if (g_validate_tries < 3 && (code < 0 || code >= 500)) {
        // transient (no network yet / 429 / 403 / 5xx): keep the token and retry
        snprintf(g_msg, sizeof(g_msg), TR("Reaching Discord\xE2\x80\xA6 (%d)","Conectando ao Discord... (%d)"), g_validate_tries);
        g_validate_next = clock_ms() + 1500;
        g_state = ST_VALIDATING;
    } else {
        // give up auto-login; keep the token and fall back to QR
        g_validate_tries = 0;
        console_logf("[app] auto-login gave up (%d); token kept on card", code);
        begin_qr_login();
        snprintf(g_msg, sizeof(g_msg), TR("Login HTTP/result %d. Saved login kept.","Login HTTP/resultado %d. Sessão mantida."), code);
    }
}

static void begin_qr_login(void)
{
    g_login_form=false;g_login_edit=0;nl_wipe(g_form_password,sizeof g_form_password);nl_wipe(g_form_login,sizeof g_form_login);
    console_dbgf("[app] starting QR login");
    g_state = ST_QR;
    memset(&g_login, 0, sizeof(g_login));
    if (remoteauth_start(&g_login, g_cacert) == 0) {
        g_login_active = true;
        g_msg[0] = '\0';
    } else {
        snprintf(g_msg, sizeof(g_msg), TR("Connection problem - retrying...","Problema de conexão. Tentando novamente..."));
    }
}

static void try_manual_token(void)
{
    // Prompt for a token via the keyboard, pre-filled from token.txt if present.
    char tok[128], prefill[128];
    if (!load_token_txt(prefill, sizeof(prefill))) prefill[0] = '\0';
    if (ime_get_text(TR("Paste your Discord token","Cole o token do Discord"), prefill, tok, sizeof(tok))) {
        snprintf(g_token, sizeof(g_token), "%s", tok);
        g_state = ST_VALIDATING;
    }
}

// Log in / add an account via token (Triangle or the button). On cancel, the QR resumes.
static void do_manual_token(void)
{
    if (g_login_active) { g_manual_pending = true; g_login.cancel_requested = true; return; }
    try_manual_token();
    if (g_state == ST_QR) begin_qr_login();  // cancelled: bring the QR back
}

// Open only the official login origin. No credential capture, cookie import,
// or claim that a browser session authenticates the native app.
static void open_official_login(void)
{
    if (g_login_active) {
        g_web_pending = true;
        g_login.cancel_requested = true;
        return;
    }
    g_login.have_qr = false;
    static const char url[] = "https://discord.com/login";
    SceAppUtilWebBrowserParam param = {0};
    param.str = url;
    param.strlen = strlen(url);
    snprintf(g_msg, sizeof g_msg, TR("Web login is separate. X: new QR.","Login web separado. X: novo QR."));
    int r = sceAppUtilLaunchWebBrowser(&param);
    console_logf("[auth] official web login launch result=0x%08x", (unsigned)r);
    if (r < 0) snprintf(g_msg, sizeof g_msg, TR("Browser launch failed. X: retry QR.","Falha no navegador. X: tentar QR."));
}

static int native_worker(SceSize args,void *arg)
{
    (void)args;(void)arg;
    if(g_native_step==1)g_native_result=nl_login(&g_native,g_cacert,g_native_login,g_native_secret);
    else if(g_native_step==3)g_native_result=nl_send_sms(&g_native,g_cacert);
    else g_native_result=nl_verify(&g_native,g_cacert,g_mfa_method,g_native_secret);
    nl_wipe(g_native_secret,sizeof g_native_secret);nl_wipe(g_native_login,sizeof g_native_login);
    __atomic_store_n(&g_native_done,1,__ATOMIC_RELEASE);
    return 0;
}
static void start_native_worker(int step)
{
    g_native_step=step;g_native_cancel=false;__atomic_store_n(&g_native_done,0,__ATOMIC_RELAXED);
    g_native_thread=sceKernelCreateThread("native_login",native_worker,0x40,0x100000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(g_native_thread>=0&&sceKernelStartThread(g_native_thread,0,NULL)>=0){
        snprintf(g_msg,sizeof g_msg,TR("Authenticating securely...","Autenticando..."));return;
    }
    if(g_native_thread>=0)sceKernelDeleteThread(g_native_thread);
    g_native_thread=-1;nl_wipe(g_native_secret,sizeof g_native_secret);nl_wipe(g_native_login,sizeof g_native_login);nl_wipe(&g_native,sizeof g_native);
    snprintf(g_msg,sizeof g_msg,TR("Unable to start login worker.","Não foi possível iniciar o login."));
}
static const char *login_edit_label(void){
    if(g_login_edit==1)return TR("Email or phone","E-mail ou telefone");
    if(g_login_edit==2)return TR("Password","Senha");
    return TR("Verification code","Código de verificação");
}
static void login_edit_field(int field){
    if(inlinekbd_active())return;
    const char *initial=field==1?g_form_login:field==2?g_form_password:"";
    if(inlinekbd_open_login(initial,field!=1,field==1?255:field==2?1024:128))g_login_edit=field;
    else{inlinekbd_wipe();snprintf(g_msg,sizeof g_msg,"%s",TR("Keyboard unavailable.","Teclado indisponível."));}
}
static void login_ime_finish(int result){
    int field=g_login_edit;g_login_edit=0;
    if(result==1){
        const char *value=inlinekbd_text();
        char *dst=field==1?g_form_login:field==2?g_form_password:g_native_secret;
        size_t cap=field==1?sizeof g_form_login:field==2?sizeof g_form_password:sizeof g_native_secret;
        if(strlen(value)>=cap){snprintf(g_msg,sizeof g_msg,"%s",TR("Input too long.","Texto muito longo."));result=-1;}
        else snprintf(dst,cap,"%s",value);
    }
    inlinekbd_wipe();
    if(field==3){if(result==1){start_native_worker(2);}else g_mfa_select=true;}
    else if(result==1){g_form_focus=field==1?1:2;g_msg[0]=0;}
}
static void login_ime_pump(void){
    if(!g_login_edit)return;
    int result=inlinekbd_pump();if(result)login_ime_finish(result);
}
static void submit_login_form(void){
    if(!g_form_login[0]||!g_form_password[0]){snprintf(g_msg,sizeof g_msg,"%s",TR("Enter your email and password.","Preencha o e-mail e a senha."));g_form_focus=!g_form_login[0]?0:1;return;}
    if(clock_ms()<g_native_retry_at){snprintf(g_msg,sizeof g_msg,"%s",TR("Wait before retrying.","Aguarde antes de tentar novamente."));return;}
    snprintf(g_native_login,sizeof g_native_login,"%s",g_form_login);
    snprintf(g_native_secret,sizeof g_native_secret,"%s",g_form_password);
    nl_wipe(g_form_password,sizeof g_form_password);
    g_login_form=false;start_native_worker(1);
    if(g_native_thread<0)g_login_form=true;
}
static void alternate_login(int kind)
{
    if(g_native_thread>=0)return;
    if(kind==1&&clock_ms()<g_native_retry_at){snprintf(g_msg,sizeof g_msg,TR("Rate limited. Wait before retrying.","Limite de tentativas. Aguarde."));return;}
    g_mfa_select=false;g_mfa_failures=0;g_mfa_started=0;nl_wipe(&g_native,sizeof g_native);
    if(g_login_active){g_alt_pending=kind;g_login.cancel_requested=true;return;}
    g_login.have_qr=false;g_login.error[0]=0;
    if(kind==2){
        int r=nl_import(g_token,sizeof g_token);
        if(!r){g_validate_tries=0;g_validate_next=0;g_state=ST_VALIDATING;}
        else snprintf(g_msg,sizeof g_msg,r==-1?"JSON not found: ux0:data/discord/account/import.json":TR("Invalid session JSON.","JSON de sessão inválido."));
        return;
    }
    g_login_form=true;g_form_focus=0;g_msg[0]=0;
    nl_wipe(g_form_password,sizeof g_form_password);
}
static void enter_mfa_code(unsigned method)
{
    if(clock_ms()<g_native_retry_at)return;
    if(g_mfa_started&&clock_ms()-g_mfa_started>180000){g_mfa_select=false;nl_wipe(&g_native,sizeof g_native);snprintf(g_msg,sizeof g_msg,TR("2FA session expired. Sign in again.","Sessão 2FA expirada. Entre novamente."));return;}
    g_mfa_select=false;g_mfa_method=method;
    if(method==NL_METHOD_SMS){start_native_worker(3);return;}
    login_edit_field(3);if(!g_login_edit)g_mfa_select=true;
}
static void pump_native_login(void)
{
    if(g_native_thread<0||!__atomic_load_n(&g_native_done,__ATOMIC_ACQUIRE))return;
    sceKernelWaitThreadEnd(g_native_thread,NULL,NULL);sceKernelDeleteThread(g_native_thread);g_native_thread=-1;
    if(g_native.retry_seconds)g_native_retry_at=clock_ms()+(unsigned long long)g_native.retry_seconds*1000;
    if(g_native_cancel){g_native_cancel=false;g_mfa_select=false;snprintf(g_msg,sizeof g_msg,TR("Login cancelled.","Login cancelado."));nl_wipe(&g_native,sizeof g_native);return;}
    if(g_native_result==NL_MFA||g_native_result==NL_TOTP){
        g_mfa_started=clock_ms();g_mfa_failures=0;
        g_mfa_select=true;snprintf(g_msg,sizeof g_msg,TR("Choose an available 2FA method.","Escolha um método de 2FA disponível."));return;
    }else if(g_native_result==NL_MFA_RETRY){
        if(++g_mfa_failures<3){g_mfa_select=true;snprintf(g_msg,sizeof g_msg,"%s",g_native.status);return;}
        snprintf(g_msg,sizeof g_msg,TR("2FA rejected repeatedly. Check the official app before retrying.","2FA recusado. Verifique no aplicativo oficial."));
        g_native_retry_at=clock_ms()+60000;
    }else if(g_native_result==NL_SMS_SENT){
        login_edit_field(3);if(!g_login_edit)g_mfa_select=true;return;
    }else if(g_native_result==NL_SUCCESS){
        snprintf(g_token,sizeof g_token,"%s",g_native.token);
        g_validate_tries=0;g_validate_next=0;g_state=ST_VALIDATING;
    }else {snprintf(g_msg,sizeof g_msg,"%s",g_native.status);if(g_native_step==1){g_login_form=true;g_form_focus=1;}}
    if(g_native_result==NL_SUCCESS){g_login_form=false;nl_wipe(g_form_login,sizeof g_form_login);}
    g_mfa_select=false;nl_wipe(&g_native,sizeof g_native);
}

// Log straight into a saved account (accounts.bin) by its stored token.
static void pick_saved_account(int i)
{
    if (i < 0 || i >= s_qr_nacct) return;
    if (g_login_active) { g_login.cancel_requested = true; return; } // tap again after worker ends
    snprintf(g_token, sizeof(g_token), "%s", s_qr_accts[i].token);
    g_state = ST_VALIDATING;
}

// Pick the first screen once the network is up: validate a saved/token.txt token, else QR.
static void boot_after_network(void)
{
    if(!g_workers_started){sounds_init();imagecache_init(g_cacert);media_import_init();g_workers_started=true;}
    if (tokenstore_load(g_token, sizeof(g_token))) {
        console_dbgf("[app] stored token found; validating");
        g_state = ST_VALIDATING;
    } else {
        begin_qr_login();
    }
}


static const char *ra_status(ra_state st)
{
    switch (st) {
        case RA_PREFLIGHT:    return TR("Fetching session JSON...","Buscando sessão...");
        case RA_CONNECTING:   return TR("Connecting to Discord...","Conectando ao Discord...");
        case RA_WAIT_SCAN:    return TR("Scan this QR with the Discord phone app","Escaneie o QR com o Discord no celular");
        case RA_WAIT_APPROVE: return TR("Scanned - tap Approve on your phone","QR lido. Confirme no celular.");
        case RA_EXCHANGING:   return TR("Finishing login...","Finalizando login...");
        case RA_DONE:         return TR("Success!","Sucesso!");
        case RA_CANCELLED:    return TR("Declined on phone","Recusado no celular");
        case RA_FAILED:       return TR("Login failed","Falha no login");
        default:              return "";
    }
}

// Loading screen: wordmark, animated dot ring, status line.
static void draw_loading(const char *msg, int frame)
{
    (void)frame;
    int cx=SCREEN_W/2,cy=SCREEN_H/2-20;
    static vita2d_texture *logo;
    static bool tried;
    if(!tried){tried=true;logo=vita2d_load_PNG_file("app0:data/discord-loading.png");}
    if(logo){
        /* Time-based animation, independent of render FPS: one turn per 800 ms. */
        const unsigned long long period_ms=800ULL;
        float angle=(float)(clock_ms()%period_ms)*(6.28318530718f/(float)period_ms);
        vita2d_draw_texture_rotate(logo,cx,cy,angle);
    }else{
        int tw=ui_text_bold_w(FS_TITLE,"Discord");
        ui_text_bold(cx-tw/2,cy-16,FS_TITLE,COL_TEXT_BRIGHT,"Discord");
    }
    if(msg&&msg[0]){
        int mw=ui_text_w(FS_BODY,msg);
        ui_text_clip(mw<SCREEN_W-48?cx-mw/2:24,cy+85,FS_BODY,COL_TEXT_MUTED,msg,SCREEN_W-48);
    }
}


static void login_center(int x,int y,int w,int fs,unsigned color,const char *t){
    ui_text_bold(x+(w-ui_text_bold_w(fs,t))/2,y,fs,color,t);
}
static void login_field(int x,int y,int w,const char *label,const char *value,bool focused){
    ui_text_bold(x,y,FS_SMALL,COL_TEXT_MUTED,label);
    if(focused)ui_rounded_rect(x-2,y+22,w+4,50,9,COL_BLURPLE);
    ui_rounded_rect(x,y+24,w,46,7,COL_ELEVATED);
    ui_text_clip(x+15,y+36,FS_BODY,COL_TEXT_BRIGHT,value,w-30);
}
static void draw_login_form(void){
    const int x=230,w=500;
    ui_rounded_rect(192,20,576,504,20,COL_CHAT);
    login_center(x,39,w,FS_TITLE,COL_TEXT_BRIGHT,"Discord");
    login_center(x,77,w,FS_SMALL,COL_TEXT_MUTED,TR("Sign in to your account","Entre na sua conta"));
    const char *email=g_form_login[0]?g_form_login:TR("Enter email or phone","Digite seu e-mail ou telefone");
    char masked[65];size_t n=strlen(g_form_password);if(n>64)n=64;memset(masked,'*',n);masked[n]=0;
    login_field(x,121,w,TR("EMAIL OR PHONE","E-MAIL OU TELEFONE"),email,g_form_focus==0);
    login_field(x,210,w,TR("PASSWORD","SENHA"),n?masked:TR("Enter password","Digite sua senha"),g_form_focus==1);
    if(g_form_focus==2)ui_rounded_rect(x-2,308,w+4,50,10,COL_TEXT_BRIGHT);
    ui_rounded_rect(x,310,w,46,8,COL_BLURPLE);
    login_center(x,323,w,FS_BODY,COL_WHITE,TR("Log in","Entrar"));
    if(g_form_focus==3)ui_rounded_rect(x-2,366,w+4,42,9,COL_BLURPLE);
    ui_rounded_rect(x,368,w,38,7,COL_ELEVATED);
    login_center(x,378,w,FS_SMALL,COL_TEXT_BRIGHT,TR("Back to QR login","Voltar ao QR Code"));
    if(g_msg[0])ui_text_clip(x,422,FS_SMALL,COL_TEXT_BRIGHT,g_msg,w);
    ui_text_clip(x,459,FS_SMALL,COL_TEXT_MUTED,TR("D-pad: select  X: edit / confirm  O: back","Direcional: selecionar  X: editar / confirmar  O: voltar"),w);
    ui_text_clip(x,488,FS_TINY,COL_TEXT_MUTED,TR("Unofficial PS Vita client · CAPTCHA not supported","Cliente não oficial para PS Vita · CAPTCHA não integrado"),w);
}
static void draw_qr(void)
{
    if(g_login_form){draw_login_form();return;}
    if(g_native_thread>=0){draw_loading(g_msg, (int)(clock_ms()/16));return;}
    if(g_mfa_select){
        ui_text_bold(40,55,FS_TITLE,COL_TEXT_BRIGHT,TR("Two-factor authentication","Autenticação de dois fatores"));
        ui_text(40,115,FS_BODY,COL_TEXT,TR("Choose a method enabled on your Discord account.","Escolha um método ativo na sua conta."));
        if(g_native.methods&NL_METHOD_TOTP)ui_text(40,180,FS_BODY,COL_TEXT_BRIGHT,TR("X - Authenticator code","X - Autenticador"));
        if(g_native.methods&NL_METHOD_SMS)ui_text(40,230,FS_BODY,COL_TEXT_BRIGHT,TR("Triangle - Send SMS","Triângulo - Enviar SMS"));
        if(g_native.methods&NL_METHOD_BACKUP)ui_text(40,280,FS_BODY,COL_TEXT_BRIGHT,TR("Square - Backup code","Quadrado - Código de recuperação"));
        ui_text(40,370,FS_BODY,COL_TEXT_MUTED,TR("Circle - Cancel","Círculo - Cancelar"));
        ui_text_clip(40,420,FS_SMALL,COL_TEXT_BRIGHT,g_msg,880);
        ui_text(40,460,FS_SMALL,COL_TEXT_MUTED,TR("Wait for a fresh authenticator code before retrying.","Aguarde um novo código antes de tentar."));
        return;
    }
    // White card behind the QR (left), instructions (right).
    if (g_login.have_qr) {
        qr_draw(g_login.qr, 230, 285, 6);
    } else {
        ui_text_clip(20, 275, FS_BODY, COL_TEXT_MUTED,
                g_msg[0] ? g_msg : TR("Preparing QR code...","Preparando QR Code..."), 430);
    }

    ui_text_bold_clip(470,24,FS_TITLE,COL_TEXT_BRIGHT,TR("Log in to Discord","Entrar no Discord"),440);
    ui_text_clip(470,65,FS_SMALL,COL_TEXT_MUTED,TR("Unofficial client for PS Vita","Cliente não oficial para PS Vita"),440);

    // Saved accounts (accounts.bin): tap one to log in; shown instead of the scan steps.
    s_qr_nacct = accounts_load(s_qr_accts, ACCOUNTS_MAX);
    int by;
    if (s_qr_nacct > 0) {
        ui_text_clip(470, 94, FS_SMALL, COL_TEXT_MUTED, TR("Saved accounts:","Contas salvas:"),440);
        memset(s_qracct_hit, 0, sizeof s_qracct_hit);
        for (int i = 0; i < s_qr_nacct && i < 5; i++) {
            int ry = 116 + i * 30;
            ui_rounded_rect(470, ry, 300, 28, 6, COL_ELEVATED);
            const char *nm = s_qr_accts[i].name[0] ? s_qr_accts[i].name : s_qr_accts[i].id;
            ui_text_clip(484, ry + 3, FS_SMALL, COL_TEXT_BRIGHT, nm,272);
            s_qracct_hit[i][0] = 470; s_qracct_hit[i][1] = ry;
            s_qracct_hit[i][2] = 300; s_qracct_hit[i][3] = 28;
        }
        by = 280;
    } else {
        ui_text(470, 106, FS_BODY, COL_TEXT, TR("QR Code (default)","QR Code (principal)"));
        ui_text(470, 142, FS_BODY, COL_TEXT, TR("1. Open Discord on your phone","1. Abra o Discord no celular"));
        ui_text(470, 172, FS_BODY, COL_TEXT, TR("2. Settings -> Scan QR Code","2. Configurações > Escanear QR"));
        ui_text(470, 202, FS_BODY, COL_TEXT, TR("3. Scan and approve","3. Escaneie e confirme"));
        by = 250;
    }

    // Official account sign-in takes place in the system browser.
    int bw = 440, bh = 38;
    ui_rounded_rect(470,by,bw,bh,12,COL_ELEVATED);
    const char *web = TR("Email / password (native, experimental)","Entrar com e-mail e senha");
    int web_fs=ui_text_bold_w(FS_BODY,web)<=bw-24?FS_BODY:FS_SMALL;
    int web_tw=ui_text_bold_w(web_fs,web);
    ui_text_bold_clip(470+(web_tw<=bw-24?(bw-web_tw)/2:12),by+(bh-web_fs)/2,web_fs,COL_TEXT_BRIGHT,web,bw-24);
    s_web_login_btn[0]=470; s_web_login_btn[1]=by; s_web_login_btn[2]=bw; s_web_login_btn[3]=bh;
    ui_text_clip(470, by+43, FS_TINY, COL_TEXT_MUTED, TR("TOTP supported; CAPTCHA not yet supported.","2FA disponível. CAPTCHA não integrado."),bw);
    ui_rounded_rect(470, by+64, bw, 32, 8, COL_ELEVATED);
    ui_text(484,by+72,FS_SMALL,COL_TEXT_BRIGHT,TR("Import session JSON (SELECT)","Importar sessão JSON (SELECT)"));
    s_import_btn[0]=470;s_import_btn[1]=by+64;s_import_btn[2]=bw;s_import_btn[3]=32;
    ui_rounded_rect(470, by+104, bw, 32, 8, COL_ELEVATED);
    ui_text(484, by+112, FS_SMALL, COL_TEXT, TR("Advanced: existing token","Avançado: token existente"));
    s_qrtoken_btn[0]=470; s_qrtoken_btn[1]=by+104; s_qrtoken_btn[2]=bw; s_qrtoken_btn[3]=32;
    ui_text_clip(470, by+143, FS_SMALL, COL_BLURPLE,
        g_login.cancel_requested && g_login_active ? TR("Stopping login...","Cancelando login...") : ra_status(g_login.state), 440);
    ui_text_clip(470, by+170, FS_TINY, COL_TEXT_MUTED, TR("X: QR | Triangle: account | Square: token","X: QR / Triângulo: conta / Quadrado: token"),bw);
    if (g_login.error[0] || (!g_login.have_qr && g_msg[0])) {
        // Reserve the bottom of the screen for the error, even with saved accounts.
        ui_rect(16, SCREEN_H - 48, SCREEN_W - 32, 36, COL_ELEVATED);
        ui_text_clip(26, SCREEN_H - 38, FS_SMALL, COL_TEXT_BRIGHT, g_login.error[0]?g_login.error:g_msg, SCREEN_W - 52);
    }
    if (g_login.user_display[0] && !g_login.error[0])
        ui_text_clip(20, 470, FS_SMALL, COL_TEXT_MUTED, TR("Account recognized","Conta reconhecida"), 430);
}


static void pump_qr_login(void)
{
    if (!g_login_active) return;

    if (remoteauth_is_finished(&g_login)) {
        ra_state st = g_login.state;
        char tok[128];
        if (st == RA_DONE) snprintf(tok, sizeof(tok), "%s", g_login.token);
        remoteauth_join(&g_login);
        g_login_active = false;
        if (g_alt_pending) { int k=g_alt_pending;g_alt_pending=0;alternate_login(k);return; }
        if (g_web_pending) { g_web_pending = false; open_official_login(); return; }
        if (g_manual_pending) { g_manual_pending = false; do_manual_token(); return; }
        if (st == RA_DONE) {
            snprintf(g_token, sizeof(g_token), "%s", tok);
            g_state = ST_VALIDATING;
        } else {
            // Stop on failure; retry is explicit, and error remains visible.
            g_login.have_qr = false;
            console_logf("[app] login attempt ended (%d)", st);
            snprintf(g_msg, sizeof g_msg, TR("Login ended. Press X to retry.","Login encerrado. X para tentar novamente."));
        }
    }
}

#ifdef TPC_INTEGRATED_BG
/* Only one account/gateway owns a voice session at a time. */
static void bg_screen(void){
    int stopping=0;unsigned prev=0;
    while(bg4_live()||bg4_pending()){
        SceCtrlData p={0};sceCtrlPeekBufferPositive(0,&p,1);unsigned press=p.buttons&~prev;prev=p.buttons;
        if(press&SCE_CTRL_CIRCLE){vita2d_fini();sceKernelExitProcess(0);}
        if(press&SCE_CTRL_CROSS){unsigned char one=1;stopping=bg4_write(BG4_STOP,&one,1);}
        vita2d_start_drawing();vita2d_clear_screen();
        vita2d_pgf_draw_text(g_font,32,95,1.0f,0xffffffff,"ThePurpleChat - Background voice / Voz em segundo plano");
        vita2d_pgf_draw_text(g_font,32,165,1.0f,0xffffffff,stopping?"Stopping / Encerrando...":bg4_exists(BG4_MEDIA)?"Connected / Conectado":"Connecting / Conectando...");
        vita2d_pgf_draw_text(g_font,32,240,1.0f,0xffffffff,"X: End call and open chat / Encerrar e abrir chat");
        vita2d_pgf_draw_text(g_font,32,300,1.0f,0xffffffff,"O: Return to LiveArea / Voltar ao LiveArea");
        vita2d_end_drawing();vita2d_swap_buffers();sceKernelDelayThread(100000);
    }
}
#ifdef TPC_SHELL_VOICE_UI
static SceUID bg_auth_offer(bg4_request *req,tpc_auth_block **out){
    unsigned char random[12];static const char hex[]="0123456789abcdef";
    if(sceKernelGetRandomNumber(random,sizeof random)<0)return -1;
    memcpy(req->auth_name,"TPC-",4);
    for(unsigned i=0;i<sizeof random;i++){req->auth_name[4+2*i]=hex[random[i]>>4];req->auth_name[5+2*i]=hex[random[i]&15];}
    req->auth_name[28]=0;
    SceKernelAllocMemBlockOpt opt={0};opt.size=sizeof opt;
    /* VitaSDK headers before the enum rename may not expose ENABLE_OPEN.
       Upstream psp2common/kernel/sysmem.h defines its ABI bit as 0x00004000U. */
    opt.attr=0x00004000U;opt.flags=TPC_AUTH_OPEN_FLAGS;
    SceUID block=sceKernelAllocMemBlock(req->auth_name,SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,TPC_AUTH_BLOCK_SIZE,&opt);
    if(block<0)return block;
    void *base=NULL;if(sceKernelGetMemBlockBase(block,&base)<0||!base){sceKernelFreeMemBlock(block);return -1;}
    tpc_auth_block *p=base;tpc_auth_wipe(p,sizeof *p);
    p->magic=TPC_AUTH_MAGIC;p->issued=req->issued;snprintf(p->token,sizeof p->token,"%s",g_token);
    tpc_auth_set(p,TPC_AUTH_OFFER);*out=p;return block;
}
static void bg_auth_release(SceUID block,tpc_auth_block *p){
    if(p)tpc_auth_wipe(p,sizeof *p);
    if(block>=0)sceKernelFreeMemBlock(block);
}
#endif
static void bg_handoff(void){
    bg4_request req={0};
    if(!voice_media_ready()){browser_notify(TR("Wait for connected voice","Aguarde a chamada conectar"));return;}
    if(!tpc_auth_token_valid(g_token)){browser_notify(TR("Active session unavailable","Sessao ativa indisponivel"));return;}
    snprintf(req.guild,sizeof req.guild,"%s",voice_guild_id());snprintf(req.channel,sizeof req.channel,"%s",voice_channel_id());
    snprintf(req.account,sizeof req.account,"%s",g_me.id);req.mic=!voice_audio_muted();req.ptt=!!g_settings.push_to_talk;req.deaf=!!voice_deafened();req.magic=BG4_MAGIC;
    if(!bg4_id(req.guild,1)||!bg4_id(req.channel,0)||!bg4_id(req.account,0)||bg4_live()||bg4_pending()){browser_notify(TR("Background unavailable","Segundo plano indisponivel"));return;}
    sceIoMkdir(BG4_DIR,0777);
    if(sceIoGetstat(BG4_DIR,&(SceIoStat){0})<0){browser_notify(TR("Background storage unavailable","Armazenamento indisponivel"));return;}
    req.peer_count=voice_peer_audio_snapshot(req.peers,VOICE_PEER_AUDIO_MAX);
    #ifdef TPC_SHELL_VOICE_UI
    char loader_version[sizeof(APP_VERSION)-1];
    if(!bg4_exists("ur0:tai/VitaPartyVoice.suprx")||!bg4_read(BG4_DIR "/shell-loader-ready",loader_version,sizeof loader_version)||memcmp(loader_version,APP_VERSION,sizeof loader_version)){browser_notify(TR("Install VitaParty and reboot first","Instale VitaParty e reinicie primeiro"));return;}
    sceIoRemove(BG4_STOP);sceIoRemove(BG4_READY);sceIoRemove(BG4_MEDIA);sceIoRemove(BG4_FAILED);sceIoRemove(BG4_ACTIVE);
    /* Compare the foreground budget with the Shell's separate preflight. */
    SceKernelFreeMemorySizeInfo fg_mem={0};fg_mem.size=sizeof fg_mem;
    int fg_rc=sceKernelGetFreeMemorySize(&fg_mem);
    console_logf("[bg-handoff] foreground memory rc=%08x user=%d cdram=%d phycont=%d",(unsigned)fg_rc,fg_mem.size_user,fg_mem.size_cdram,fg_mem.size_phycont);
    req.issued=sceKernelGetSystemTimeWide();tpc_auth_block *auth=NULL;
    SceUID block=bg_auth_offer(&req,&auth);
    if(block<0){console_logf("[bg-handoff] RAM offer allocation rc=%08x",(unsigned)block);browser_notify(TR("Voice transfer memory unavailable","Memoria para transferencia indisponivel"));return;}
    /* Publish complete requests atomically: the shell polls this path. */
    const char *tmp=BG4_DIR "/request.tmp";sceIoRemove(tmp);
    if(!bg4_write(tmp,&req,sizeof req)||sceIoRename(tmp,BG4_REQUEST)<0){sceIoRemove(tmp);bg_auth_release(block,auth);browser_notify(TR("Could not request transfer","Falha ao solicitar transferencia"));return;}
    uint64_t until=sceKernelGetSystemTimeWide()+10000000ULL;
    while(sceKernelGetSystemTimeWide()<until&&tpc_auth_state(auth)==TPC_AUTH_OFFER&&!bg4_exists(BG4_FAILED))sceKernelDelayThread(50000);
    if(tpc_auth_state(auth)!=TPC_AUTH_ACK||bg4_exists(BG4_FAILED)||!voice_media_ready()){
        char reason=0;bg4_read(BG4_FAILED,&reason,1);
        unsigned state=tpc_auth_state(auth);int media=voice_media_ready();
        tpc_auth_set(auth,TPC_AUTH_CANCEL);sceIoRemove(BG4_REQUEST);bg_auth_release(block,auth);
        console_logf("[bg-handoff] rejected reason=%u state=%u media=%d; keeping call",(unsigned)(unsigned char)reason,state,media);
        const char *msg=reason=='M'?TR("Not enough free RAM; call kept","RAM insuficiente; chamada mantida"):reason=='B'?TR("Restart Vita before retrying; call kept","Reinicie o Vita antes de tentar; chamada mantida"):reason=='O'?TR("Shell RAM open failed; call kept","Falha ao abrir RAM no Shell; chamada mantida"):reason=='A'?TR("RAM authorization failed; call kept","Falha na autorizacao RAM; chamada mantida"):!media?TR("Voice disconnected during transfer","Voz desconectou durante a transferencia"):TR("Transfer timeout or refused; call kept","Transferencia sem resposta ou recusada; chamada mantida");
        browser_notify(msg);return;
    }
    /* The resident loader has copied the session into private RAM and
       accepted the memory preflight. Only now release foreground voice. */
    tpc_fg_publish(0);
    voice_set_muted(1);voice_leave();gateway_stop();tokenstore_lock();nl_wipe(g_token,sizeof g_token);
    tpc_auth_set(auth,TPC_AUTH_COMMIT);
    until=sceKernelGetSystemTimeWide()+3000000ULL;
    while(sceKernelGetSystemTimeWide()<until&&tpc_auth_state(auth)==TPC_AUTH_COMMIT)sceKernelDelayThread(50000);
    console_logf("[bg-handoff] RAM authorization commit state=%u",tpc_auth_state(auth));
    bg_auth_release(block,auth);console_pump();
    #else
    /* Obsolete separate-process test path does not support RAM authorization.
       Never weaken a password vault just to start the old service. */
    char saved[128]={0};int ok=tokenstore_protection()==TOKENSTORE_AUTOMATIC&&tokenstore_load(saved,sizeof saved)&&!strcmp(saved,g_token);
    nl_wipe(saved,sizeof saved);
    if(!ok){browser_notify(TR("Update to the integrated voice plugin","Atualize para o plugin de voz integrado"));return;}
    int rc=sceSysmoduleLoadModule(SCE_SYSMODULE_BG_APP_UTIL);
    if(rc<0){browser_notify(TR("Background module failed","Falha no modulo de segundo plano"));return;}
    tpc_fg_publish(0);voice_set_muted(1);voice_leave();gateway_stop();tokenstore_lock();nl_wipe(g_token,sizeof g_token);
    sceIoRemove(BG4_STOP);sceIoRemove(BG4_READY);sceIoRemove(BG4_MEDIA);sceIoRemove(BG4_FAILED);sceIoRemove(BG4_ACTIVE);
    req.issued=sceKernelGetSystemTimeWide();
    if(bg4_write(BG4_REQUEST,&req,sizeof req)){rc=sceBgAppUtilStartBgApp(0);if((unsigned)rc==0x80106502u)rc=sceBgAppUtilStartBgApp(1);}else rc=-1;
    if(rc<0)sceIoRemove(BG4_REQUEST);
    #endif
    vita2d_fini();sceKernelExitProcess(0);
}
#endif

int main(void)
{
    bool storage_ok=storage_prepare();
    if(storage_ok&&!update_recover_startup()){sceKernelExitProcess(0);return 0;}
    // Pin the main/render thread to CPU core 0; workers run on other cores.
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(),
                                         SCE_KERNEL_CPU_MASK_USER_0);

    // 16 MiB GPU vertex pool, 4x MSAA.
    vita2d_init_advanced_with_msaa(16 * 1024 * 1024, SCE_GXM_MULTISAMPLE_2X);
    vita2d_set_clear_color(COL_CHAT);
    g_font = vita2d_load_default_pgf();
    if(!storage_ok){
        /* No authentication or workers until the directory setup succeeds. */
        SceCtrlData pad={0};
        for(;;){
            vita2d_start_drawing();vita2d_clear_screen();
            vita2d_pgf_draw_text(g_font,32,100,1.0f,0xffffffff,"Storage setup failed / Falha no armazenamento.");
            vita2d_pgf_draw_text(g_font,32,150,1.0f,0xffffffff,"Check free space and ux0:data/discord.");
            vita2d_pgf_draw_text(g_font,32,200,1.0f,0xffffffff,"Circle: exit and retry / Circulo: sair e tentar novamente.");
            vita2d_end_drawing();vita2d_swap_buffers();
            sceCtrlPeekBufferPositive(0,&pad,1);
            if(pad.buttons&SCE_CTRL_CIRCLE){vita2d_fini();sceKernelExitProcess(0);return 0;}
        }
    }
    #ifdef TPC_INTEGRATED_BG
    tpc_fg_publish(0);sceIoRemove(TPC_FG_TRANSFER);sceIoMkdir(BG4_DIR,0777);
    if(party_installer_enabled())bg_screen();
    /* Never prompt for plugin installation on startup. Stop an old service if present. */
    if(bg4_exists(BG4_ACTIVE)){unsigned char one=1;bg4_write(BG4_STOP,&one,1);}
    #endif
    console_init(g_font);
    console_logf("[app] CPU MHz=%d GPU MHz=%d",scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency());
    SceKernelSystemSwVersion fw={0};fw.size=sizeof fw;
    if(sceKernelGetSystemSwVersion(&fw)>=0)console_logf("[app] firmware=0x%08X model=0x%X",(unsigned)fw.version,(unsigned)sceKernelGetModel());
    else console_logf("[app] firmware unavailable model=0x%X",(unsigned)sceKernelGetModel());
    store_init();

    net_app_path(g_cacert, sizeof(g_cacert), "data/cacert.pem");
    // Parse the CA bundle once; shared by every TLS connection.
    ca_bundle_init(g_cacert);

    char freg[256], fsemi[256], fatlas[256];
    net_app_path(freg,   sizeof(freg),   "data/fonts/Inter-Regular.ttf");
    net_app_path(fsemi,  sizeof(fsemi),  "data/fonts/Inter-SemiBold.ttf");
    net_app_path(fatlas, sizeof(fatlas), "data/emoji_atlas.png");
    if (!ui_init(freg, fsemi, fatlas)) console_logf("ui_init: font load FAILED");
    settings_load();  // load settings + apply theme/font before first draw
    while(settings_locked()) {
        char password[256]={0};
        int ok=ime_get_secret(TR("Discord - Unlock Password","Discord - Senha de desbloqueio"),password,sizeof password)&&settings_check_password(password);
        volatile char *wipe=password;for(size_t i=0;i<sizeof password;i++)wipe[i]=0;
        if(ok)break;
        sceKernelDelayThread(1000000);
    }

    /* Beta 2: no plugin installation or installer prompt at app startup. */

    /* Encrypted persistent sessions are automatic by default. Prompt only
       when the user previously opted into password protection (or has an
       older password vault). Cancellation leaves those records untouched. */
    int protection=tokenstore_protection();
    if(protection==TOKENSTORE_AUTOMATIC){
        if(!tokenstore_open(NULL,true))console_logf("[vault] automatic encrypted storage unavailable");
    }else if(protection==TOKENSTORE_PASSWORD){
        unsigned failures=0;
        for(;;){
            char pass[256]={0};
            if(!ime_get_secret(TR("Unlock personal vault (Cancel: temporary)","Abrir cofre pessoal (Cancelar: temporária)"),pass,sizeof pass)){
                nl_wipe(pass,sizeof pass);break;
            }
            bool opened=tokenstore_open(pass,true);
            nl_wipe(pass,sizeof pass);
            if(opened)break;
            if(++failures>5)failures=5;
            sceKernelDelayThread(1000000u*failures);
        }
    }else console_logf("[vault] keyring unreadable; persistent storage unavailable");
    console_logf("[app] startup");
    // Bring up sceNet + net_lock before imagecache_init spawns its TLS worker.
    // ST_BOOT polls net_is_connected() while Wi-Fi associates.
    int net_mod_ok = (net_init() == 0);
    g_state = net_mod_ok ? ST_BOOT : ST_NONET;
    if (!net_mod_ok) console_logf("[app] net_init FAILED");

#ifdef CORDLESS_AUTOEXIT
    // Headless gateway probe for Vita3K using the persisted token.
    net_wait_for_connection(15000);
    tokenstore_load(g_token, sizeof(g_token));
    console_logf("=== headless gateway probe ===");
    if (g_token[0]) {
        gateway_start(g_token, g_cacert);
        for (int i = 0; i < 100; i++) {  // wait up to ~20s for READY
            store_lock(); bool rdy = store_ready(); store_unlock();
            if (rdy) break;
            sceKernelDelayThread(200 * 1000);
        }
        store_lock();
        int gc = 0; guild *gs = store_guilds(&gc);
        console_logf("[test] READY=%d guilds=%d", store_ready(), gc);
        for (int i = 0; i < gc && i < 5; i++)
            console_logf("[test]   %s (%d channels)", gs[i].name, gs[i].channel_count);
        store_unlock();
        clipboard_clear_local(); inlinekbd_close(); voice_leave(); gateway_stop();
    } else {
        console_logf("[test] no stored token; log in first");
    }
    console_logf("=== headless probe done ===");
    for (int f = 0; f < 3; f++) {
        vita2d_start_drawing(); vita2d_clear_screen(); console_draw();
        vita2d_end_drawing(); vita2d_swap_buffers();
    }
    if(g_workers_started)imagecache_fini();
    tokenstore_lock(); nl_wipe(g_token,sizeof g_token); nl_wipe(s_qr_accts,sizeof s_qr_accts);
    vita2d_fini(); net_finish(); sceKernelExitProcess(0);
#endif

    SceCtrlData pad, prev;
    memset(&prev, 0, sizeof(prev));
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    // Front-panel touch gesture state (tap vs drag).
    bool tw_down = false; int tw_dx = 0, tw_dy = 0, tw_ly = 0;
    bool tw_moved = false;

    // No in-app exit button: the render loop runs until the OS ends the process.
    int frame=0;
    unsigned perf_drawn=0,perf_idle=0,overlay_fps10=0;
    char overlay[240]="",cpu_load[48]="--";
    uint64_t prev_idle[4]={0},prev_cpu_time=0;
    unsigned long long perf_start=clock_ms(),perf_pump=0,perf_draw=0,perf_swap=0;
    bool call_screen_locked=false,call_screen_guard=false;
    uint64_t call_power_next=0,call_unlock_start=0;
#ifdef TPC_INTEGRATED_BG
    uint64_t fg_next=0;unsigned fg_prev=0;
#endif
    for (;;) {
        // Reclaim retired textures only after the preceding GPU scene completed.
        console_pump();
        browser_gpu_maintenance();
        unsigned long long loop_now=clock_ms();
        if(loop_now-perf_start>=5000){
            if(g_state==ST_HOME&&store_ready())console_dbgf("[perf] frames=%u idle=%u elapsed_ms=%llu fps_x10=%llu image_ms=%llu draw_ms=%llu swap_ms=%llu economy=%d",
                perf_drawn,perf_idle,loop_now-perf_start,(unsigned long long)perf_drawn*10000/(loop_now-perf_start),perf_pump,perf_draw,perf_swap,g_settings.low_battery);
            overlay_fps10=(unsigned)((unsigned long long)perf_drawn*10000/(loop_now-perf_start));
            if(g_settings.perf_overlay||console_perf_logging()){
                SceKernelSystemInfo sys={0};sys.size=sizeof sys;uint64_t tm=(uint64_t)sceKernelGetSystemTimeWide();
                if(sceKernelGetSystemInfo(&sys)>=0){int loads[3]={-1,-1,-1};for(int k=0;k<3;k++){uint64_t idle=0;memcpy(&idle,&sys.cpuInfo[k].idleClock,sizeof idle);if(prev_cpu_time&&tm>prev_cpu_time&&idle>=prev_idle[k]){uint64_t elapsed=tm-prev_cpu_time,di=idle-prev_idle[k];if(di<=elapsed)loads[k]=(int)(100-(di*100/elapsed));}prev_idle[k]=idle;}
                    if(console_perf_logging()&&loads[0]>=0&&loads[1]>=0&&loads[2]>=0)console_logf("[perf] CPU_core_percent=%d/%d/%d",loads[0],loads[1],loads[2]);
                    if(loads[0]>=0&&loads[1]>=0&&loads[2]>=0)snprintf(cpu_load,sizeof cpu_load,"%d/%d/%d%%",loads[0],loads[1],loads[2]);else snprintf(cpu_load,sizeof cpu_load,"--");prev_cpu_time=tm;
                }else{prev_cpu_time=0;snprintf(cpu_load,sizeof cpu_load,"--");}
                SceKernelFreeMemorySizeInfo mem={0};mem.size=sizeof mem;int rc=sceKernelGetFreeMemorySize(&mem);int t=scePowerGetBatteryTemp();char temp[24];if(t>=0)snprintf(temp,sizeof temp,"%d.%02d C",t/100,t%100);else snprintf(temp,sizeof temp,"--");if(rc>=0)snprintf(overlay,sizeof overlay,"FPS %u.%u | CPU %s (%d MHz) | GPU %d MHz | RAM %d MiB | VRAM %d MiB | BAT %s",overlay_fps10/10,overlay_fps10%10,cpu_load,scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),mem.size_user/1048576,mem.size_cdram/1048576,temp);else snprintf(overlay,sizeof overlay,"FPS %u.%u | CPU %s (%d MHz) | GPU %d MHz | BAT %s",overlay_fps10/10,overlay_fps10%10,cpu_load,scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),temp);}
            if(!g_settings.perf_overlay&&!console_perf_logging())prev_cpu_time=0;
            if(console_perf_logging()){
                SceKernelFreeMemorySizeInfo lm={0};lm.size=sizeof lm;
                if(sceKernelGetFreeMemorySize(&lm)>=0)console_logf("[perf] fps_x10=%u RAM_free_MiB=%u VRAM_free_MiB=%u CPU_MHz=%d GPU_MHz=%d battery_temp_x100=%d",overlay_fps10,(unsigned)(lm.size_user/1048576),(unsigned)(lm.size_cdram/1048576),scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetBatteryTemp());
            }
            perf_start=loop_now;perf_drawn=perf_idle=0;perf_pump=perf_draw=perf_swap=0;
        }
        frame++;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        unsigned pressed = pad.buttons & ~prev.buttons;
        prev = pad;
        /* Prevent only the automatic suspend timer while a call is active.
         * Do not disable the physical power button or modify system settings. */
        uint64_t power_now=(uint64_t)sceKernelGetSystemTimeWide();
#ifdef TPC_INTEGRATED_BG
        unsigned fg=party_installer_enabled()&&g_state==ST_HOME&&voice_active()?(voice_media_ready()?2u:1u):0u;
        if(fg!=fg_prev||(fg&&power_now>=fg_next)){tpc_fg_publish(fg);fg_prev=fg;fg_next=power_now+2000000ULL;}
#endif
        if(voice_active()){
            if(power_now>=call_power_next){
                int pr=sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
                if(pr<0&&call_power_next==0)console_logf("[call-lock] power tick rc=%d",pr);
                call_power_next=power_now+10000000ULL;
            }
        }else call_power_next=0;
        if(browser_wants_call_screen_lock()&&g_state==ST_HOME&&voice_media_ready()&&!call_screen_locked&&!browser_video_modal_active()&&!inlinekbd_active()){
            call_screen_locked=true;call_unlock_start=0;tw_down=false;
            voice_audio_ptt_set(false);
            /* Black fallback if the display-off API is not honored by firmware. */
            vita2d_start_drawing();vita2d_clear_screen();vita2d_draw_rectangle(0,0,960,544,0xff000000);vita2d_end_drawing();vita2d_swap_buffers();
            int rc=scePowerRequestDisplayOff();console_logf("[call-lock] display off rc=%d",rc);
        }
        if(call_screen_locked){
            voice_audio_ptt_set(false);tw_down=false;
            if(pad.buttons&SCE_CTRL_START){if(!call_unlock_start)call_unlock_start=power_now;}
            else call_unlock_start=0;
            if(!voice_active()||g_state!=ST_HOME||(call_unlock_start&&power_now-call_unlock_start>=1000000ULL)){
                call_screen_locked=false;call_screen_guard=true;call_unlock_start=0;
                int rc=scePowerRequestDisplayOn();console_logf("[call-lock] display on rc=%d",rc);
                browser_notify(TR("Screen unlocked","Tela desbloqueada"));
            }else{
                /* Keep voice/network workers running, skip UI and accidental input. */
                sceKernelDelayThread(20000);continue;
            }
        }
        if(call_screen_guard){
            SceTouchData lock_touch={0};int down=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&lock_touch,1)>=0&&lock_touch.reportNum>0;
            if(!pad.buttons&&!down)call_screen_guard=false;
            tw_down=false;voice_audio_ptt_set(false);sceKernelDelayThread(20000);continue;
        }
        // Exclusive video upload: bypass normal input, chat rendering, media
        // pumping and navigation. The network gateway/voice workers stay alive.
        static bool video_touch_down=true;
        if(g_state==ST_HOME&&browser_video_modal_active()){
            tw_down=false;voice_audio_ptt_set(false);
            SceTouchData vd={0};bool down=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&vd,1)>=0&&vd.reportNum>0;
            bool tap=down&&!video_touch_down;video_touch_down=down;
            browser_video_modal_input(pressed,tap?vd.report[0].x/2:0,tap?vd.report[0].y/2:0,tap);
            if(browser_video_modal_active()){
                vita2d_start_drawing();vita2d_clear_screen();browser_video_modal_draw();
                vita2d_end_drawing();vita2d_swap_buffers();
            }
            continue;
        }
        video_touch_down=true;
        voice_audio_ptt_set(g_state==ST_HOME && !inlinekbd_active() && voice_active() && (pad.buttons&SCE_CTRL_SELECT));

        // Give the system keyboard exclusive ownership of rendering and input.
        static int ime_touch_down=1;
        if (inlinekbd_active()) {
            tw_down = false;
            vita2d_start_drawing(); vita2d_clear_screen();
            if(!inlinekbd_system_modal()){
                if(g_state==ST_HOME)browser_draw();
                else if(g_state==ST_QR){draw_qr();if(g_login_edit)inlinekbd_draw(login_edit_label());}
            }
            vita2d_end_drawing();
            inlinekbd_present(); vita2d_swap_buffers();
            if(g_state==ST_HOME&&!inlinekbd_system_modal()){SceTouchData it={0};int td=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&it,1)>=0&&it.reportNum>0;if(td&&!ime_touch_down)inlinekbd_format_touch(it.report[0].x/2,it.report[0].y/2);ime_touch_down=td;}
            if(inlinekbd_format_input(pressed,pad.buttons)){}
            else if(pressed&SCE_CTRL_START)inlinekbd_request_finish(0);
            else if((pressed&SCE_CTRL_SELECT)&&!inlinekbd_system_modal())inlinekbd_request_finish(1);
            if(g_login_edit)login_ime_pump();
            else if(g_state==ST_HOME)browser_ime_pump();
            else inlinekbd_pump(); // recover orphaned IME even after a screen transition
            // Do not turn the keyboard's dismiss touch into a chat tap.
            tw_down=true;tw_moved=true;
            continue;
        }

        ime_touch_down=1;
        switch (g_state) {
            case ST_QR: {
                // Add an account / log in via token: Triangle or tap the button.
                if(g_native_thread>=0){if(pressed&SCE_CTRL_CIRCLE)g_native_cancel=true;break;}
                if(g_login_form){
                    if(pressed&SCE_CTRL_CIRCLE){begin_qr_login();break;}
                    if(pressed&SCE_CTRL_UP)g_form_focus=(g_form_focus+3)%4;
                    if(pressed&SCE_CTRL_DOWN)g_form_focus=(g_form_focus+1)%4;
                    int action=(pressed&SCE_CTRL_CROSS)?g_form_focus:-1;
                    SceTouchData td;sceTouchPeek(SCE_TOUCH_PORT_FRONT,&td,1);
                    bool down=td.reportNum>0;
                    if(down&&!tw_down){int x=td.report[0].x/2,y=td.report[0].y/2;if(x>=230&&x<730){
                        if(y>=121&&y<193)action=0;
                        else if(y>=210&&y<282)action=1;
                        else if(y>=310&&y<356)action=2;
                        else if(y>=368&&y<406)action=3;
                    }}
                    tw_down=down;
                    if(action>=0){g_form_focus=action;if(action<2)login_edit_field(action+1);else if(action==2)submit_login_form();else begin_qr_login();}
                    break;
                }
                if(g_mfa_select){
                    if(pressed&SCE_CTRL_CIRCLE){g_mfa_select=false;nl_wipe(&g_native,sizeof g_native);snprintf(g_msg,sizeof g_msg,"2FA cancelled.");}
                    else if((pressed&SCE_CTRL_CROSS)&&(g_native.methods&NL_METHOD_TOTP))enter_mfa_code(NL_METHOD_TOTP);
                    else if((pressed&SCE_CTRL_TRIANGLE)&&(g_native.methods&NL_METHOD_SMS))enter_mfa_code(NL_METHOD_SMS);
                    else if((pressed&SCE_CTRL_SQUARE)&&(g_native.methods&NL_METHOD_BACKUP))enter_mfa_code(NL_METHOD_BACKUP);
                    break;
                }
                if (pressed & SCE_CTRL_TRIANGLE) { alternate_login(1); break; }
                if (pressed & SCE_CTRL_SELECT) { alternate_login(2); break; }
                if (pressed & SCE_CTRL_SQUARE) { do_manual_token(); break; }
                if ((pressed & SCE_CTRL_CROSS) && !g_login_active) { begin_qr_login(); break; }
                if ((pressed & SCE_CTRL_CIRCLE) && g_login_active) g_login.cancel_requested = true;
                SceTouchData td;
                sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);
                bool qdown = td.reportNum > 0;
                int qx = qdown ? td.report[0].x / 2 : 0;
                int qy = qdown ? td.report[0].y / 2 : 0;
                if (qdown && !tw_down) {
                    // Tap a saved-account row: log straight in from its token.
                    for (int i = 0; i < s_qr_nacct; i++) {
                        if (qx >= s_qracct_hit[i][0] && qx < s_qracct_hit[i][0] + s_qracct_hit[i][2] &&
                            qy >= s_qracct_hit[i][1] && qy < s_qracct_hit[i][1] + s_qracct_hit[i][3]) {
                            pick_saved_account(i);
                            break;
                        }
                    }
                    if (g_state == ST_QR && s_web_login_btn[2] &&
                        qx >= s_web_login_btn[0] && qx < s_web_login_btn[0]+s_web_login_btn[2] &&
                        qy >= s_web_login_btn[1] && qy < s_web_login_btn[1]+s_web_login_btn[3]) {
                        alternate_login(1);
                    }
                    if(g_state==ST_QR && s_import_btn[2] && qx>=s_import_btn[0] && qx<s_import_btn[0]+s_import_btn[2] && qy>=s_import_btn[1] && qy<s_import_btn[1]+s_import_btn[3])alternate_login(2);
                    // Tap the advanced token button.
                    if (g_state == ST_QR && s_qrtoken_btn[2] &&
                        qx >= s_qrtoken_btn[0] && qx < s_qrtoken_btn[0] + s_qrtoken_btn[2] &&
                        qy >= s_qrtoken_btn[1] && qy < s_qrtoken_btn[1] + s_qrtoken_btn[3]) {
                        do_manual_token();
                    }
                }
                tw_down = qdown;
                break;
            }
            case ST_HOME: if (store_ready()) {
                // Skip UI input until READY is parsed.
                browser_input(pressed, pad.buttons, (int)pad.ly - 128);

                // Front touch: tap (select/open) + drag (scroll). The panel
                // reports 1920x1088 for a 960x544 screen, so halve.
                SceTouchData td;
                sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);
                bool down = td.reportNum > 0;
                int tx = down ? td.report[0].x / 2 : 0;
                int ty = down ? td.report[0].y / 2 : 0;
                if (down) {
                    if (!tw_down) { tw_dx = tx; tw_dy = ty; tw_ly = ty; tw_moved = false; }
                    else {
                        if (abs(tx - tw_dx) > 10 || abs(ty - tw_dy) > 10) tw_moved = true;
                        // Scroll only on moves of 3px+; the anchor (tw_ly) advances only when we scroll.
                        if (tw_moved) {
                            int ddy = ty - tw_ly;
                            if (ddy <= -3 || ddy >= 3) {
                                browser_touch(tx, ty, ddy, false);
                                tw_ly = ty;
                            }
                        }
                    }
                } else if (tw_down && !tw_moved) {
                    browser_touch(tw_dx, tw_dy, 0, true);  // tap
                }
                tw_down = down;
            }
                #ifdef TPC_INTEGRATED_BG
                if(party_installer_enabled()&&(browser_wants_background_voice()||tpc_fg_take_transfer())){bg_handoff();break;}
                #endif
                if(browser_video_modal_active()){tw_down=false;break;}
                // Gateway 4004 (token invalidated): stop gateway, clear saved login, back to QR.
                if (gateway_auth_failed()) {
                    console_logf("[app] gateway auth failed; clearing saved login");
                    clipboard_clear_local(); inlinekbd_close(); voice_leave(); gateway_stop();
                    g_app_started = false;
                    imagecache_set_account(NULL);
                    store_lock(); store_clear_guilds(); store_unlock();
                    if (g_me.id[0]) accounts_remove(g_me.id);
                    tokenstore_clear();
                    g_token[0] = '\0';
                    g_me.username[0] = '\0';
                    begin_qr_login();
                    snprintf(g_msg, sizeof(g_msg), TR("Discord signed you out \xE2\x80\x94 scan again.","Sessão encerrada pelo Discord. Entre novamente."));
                    break;
                }
                // Logout via the Settings -> Log Out button.
                if (browser_wants_logout()) {
                    clipboard_clear_local(); inlinekbd_close(); voice_leave(); gateway_stop();
                    g_app_started = false;
                    imagecache_set_account(NULL);
                    store_lock(); store_clear_guilds(); store_unlock();
                    if (g_me.id[0]) accounts_remove(g_me.id);  // forget this account
                    tokenstore_clear();
                    g_token[0] = '\0';
                    g_me.username[0] = '\0';
                    begin_qr_login();
                }
                // Switch to another saved account: re-validate with its token.
                {
                    char swtok[128];
                    if (browser_pending_switch(swtok, sizeof(swtok))) {
                        clipboard_clear_local(); inlinekbd_close(); voice_leave(); gateway_stop();
                        g_app_started = false;
                        imagecache_set_account(NULL);
                        store_lock(); store_clear_guilds(); store_unlock();
                        snprintf(g_token, sizeof(g_token), "%s", swtok);
                        g_state = ST_VALIDATING;
                    } else if (browser_wants_add_account()) {
                        clipboard_clear_local(); inlinekbd_close(); voice_leave(); gateway_stop();
                        g_app_started = false;
                        imagecache_set_account(NULL);
                        store_lock(); store_clear_guilds(); store_unlock();
                        g_token[0] = '\0';
                        begin_qr_login();  // keep saved roster; add a new one
                    }
                }
                break;
            default: break;
        }

        if(g_state==ST_HOME&&browser_video_modal_active())continue;
        pump_qr_login();
        pump_native_login();
        if (inlinekbd_active()) continue;
        unsigned long long phase=clock_ms();
        if(g_workers_started)imagecache_pump();  // workers start only after update check
        perf_pump+=clock_ms()-phase;

        // Startup update: no Discord session, audio or image workers yet.
        if(g_state==ST_BOOT){
            static bool first_frame,checked,notice_started,notice_shown;static notice_state previous_notice=NOTICE_OFF;static unsigned long long finished;
            int pc=0;update_state us=update_poll(&pc);
            if(first_frame&&net_is_connected()&&!checked){checked=true;update_start(g_cacert);us=update_poll(&pc);}
            if(notice_started){
                notice_state ns=notice_poll();
                if(ns!=previous_notice){notice_shown=false;previous_notice=ns;}
                if(ns==NOTICE_OFF||ns==NOTICE_CLEAR){boot_after_network();continue;}
                if(notice_shown&&(pressed&SCE_CTRL_CIRCLE)){sceKernelExitProcess(0);return 0;}
                if(ns!=NOTICE_CHECKING&&notice_shown&&(pressed&SCE_CTRL_CROSS)){boot_after_network();continue;}
                vita2d_start_drawing();vita2d_clear_screen();
                if(ns==NOTICE_CHECKING){
                    draw_loading(TR("Checking safety notices...","Verificando avisos de segurança..."),frame);
                    ui_text(60,SCREEN_H-55,FS_BODY,COL_TEXT,TR("Circle: exit","Círculo: sair"));
                }else{
                    ui_rounded_rect(36,70,SCREEN_W-72,380,16,COL_ELEVATED);
                    ui_text(62,105,FS_HEADER,COL_RED,TR("Safety notice","Aviso de segurança"));
                    if(ns==NOTICE_WARNING){
                        ui_text(62,170,FS_BODY,COL_TEXT,TR("Account suspension risk reported.","Risco de suspensão de contas reportado."));
                        ui_text(62,210,FS_BODY,COL_TEXT,TR("We recommend stopping use of this unofficial client.","Recomendamos interromper o uso deste cliente não oficial."));
                    }else if(ns==NOTICE_ADVISORY){
                        ui_text(62,170,FS_BODY,COL_TEXT,TR("This unofficial client carries an account risk.","Este cliente não oficial apresenta risco para a conta."));
                        ui_text(62,210,FS_BODY,COL_TEXT,TR("Avoid using an account you cannot afford to lose.","Evite utilizar uma conta que você não pode perder."));
                    }else{
                        ui_text(62,170,FS_BODY,COL_TEXT,TR("Could not verify the current safety notice.","Não foi possível verificar o aviso de segurança atual."));
                        ui_text(62,210,FS_BODY,COL_TEXT,TR("This does not mean the service is safe.","Isso não significa que o serviço esteja seguro."));
                    }
                    ui_text(62,315,FS_BODY,COL_TEXT_BRIGHT,TR("Circle: exit (recommended)","Círculo: sair (recomendado)"));
                    ui_text(62,365,FS_BODY,COL_TEXT_MUTED,TR("X: continue at your own risk","X: continuar por sua conta e risco"));
                }
                ui_prime_glyphs();vita2d_end_drawing();vita2d_swap_buffers();
                notice_shown=true;
                continue;
            }
            if((pressed&SCE_CTRL_CIRCLE)&&(us==UP_CHECKING||us==UP_DOWNLOADING||us==UP_VERIFYING))update_cancel();
            char status[160];
            switch(us){
            case UP_CHECKING:snprintf(status,sizeof status,"%s",TR("Checking for updates...","Verificando atualizações..."));break;
            case UP_DOWNLOADING:snprintf(status,sizeof status,TR("Downloading update... %d%%","Baixando atualização... %d%%"),pc);break;
            case UP_VERIFYING:snprintf(status,sizeof status,"%s",TR("Verifying and preparing update...","Verificando e preparando atualização..."));break;
            case UP_READY:snprintf(status,sizeof status,"%s",TR("Installing and restarting...","Instalando e reiniciando..."));break;
            case UP_CURRENT:snprintf(status,sizeof status,"%s",TR("Up to date. Starting Discord...","Atualizado. Iniciando Discord..."));break;
            case UP_MANUAL:snprintf(status,sizeof status,"%s",TR("Update saved. Install VPK in VitaShell.","Atualização salva. Instale o VPK pelo VitaShell."));break;
            case UP_FAILED:snprintf(status,sizeof status,"%s",TR("Update unavailable. Starting Discord...","Atualização indisponível. Iniciando Discord..."));break;
            case UP_CANCELLED:snprintf(status,sizeof status,"%s",TR("Update skipped. Starting Discord...","Atualização ignorada. Iniciando Discord..."));break;
            default:snprintf(status,sizeof status,"%s",TR("Connecting to Wi-Fi...","Conectando ao Wi-Fi..."));break;
            }
            vita2d_start_drawing();vita2d_clear_screen();draw_loading(status,frame);
            if(us==UP_DOWNLOADING){
                ui_rounded_rect(280,SCREEN_H-112,400,12,6,COL_ELEVATED);
                if(pc>0)ui_rounded_rect(280,SCREEN_H-112,4*pc,12,6,COL_BLURPLE);
            }
            ui_prime_glyphs();vita2d_end_drawing();vita2d_swap_buffers();
            if(!first_frame){first_frame=true;update_confirm_boot();}
            if(us==UP_READY){
                vita2d_wait_rendering_done();vita2d_fini();net_finish();
                update_commit();sceKernelExitProcess(0);return 0;
            }
            if(us==UP_CURRENT||us==UP_FAILED||us==UP_CANCELLED||us==UP_MANUAL){
                if(!finished)finished=clock_ms();
                if(clock_ms()-finished>=(us==UP_MANUAL?2500:600)){notice_started=true;notice_start(g_cacert);}
            }
            continue;
        }

        // Validation runs off the render thread, allowing cancel and diagnostics.
        if (g_state == ST_VALIDATING) {
            vita2d_start_drawing();
            vita2d_clear_screen();
            if (pressed & SCE_CTRL_CIRCLE) g_validate_cancel = true;
            if (g_validate_cancel && g_validate_thread < 0) { g_validate_cancel = false; g_validate_tries = 0; begin_qr_login(); continue; }
            draw_loading(g_validate_cancel ? TR("Cancelling request...","Cancelando requisição...") : TR("Fetching account JSON... (Circle: cancel)","Carregando conta... (Círculo: cancelar)"), frame);
            ui_prime_glyphs();
            vita2d_end_drawing();
            vita2d_swap_buffers();
            validate_token();
            continue;
        }

        if (g_state == ST_HOME && !store_ready() && ((pressed & SCE_CTRL_CIRCLE) || (g_gateway_started && clock_ms()-g_gateway_started > 90000))) {
            console_logf("[app] gateway READY not received; returning to login (%s)", gateway_status());
            gateway_stop(); g_app_started = false; begin_qr_login();
            snprintf(g_msg, sizeof g_msg, TR("Gateway not ready. Saved login kept.","Gateway indisponível. Sessão mantida.")); continue;
        }

        // Idle skip: redraw home only on input, change, or animation.
        if (g_state == ST_HOME && store_ready()) {
            static unsigned s_last_rev = 0;
            static int      s_last_draw_f = 0;
            bool had_input = pressed || pad.buttons ||
                             pad.lx < 96 || pad.lx > 160 || pad.ly < 96 || pad.ly > 160 ||
                             tw_down;
            unsigned rev = store_msg_rev();
            bool need = !g_settings.low_battery || had_input || browser_wants_redraw() ||
                        imagecache_animating() || imagecache_uploaded() ||
                        rev != s_last_rev || (frame - s_last_draw_f) >= 9;
            if (!need) {
                // Live front-touch read (peek goes stale while skipping); paces us too.
                SceTouchData tdw={0};
                int touch_read=sceTouchRead(SCE_TOUCH_PORT_FRONT, &tdw, 1);
                if (touch_read>0 && tdw.reportNum == 0) { perf_idle++;browser_ime_pump(); continue; }
            }
            s_last_rev = rev; s_last_draw_f = frame;
        }

        phase=clock_ms();
        vita2d_start_drawing();
        vita2d_clear_screen();
        switch (g_state) {
            case ST_NONET: ui_text(60, 120, FS_HEADER, COL_RED, TR("No network. Check Wi-Fi and relaunch.","Sem rede. Verifique o Wi-Fi e reinicie.")); break;
            case ST_QR:    draw_qr();      break;
            case ST_HOME: {
                // Show the loading screen until READY has populated the store.
                if (store_ready()) browser_draw();
                else {
                    char status[160]; snprintf(status, sizeof status, TR("Discord gateway: %s (Circle: return)","Gateway Discord: %s (Círculo: voltar)"), gateway_status());
                    draw_loading(status, frame);
                    ui_prime_glyphs();  // warm the glyph atlas during the idle load
                }
                break;
            }
            default:       draw_loading(TR("Loading\xE2\x80\xA6","Carregando..."), frame); break;
        }
        if(g_state==ST_HOME&&store_ready()&&g_settings.perf_overlay&&overlay[0]){
            char security[240];
            snprintf(security,sizeof security,"VAULT %s | WS %s | VOICE %s | MIC %s | ENC CACHE %u MiB",
                tokenstore_unlocked()?"ENCRYPTED":"TEMP",gateway_status(),
                voice_media_ready()?"KEYS READY":voice_active()?"CONNECTING":"OFF",
                voice_audio_muted()?"MUTED":voice_active()?"UNMUTED":"OFF",imagecache_disk_bytes()/1048576u);
            ui_rounded_rect(68,SCREEN_H-43,SCREEN_W-72,42,4,RGBA8(0,0,0,210));
            ui_text_clip(74,SCREEN_H-40,FS_TINY,RGBA8(255,255,255,255),security,SCREEN_W-82);
            ui_text_clip(74,SCREEN_H-20,FS_TINY,RGBA8(255,255,255,255),overlay,SCREEN_W-82);
        }
        vita2d_end_drawing();
        perf_draw+=clock_ms()-phase;phase=clock_ms();
        inlinekbd_present();
        vita2d_swap_buffers();
        perf_swap+=clock_ms()-phase;perf_drawn++;

        // Pump the inline (libime) message keyboard outside the GXM scene,
        // after the swap. No-op unless a message is being composed.
        browser_ime_pump();
    }
}
