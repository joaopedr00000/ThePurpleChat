#include "ui/imagecache.h"
#include "api/discord.h"
#include "net_common.h"
#include "console.h"
#include "tls/https_get.h"
#include "model/store.h"
#include "auth/tokenstore.h"
#include "auth/privatefile.h"
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>

#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include <psp2/rtc.h>

#include <webp/decode.h>
#include <webp/demux.h>

#include "stb_image.h"

// Cache slots: sized to hold every avatar/icon visible at once.
#define CACHE_N     192
#define MAX_FRAMES  16  // animation frames kept per GIF
#define GRAVE_MAX   256  // deferred-free texture slots

#define IMG_MAX_BYTES (6 * 1024 * 1024)
#define IMG_URL_CAP 2048
#define GPU_BUDGET (24u * 1024u * 1024u)

// E_DECODED: the worker has decoded the bytes to RGBA; the render pump uploads
// that RGBA to GPU textures.
typedef enum { E_EMPTY, E_QUEUED, E_FETCHING, E_DECODED, E_READY, E_FAILED } estate;

// Max pending fetches at once; excess requests are not enqueued.
#define QUEUE_MAX 16

typedef struct {
    char            url[IMG_URL_CAP];
    size_t          gpu_bytes;
    estate          state;
    unsigned char  *rgba;  // worker-decoded frames, contiguous rgba_n*w*h*4
    int             rgba_w, rgba_h, rgba_n;
    int             rgba_delay[MAX_FRAMES];  // per-frame delay ms (animation)
    vita2d_texture *frames[MAX_FRAMES];
    int             cum_ms[MAX_FRAMES];  // cumulative end time of each frame
    int             nframes;  // 1 for a static image
    int             total_ms;  // animation loop length
    unsigned        used;  // LRU tick
    unsigned        retry_at;
    unsigned        seen_frame;  // render frame this was last requested
} entry;

static entry     s_cache[CACHE_N];
static SceUID    s_mutex;
static SceUID    s_thread = -1;
static volatile int s_run;
static int s_paused;
void imagecache_pause(bool paused){__atomic_store_n(&s_paused,paused?1:0,__ATOMIC_RELEASE);}
static bool imagecache_paused(void){return __atomic_load_n(&s_paused,__ATOMIC_ACQUIRE)!=0;}
static char      s_cacert[256];
static unsigned  s_tick;
static unsigned  s_frame = 2;  // render-frame counter (bumped in pump)

// Evicted textures queue here and are freed in pump() after the GPU is idle.
static vita2d_texture *s_graveyard[GRAVE_MAX];
static int s_ngrave;
static size_t s_gpu_bytes;
static int s_evicts;  // diagnostics: READY entries evicted


// All persistent images use an account-specific key. Temporary sessions use RAM.
#define IMGCACHE_DIR "ux0:data/tpc-demo/cache/images"
#define LEGACY_CACHE "ux0:data/tpc-demo/cache/legacy-images"
static unsigned char s_disk_key[32];
static bool s_disk_enabled;
static unsigned s_disk_bytes;
unsigned imagecache_disk_bytes(void){return __atomic_load_n(&s_disk_bytes,__ATOMIC_RELAXED);}
static bool disk_path(const char *url,char *out,size_t cap){
    if(!s_disk_enabled)return false;
    unsigned char hash[32];char hex[33];
    if(mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),s_disk_key,32,
        (const unsigned char*)url,strlen(url),hash)!=0)return false;
    for(int i=0;i<16;i++)snprintf(hex+i*2,3,"%02x",hash[i]);
    mbedtls_platform_zeroize(hash,sizeof hash);
    return snprintf(out,cap,"%s/%s",IMGCACHE_DIR,hex)<(int)cap;
}
static unsigned char *disk_read(const char *path,int *outn){
    unsigned char *buf=NULL;size_t n=0;
    if(privatefile_read(path,s_disk_key,IMG_MAX_BYTES,&buf,&n)!=1||!n){free(buf);return NULL;}
    *outn=(int)n;return buf;
}
static void disk_write(const char *path,const unsigned char *bytes,int n){
    if(n>0&&n<=IMG_MAX_BYTES)privatefile_write(path,s_disk_key,bytes,(size_t)n);
}
static void purge_legacy_cache(void){
    SceUID d=sceIoDopen(LEGACY_CACHE);if(d<0)return;
    SceIoDirent de;memset(&de,0,sizeof de);
    while(sceIoDread(d,&de)>0){
        size_t n=strlen(de.d_name);
        if((n==16||(n==20&&!strcmp(de.d_name+16,".tmp")))&&strspn(de.d_name,"0123456789abcdef")==16){
            char p[128];snprintf(p,sizeof p,"%s/%s",LEGACY_CACHE,de.d_name);sceIoRemove(p);
        }
        memset(&de,0,sizeof de);
    }
    sceIoDclose(d);
}

// If the disk cache exceeds the cap, delete oldest files (by mtime) until it
// is under the low-water mark. Runs once on the worker thread.
#define IMGCACHE_CAP_BYTES (256LL * 1024 * 1024)
#define IMGCACHE_LOW_BYTES (192LL * 1024 * 1024)
#define PRUNE_MAX_ENTRIES  20000

typedef struct { unsigned long long mtime; long long size; char name[64]; } prune_ent;

static int prune_cmp(const void *a, const void *b)
{
    unsigned long long ma = ((const prune_ent *)a)->mtime;
    unsigned long long mb = ((const prune_ent *)b)->mtime;
    return ma < mb ? -1 : (ma > mb ? 1 : 0);  // oldest first
}

static void disk_cache_prune(void)
{
    SceUID d = sceIoDopen(IMGCACHE_DIR);
    if (d < 0) return;
    prune_ent *ents = malloc(sizeof(prune_ent) * PRUNE_MAX_ENTRIES);
    if (!ents) { sceIoDclose(d); return; }

    int n = 0; long long total = 0;
    SceIoDirent de; memset(&de, 0, sizeof(de));
    while (sceIoDread(d, &de) > 0) {
        if (de.d_name[0] != '.') {
            total += (long long)de.d_stat.st_size;  // sum every file
            if (n < PRUNE_MAX_ENTRIES) {  // store a bounded set to sort
                SceRtcTick t; t.tick = 0;
                sceRtcGetTick(&de.d_stat.st_mtime, &t);
                ents[n].mtime = t.tick;
                ents[n].size  = (long long)de.d_stat.st_size;
                snprintf(ents[n].name, sizeof(ents[n].name), "%s", de.d_name);
                n++;
            }
        }
        memset(&de, 0, sizeof(de));
    }
    sceIoDclose(d);

    if (total > IMGCACHE_CAP_BYTES) {
        console_dbgf("[img] disk cache %lldMB over cap; evicting oldest", total >> 20);
        qsort(ents, n, sizeof(prune_ent), prune_cmp);
        for (int i = 0; i < n && total > IMGCACHE_LOW_BYTES; i++) {
            char p[336]; snprintf(p, sizeof(p), "%s/%s", IMGCACHE_DIR, ents[i].name);
            if (sceIoRemove(p) >= 0) total -= ents[i].size;
        }
    }
    __atomic_store_n(&s_disk_bytes,total<0?0:total>0xffffffffLL?0xffffffffu:(unsigned)total,__ATOMIC_RELAXED);
    free(ents);
}

// Fetch image bytes: disk cache first, else HTTPS via mbedTLS; successful
// downloads are written to the disk cache.
static int fetch(const char *url, unsigned char **out, int *outn)
{
    char path[320];bool persistent=disk_path(url,path,sizeof path);
    unsigned char *cached = persistent?disk_read(path,outn):NULL;
    if (cached) { *out = cached; return 0; }

    // Give chat history the next network slot; don't start another image download while loading.
    for(int i=0;i<100;i++){store_lock();bool busy=store_msg_loading();store_unlock();if(!busy)break;sceKernelDelayThread(20000);}
    long code = 0;
    net_lock();
    int rc = https_get_mbedtls(url, s_cacert, out, outn, &code, IMG_MAX_BYTES);
    net_unlock();
    if (rc == 0 && *out && *outn > 0) {if(persistent)disk_write(path,*out,*outn);}
    else console_logf("[img] fetch failed http=%ld", code);
    return rc;
}

static int decode_to_rgba(entry *e, const unsigned char *bytes, int nb);  // fwd

static int worker(SceSize a, void *ap)
{
    (void)a; (void)ap;
    purge_legacy_cache();
    disk_cache_prune();
    unsigned fetched=0;
    while (s_run) {
        if(imagecache_paused()){sceKernelDelayThread(60000);continue;}
        int idx = -1;
        char url[IMG_URL_CAP];
        sceKernelLockMutex(s_mutex, 1, NULL);
        // Fetch the most-recently-requested queued image first.
        unsigned best = 0;
        for (int i = 0; i < CACHE_N; i++)
            if (s_cache[i].state == E_QUEUED && s_cache[i].used >= best) {
                best = s_cache[i].used; idx = i;
            }
        if (idx >= 0) {
            s_cache[idx].state = E_FETCHING;
            snprintf(url, sizeof(url), "%s", s_cache[idx].url);
        }
        sceKernelUnlockMutex(s_mutex, 1);

        if (idx < 0) { sceKernelDelayThread(60 * 1000); continue; }

        unsigned char *bytes = NULL; int n = 0;
        int ok = fetch(url, &bytes, &n);
        if(++fetched%64==0)disk_cache_prune();

        // Decode on the worker. Wait until fewer than 3 decoded buffers are
        // pending before decoding another.
        int made = 0;
        if (ok == 0) {
            while (s_run&&!imagecache_paused()) {
                int pend = 0;
                sceKernelLockMutex(s_mutex, 1, NULL);
                for (int i = 0; i < CACHE_N; i++) if (s_cache[i].state == E_DECODED) pend++;
                sceKernelUnlockMutex(s_mutex, 1);
                if (pend < 3) break;
                sceKernelDelayThread(8 * 1000);
            }
            if(s_run&&!imagecache_paused())made = decode_to_rgba(&s_cache[idx], bytes, n);
        }
        free(bytes);

        sceKernelLockMutex(s_mutex, 1, NULL);
        if (strcmp(s_cache[idx].url, url) == 0 && s_cache[idx].state == E_FETCHING) {
            bool retry=made<=0&&imagecache_paused();
            s_cache[idx].state = (made > 0) ? E_DECODED : retry?E_QUEUED:E_FAILED;
            if(made<=0&&!retry)s_cache[idx].retry_at=(unsigned)(sceKernelGetProcessTimeWide()/1000ULL)+60000;
        } else if (made > 0) {  // slot reused mid-decode: drop it
            free(s_cache[idx].rgba); s_cache[idx].rgba = NULL; s_cache[idx].rgba_n = 0;
        }
        sceKernelUnlockMutex(s_mutex, 1);
    }
    return 0;
}

// Each decoder fills e->rgba (contiguous nframes*w*h*4) plus per-frame delays.

// Upload one w*h RGBA frame into a fresh texture (render thread).
static vita2d_texture *tex_from_rgba(const unsigned char *rgba, int w, int h)
{
    vita2d_texture *t = vita2d_create_empty_texture(w, h);
    if (!t) return NULL;
    unsigned char *dst = vita2d_texture_get_datap(t);
    unsigned int stride = vita2d_texture_get_stride(t);
    if(!dst || stride < (unsigned)w*4){vita2d_free_texture(t);return NULL;}
    for (int y = 0; y < h; y++)
        memcpy(dst + (size_t)y * stride, rgba + (size_t)y * w * 4, (size_t)w * 4);
    return t;
}

// PNG / JPEG still -> a single RGBA frame (stbi). Oversized stills are
// integer-subsampled down to MAXD.
static int static_to_rgba(entry *e, const unsigned char *bytes, int nb)
{
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(bytes, nb, &w, &h, &comp) || w<1 || h<1 || (long long)w*h>4000000) return 0;
    unsigned char *px = stbi_load_from_memory(bytes, nb, &w, &h, &comp, 4);
    if (!px || w < 1 || h < 1) { free(px); return 0; }
    const int MAXD = 960;
    if (w > MAXD || h > MAXD) {
        int sx = (w + MAXD - 1) / MAXD, sy = (h + MAXD - 1) / MAXD;
        int s = sx > sy ? sx : sy;
        int nw = w / s, nh = h / s;
        if (nw < 1) nw = 1; if (nh < 1) nh = 1;
        unsigned char *dn = malloc((size_t)nw * nh * 4);
        if (dn) {
            for (int y = 0; y < nh; y++)
                for (int x = 0; x < nw; x++)
                    memcpy(dn + ((size_t)y * nw + x) * 4,
                           px + ((size_t)(y * s) * w + (x * s)) * 4, 4);
            free(px); px = dn; w = nw; h = nh;
        } else { free(px); return 0; }
    }
    e->rgba = px; e->rgba_w = w; e->rgba_h = h; e->rgba_n = 1; e->rgba_delay[0] = 0;
    return 1;
}

// Preflight GIF frame count and canvas allocation before full decoding.
static int gif_frames_bounded(const unsigned char *b,int n)
{
    if(n<13)return -1;
    int w=b[6]|(b[7]<<8),h=b[8]|(b[9]<<8);
    if(w<1||h<1||(long long)w*h>1000000)return -1;
    int i=13,frames=0;
    if(b[10]&128)i+=3*(1<<((b[10]&7)+1));
    while(i<n){
        int tag=b[i++];
        if(tag==0x3b)return frames;
        if(tag==0x2c){
            if(i+9>n)return -1;
            int packed=b[i+8];i+=9;
            if(packed&128)i+=3*(1<<((packed&7)+1));
            if(i>=n)return -1;
            i++;
            if(++frames>MAX_FRAMES||(long long)w*h*frames*4>4*1024*1024)return 0;
        }else if(tag==0x21){if(i>=n)return -1;i++;}
        else return -1;
        while(i<n){int sz=b[i++];if(!sz)break;if(sz>n-i)return -1;i+=sz;}
    }
    return -1;
}

// Animated GIF -> contiguous RGBA frames (stbi returns one buffer for all frames).
static int gif_to_rgba(entry *e, const unsigned char *bytes, int nb)
{
    int limit=gif_frames_bounded(bytes,nb);
    if(limit<0)return 0;
    if(limit==0)return static_to_rgba(e,bytes,nb);
    int *delays = NULL, w = 0, h = 0, frames = 0, comp = 0;
    unsigned char *data = stbi_load_gif_from_memory(bytes, nb, &delays,
                                                    &w, &h, &frames, &comp, 4);
    if (!data || frames < 1 || w < 1 || h < 1 || w > 1024 || h > 1024) {
        free(data); free(delays); return 0;
    }
    int nf = frames;
    if (nf > MAX_FRAMES) nf = MAX_FRAMES;
    long long budget = 1LL * 1024 * 1024;  // cap held pixels to ~8M
    if ((long long)w * h > 0) { int by = (int)(budget / ((long long)w * h)); if (nf > by) nf = by; }
    if (nf < 1) nf = 1;
    for (int f = 0; f < nf; f++) {
        int d = delays ? delays[f] : 100;
        e->rgba_delay[f] = d < 20 ? 100 : d;  // default for 0-delay frames
    }
    free(delays);
    e->rgba = data;  // render uploads the first nf frames
    e->rgba_w = w; e->rgba_h = h; e->rgba_n = nf;
    return nf;
}

// WebP (animated or still) -> contiguous RGBA; each frame is copied into one
// buffer.
static int webp_to_rgba(entry *e, const unsigned char *bytes, int nb)
{
    WebPData wd = { bytes, (size_t)nb };
    WebPAnimDecoderOptions opts;
    if (!WebPAnimDecoderOptionsInit(&opts)) return 0;
    opts.color_mode = MODE_RGBA;
    opts.use_threads = 0;
    WebPAnimDecoder *dec = WebPAnimDecoderNew(&wd, &opts);
    if (!dec) return 0;
    WebPAnimInfo info;
    if (!WebPAnimDecoderGetInfo(dec, &info) ||
        info.canvas_width < 1 || info.canvas_height < 1 ||
        info.canvas_width > 1024 || info.canvas_height > 1024) {
        WebPAnimDecoderDelete(dec); return 0;
    }
    int w = (int)info.canvas_width, h = (int)info.canvas_height;
    int nf = (int)info.frame_count;
    if (nf > MAX_FRAMES) nf = MAX_FRAMES;
    long long budget = 1LL * 1024 * 1024;
    if ((long long)w * h > 0) { int by = (int)(budget / ((long long)w * h)); if (nf > by) nf = by; }
    if (nf < 1) nf = 1;
    unsigned char *out = malloc((size_t)nf * w * h * 4);
    if (!out) { WebPAnimDecoderDelete(dec); return 0; }
    int made = 0, prev = 0;
    for (int f = 0; f < nf; f++) {
        uint8_t *buf = NULL; int ts = 0;  // ts = cumulative end time (ms)
        if (!WebPAnimDecoderGetNext(dec, &buf, &ts)) break;
        memcpy(out + (size_t)made * w * h * 4, buf, (size_t)w * h * 4);
        int d = ts - prev; prev = ts;
        e->rgba_delay[made] = d < 20 ? 100 : d;
        made++;
    }
    WebPAnimDecoderDelete(dec);
    if (made < 1) { free(out); return 0; }
    e->rgba = out; e->rgba_w = w; e->rgba_h = h; e->rgba_n = made;
    return made;
}

// Worker-thread dispatch: fetched bytes -> e->rgba. Returns frame count, 0 on fail.
static int decode_to_rgba(entry *e, const unsigned char *bytes, int nb)
{
    e->rgba = NULL; e->rgba_n = 0; e->rgba_w = e->rgba_h = 0;
    if (!bytes || nb < 4) return 0;
    if (nb >= 6 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F')
        return gif_to_rgba(e, bytes, nb);
    if (nb >= 12 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' &&
        bytes[3] == 'F' && bytes[8] == 'W' && bytes[9] == 'E' &&
        bytes[10] == 'B' && bytes[11] == 'P')
        return webp_to_rgba(e, bytes, nb);
    return static_to_rgba(e, bytes, nb);  // PNG / JPEG
}

// Render-thread upload: e->rgba frames -> GPU textures; frees e->rgba.
static int upload_rgba(entry *e)
{
    int w = e->rgba_w, h = e->rgba_h, n = e->rgba_n, made = 0, cum = 0;
    if (!e->rgba || w < 1 || h < 1) { free(e->rgba); e->rgba = NULL; return 0; }
    for (int f = 0; f < n && f < MAX_FRAMES; f++) {
        size_t cost=(size_t)((w+63)&~63)*h*4;
        if(cost>GPU_BUDGET || s_gpu_bytes>GPU_BUDGET-cost)break;
        vita2d_texture *t = tex_from_rgba(e->rgba + (size_t)f * w * h * 4, w, h);
        if (!t) break;
        e->frames[made] = t;
        e->gpu_bytes+=cost; s_gpu_bytes+=cost;
        if (n > 1) { cum += e->rgba_delay[f]; e->cum_ms[made] = cum; }
        else         e->cum_ms[made] = 0;
        made++;
    }
    free(e->rgba); e->rgba = NULL; e->rgba_n = 0;
    e->nframes = made;
    e->total_ms = (n > 1 && made > 0) ? e->cum_ms[made - 1] : 0;
    return made;
}

// Move an entry's textures to the graveyard for deferred free. Returns false if
// the graveyard can't hold them all (caller retries next frame).
static bool entry_to_grave(entry *e)
{
    if(e->nframes>GRAVE_MAX-s_ngrave)return false;
    for (int f = 0; f < e->nframes; f++) {
        if (!e->frames[f]) continue;
        if (s_ngrave >= GRAVE_MAX) return false;
        s_graveyard[s_ngrave++] = e->frames[f];
        e->frames[f] = NULL;
    }
    e->nframes = 0;
    if(s_gpu_bytes>=e->gpu_bytes)s_gpu_bytes-=e->gpu_bytes;
    e->gpu_bytes=0;
    return true;
}


static void start_worker(void){
    s_run=1;
    s_thread=sceKernelCreateThread("img_worker",worker,0x70,0x100000,0,SCE_KERNEL_CPU_MASK_USER_1,NULL);
    if(s_thread>=0&&sceKernelStartThread(s_thread,0,NULL)<0){sceKernelDeleteThread(s_thread);s_thread=-1;}
}
void imagecache_init(const char *cacert_path)
{
    memset(s_cache, 0, sizeof(s_cache));
    snprintf(s_cacert, sizeof(s_cacert), "%s", cacert_path);
    sceIoMkdir("ux0:data/tpc-demo/cache", 0777);
    sceIoMkdir(IMGCACHE_DIR, 0777);
    s_mutex = sceKernelCreateMutex("img_cache", 0, 0, NULL);
    start_worker();
}

void imagecache_fini(void)
{
    s_run = 0;
    if (s_thread >= 0) {
        sceKernelWaitThreadEnd(s_thread, NULL, NULL);
        sceKernelDeleteThread(s_thread);
        s_thread = -1;
    }
}

/* Main/render thread only, between frames. Stop the worker before changing keys. */
void imagecache_set_account(const char *id){
    imagecache_fini();
    vita2d_wait_rendering_done();
    for(int i=0;i<CACHE_N;i++){
        entry *e=&s_cache[i];free(e->rgba);
        for(int k=0;k<e->nframes;k++)if(e->frames[k])vita2d_free_texture(e->frames[k]);
    }
    while(s_ngrave)vita2d_free_texture(s_graveyard[--s_ngrave]);
    memset(s_cache,0,sizeof s_cache);s_gpu_bytes=0;s_tick=0;
    mbedtls_platform_zeroize(s_disk_key,sizeof s_disk_key);
    s_disk_enabled=id&&tokenstore_account_key(id,"image-cache",s_disk_key);
    start_worker();
}
// Find the entry for `url`. Returns it if READY; otherwise claims a slot and
// queues a background fetch.
static entry *touch(const char *url)
{
    if (!url || !url[0] || strlen(url)>=IMG_URL_CAP || strncmp(url,"https://",8)) return NULL;
    entry *ready = NULL;
    sceKernelLockMutex(s_mutex, 1, NULL);

    int found = -1, empty = -1, lru = -1, pending = 0;
    unsigned lru_used = 0xFFFFFFFF;
    for (int i = 0; i < CACHE_N; i++) {
        if (s_cache[i].state != E_EMPTY && strcmp(s_cache[i].url, url) == 0) {
            found = i; continue;
        }
        if (s_cache[i].state == E_QUEUED || s_cache[i].state == E_FETCHING ||
            s_cache[i].state == E_DECODED) pending++;
        if (s_cache[i].state == E_EMPTY) { if (empty < 0) empty = i; }
        else if (s_cache[i].state == E_READY || s_cache[i].state == E_FAILED) {
            // Skip entries requested within the last 2 frames.
            bool onscreen = s_cache[i].seen_frame + 2 >= s_frame;
            if (!onscreen && s_cache[i].used < lru_used) {
                lru = i; lru_used = s_cache[i].used;
            }
        }
    }

    if (found >= 0) {
        s_cache[found].used = ++s_tick;
        s_cache[found].seen_frame = s_frame;
        if(s_cache[found].state==E_FAILED&&pending<QUEUE_MAX&&(int)((unsigned)(sceKernelGetProcessTimeWide()/1000ULL)-s_cache[found].retry_at)>=0){s_cache[found].state=E_QUEUED;s_cache[found].retry_at=(unsigned)(sceKernelGetProcessTimeWide()/1000ULL)+60000;}
        if (s_cache[found].state == E_READY) ready = &s_cache[found];
    } else if (pending < QUEUE_MAX) {  // bounded queue
        int slot = (empty >= 0) ? empty : lru;
        if (slot >= 0 && entry_to_grave(&s_cache[slot])) {
            entry *e = &s_cache[slot];
            if (empty < 0 && e->state == E_READY) s_evicts++;
            free(e->rgba); e->rgba = NULL; e->rgba_n = 0;
            e->total_ms = 0;
            snprintf(e->url, sizeof(e->url), "%s", url);
            e->state = E_QUEUED;e->retry_at=0; e->used = ++s_tick;
            e->seen_frame = s_frame;
        }
    }
    sceKernelUnlockMutex(s_mutex, 1);
    return ready;
}

vita2d_texture *imagecache_get(const char *url)
{
    entry *e = touch(url);
    return e ? e->frames[0] : NULL;
}

// Render-loop dirty signals: an animated frame was drawn this frame, or a
// fetched image was uploaded.
static bool s_anim_seen, s_uploaded;
void imagecache_frame_begin(void) { s_anim_seen = false; }
bool imagecache_animating(void)   { return s_anim_seen; }
bool imagecache_uploaded(void)    { bool u = s_uploaded; s_uploaded = false; return u; }

vita2d_texture *imagecache_get_anim(const char *url, long long now_ms)
{
    entry *e = touch(url);
    if (!e) return NULL;
    if (e->nframes <= 1 || e->total_ms <= 0) return e->frames[0];
    s_anim_seen = true;  // a GIF is on screen; keep redrawing
    int m = (int)(now_ms % e->total_ms);
    for (int f = 0; f < e->nframes; f++)
        if (m < e->cum_ms[f]) return e->frames[f];
    return e->frames[e->nframes - 1];
}

void imagecache_pump(void)
{
    if(imagecache_paused())return;
    s_frame++;  // one render frame per pump

    // One GPU fence per pump is sufficient: no drawing is submitted between uploads.
    bool waited=false;
    if (s_ngrave) {
        vita2d_wait_rendering_done();waited=true;
        sceKernelLockMutex(s_mutex, 1, NULL);
        while (s_ngrave) vita2d_free_texture(s_graveyard[--s_ngrave]);
        sceKernelUnlockMutex(s_mutex, 1);
    }

    // Upload worker-decoded RGBA to GPU textures, up to 2 per frame.
    for (int pass = 0; pass < 2; pass++) {
        int idx = -1;
        sceKernelLockMutex(s_mutex, 1, NULL);
        for (int i = 0; i < CACHE_N; i++)
            if (s_cache[i].state == E_DECODED) { idx = i; break; }
        sceKernelUnlockMutex(s_mutex, 1);
        if (idx < 0) return;

        if(!waited){vita2d_wait_rendering_done();waited=true;} // GPU idle before creating textures
        // Evict offscreen textures before uploading when near the budget.
        sceKernelLockMutex(s_mutex,1,NULL);
        while(s_gpu_bytes>GPU_BUDGET-4*1024*1024){
            int victim=-1;unsigned oldest=0xffffffff;
            for(int i=0;i<CACHE_N;i++)if(s_cache[i].state==E_READY&&s_cache[i].seen_frame+2<s_frame&&s_cache[i].used<oldest){oldest=s_cache[i].used;victim=i;}
            if(victim<0||!entry_to_grave(&s_cache[victim]))break;
            s_cache[victim].state=E_EMPTY;
        }
        while(s_ngrave)vita2d_free_texture(s_graveyard[--s_ngrave]);
        sceKernelUnlockMutex(s_mutex,1);
        int made = upload_rgba(&s_cache[idx]);
        if (made > 0) s_uploaded = true;  // a new image appeared; force a redraw

        sceKernelLockMutex(s_mutex, 1, NULL);
        s_cache[idx].state = made > 0 ? E_READY : E_FAILED;
        sceKernelUnlockMutex(s_mutex, 1);
    }
}
