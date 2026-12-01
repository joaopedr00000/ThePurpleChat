#include "media/video_player.h"
#include "media/mp4.h"
#include "tls/https_get.h"
#include "net_common.h"
#include "console.h"
#include "ui/ui.h"
#include "ui/imagecache.h"
#include "ui/phosphor.h"
#include "ui/theme.h"
#include "model/settings.h"
#include <psp2/ctrl.h>
#include <limits.h>

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <vita2d.h>
#include <psp2/videodec.h>
#include <psp2/audiodec.h>
#include <psp2/audioout.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/dmac.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/touch.h>

#define VID_MAX_BYTES (32 * 1024 * 1024)
#define AUD_GRAIN     1024  // one AAC frame
#define AUD_MAX_PCM   (24 * 1024 * 1024)  // cap decoded audio

// Decode every AAC sample with one (ch,rate,sbr) config; the caller inits the
// library. Returns frame count and fills *ppcm (caller owns), or 0 on failure.
static int try_aac(const mp4_video *mv, const unsigned char *data, int n,
                   int ch, int rate, int sbr, short **ppcm)
{
    SceAudiodecInfo info; memset(&info, 0, sizeof(info));
    info.aac.size = sizeof(SceAudiodecInfoAac);
    info.aac.isAdts = 0; info.aac.ch = ch; info.aac.samplingRate = rate; info.aac.isSbr = sbr;
    SceAudiodecCtrl ctrl; memset(&ctrl, 0, sizeof(ctrl));
    ctrl.size = sizeof(ctrl); ctrl.wordLength = SCE_AUDIODEC_WORD_LENGTH_16BITS;
    ctrl.maxEsSize = 8192; ctrl.maxPcmSize = 4096 * ch; ctrl.pInfo = &info;

    short *tmp = malloc(ctrl.maxPcmSize);
    if (!tmp || sceAudiodecCreateDecoder(&ctrl, SCE_AUDIODEC_TYPE_AAC) < 0) {
        free(tmp); return 0;
    }
    size_t cap = 4 * 1024 * 1024, len = 0;
    unsigned char *pcm = malloc(cap);
    if (!pcm) { sceAudiodecDeleteDecoder(&ctrl); free(tmp); return 0; }

    for (int i = 0; i < mv->num_audio_samples; i++) {
        const mp4_sample *s = &mv->audio_samples[i];
        if (s->offset + s->size > (unsigned)n || s->size == 0 || s->size > ctrl.maxEsSize) continue;
        ctrl.pEs = (SceUInt8 *)(data + s->offset); ctrl.inputEsSize = s->size;
        ctrl.pPcm = tmp; ctrl.outputPcmSize = 0;
        if (sceAudiodecDecode(&ctrl) < 0) continue;
        unsigned got = ctrl.outputPcmSize;
        if (got == 0) continue;
        if (len + got > cap) {
            if (cap >= AUD_MAX_PCM) break;
            size_t ncp = cap * 2; if (ncp > AUD_MAX_PCM) ncp = AUD_MAX_PCM;
            unsigned char *np = realloc(pcm, ncp);
            if (!np) break;
            pcm = np; cap = ncp;
            if (len + got > cap) continue;
        }
        memcpy(pcm + len, tmp, got); len += got;
    }
    sceAudiodecDeleteDecoder(&ctrl);
    free(tmp);

    int frames = (int)(len / (ch * 2));
    console_dbgf("[vid] audio: try ch=%d rate=%d sbr=%d -> %d frames", ch, rate, sbr, frames);
    if (frames < 1) { free(pcm); return 0; }
    *ppcm = (short *)pcm;
    return frames;
}

static int decode_audio(const mp4_video *mv, const unsigned char *data, int n, short **ppcm, int *pch,int *prate)
{
    if (!mv->has_audio || mv->num_audio_samples < 1 || !mv->asc) {
        console_logf("[vid] audio: none (has=%d nsamp=%d asc=%d)",
                     mv->has_audio, mv->num_audio_samples, mv->asc != NULL);
        return 0;
    }
    int ch = mv->audio_channels ? mv->audio_channels : 2;
    if (ch < 1) ch = 1;
    if (ch > 2) ch = 2;
    int rate = mv->audio_rate > 0 ? mv->audio_rate : 44100;
    int sbr = (mv->asc[0] >> 3) == 5 ? 1 : 0;  // objType 5 = HE-AAC (SBR)

    if (sceSysmoduleLoadModule(SCE_SYSMODULE_AUDIOCODEC) < 0) {
        console_logf("[vid] audio: AUDIOCODEC module load fail"); return 0;
    }
    SceAudiodecInitParam ip; memset(&ip, 0, sizeof(ip));
    ip.aac.size = sizeof(SceAudiodecInitStreamParam); ip.aac.totalStreams = 1;
    int alr = sceAudiodecInitLibrary(SCE_AUDIODEC_TYPE_AAC, &ip);
    if (alr < 0) { console_logf("[vid] audio: initLibrary fail 0x%08X", (unsigned)alr); return 0; }

    // Try the stream's config first, then fallbacks: flip SBR (HE-AAC vs LC), swap
    // channel count, last-ditch stereo/44100/LC. First success wins.
    int cch[5], crate[5], csbr[5], nc = 0;
    cch[nc] = ch; crate[nc] = rate; csbr[nc] = sbr;  nc++;
    cch[nc] = ch; crate[nc] = rate; csbr[nc] = !sbr; nc++;
    if (ch != 2) { cch[nc] = 2; crate[nc] = rate; csbr[nc] = sbr; nc++; }
    if (ch != 1) { cch[nc] = 1; crate[nc] = rate; csbr[nc] = sbr; nc++; }
    cch[nc] = 2; crate[nc] = 44100; csbr[nc] = 0; nc++;

    int frames = 0, gotch = ch, gotrate=rate;
    for (int i = 0; i < nc && frames < 1; i++) {
        frames = try_aac(mv, data, n, cch[i], crate[i], csbr[i], ppcm);
        if (frames > 0) {gotch = cch[i];gotrate=crate[i];}
    }
    sceAudiodecTermLibrary(SCE_AUDIODEC_TYPE_AAC);
    if (frames < 1) return 0;
    *pch = gotch;*prate=gotrate;
    return frames;
}

typedef struct {
    short *pcm; int frames; int rate; int ch;
    volatile int *stop;
    int paused, seek_frame;
} audio_ctx;

// Feed pre-decoded PCM to sceAudioOut; each Output call blocks one grain, so
// playback self-paces in real time.
static int audio_thread(SceSize argsz, void *argp)
{
    (void)argsz;
    audio_ctx *a = *(audio_ctx **)argp;
    int mode = a->ch == 2 ? SCE_AUDIO_OUT_MODE_STEREO : SCE_AUDIO_OUT_MODE_MONO;
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, AUD_GRAIN, a->rate, mode);
    if (port < 0) {console_logf("[vid] audio port failed rc=%d",port);return 0;}
    short tail[AUD_GRAIN * 2];
    int pos = 0;
    while (!__atomic_load_n(a->stop,__ATOMIC_ACQUIRE)) {
        int seek=__atomic_exchange_n(&a->seek_frame,-1,__ATOMIC_ACQ_REL);
        if(seek>=0){pos=seek;if(pos>a->frames)pos=a->frames;}
        if(__atomic_load_n(&a->paused,__ATOMIC_ACQUIRE)||pos>=a->frames){sceKernelDelayThread(10000);continue;}
        int rem = a->frames - pos;
        const short *chunk;
        if (rem >= AUD_GRAIN) { chunk = a->pcm + (size_t)pos * a->ch; pos += AUD_GRAIN; }
        else {
            memcpy(tail, a->pcm + (size_t)pos * a->ch, (size_t)rem * a->ch * 2);
            memset(tail + (size_t)rem * a->ch, 0, (size_t)(AUD_GRAIN - rem) * a->ch * 2);
            chunk = tail; pos += rem;
        }
        sceAudioOutOutput(port, chunk);
    }
    sceAudioOutReleasePort(port);
    console_logf("[vid] audio output ended frames=%d",pos);
    return 0;
}

// Allocate phys-contiguous memory the codec engine can DMA.
static void *phys_alloc(int size, SceUID *out_id)
{
    int a = (size + 0xFFFFF) & ~0xFFFFF;  // 1 MiB granularity
    SceUID id = sceKernelAllocMemBlock("cl_vid",
        SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, a, NULL);
    if (id < 0) { *out_id = -1; return NULL; }
    void *p = NULL; sceKernelGetMemBlockBase(id, &p);
    *out_id = id; return p;
}

// Upload a decoded RGBA frame (source stride = pitch px) to a vita2d texture.
static int upload_frame(vita2d_texture *t,const unsigned char *src,int w,int h,int pitch_px,int bpp,int *dma_ok)
{
    unsigned char *dst=vita2d_texture_get_datap(t);
    unsigned int dstride=vita2d_texture_get_stride(t);
    unsigned int stride=(unsigned)pitch_px*bpp;
    /* The texture has decoder-aligned dimensions so one contiguous DMA copy
     * replaces hundreds of uncached CPU row copies. Fall back on rejection. */
    if(*dma_ok&&dstride==stride){
        int rc=sceDmacMemcpy(dst,src,(SceSize)((size_t)stride*h));
        if(rc>=0)return 1;
        console_logf("[vid] DMA rejected rc=%d; CPU fallback",rc);*dma_ok=0;
    }
    if(dstride==stride)memcpy(dst,src,(size_t)stride*h);
    else for(int y=0;y<h;y++)memcpy(dst+(size_t)y*dstride,src+(size_t)y*stride,(size_t)w*bpp);
    return 0;
}

static int tapped(void)
{
    SceTouchData td;
    return sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1) >= 0 && td.reportNum > 0;
}

static int compare_timestamp(const void *a,const void *b){long long x=*(const long long*)a,y=*(const long long*)b;return (x>y)-(x<y);}
static int video_play_internal(const char *url,const char *cacert_path,int can_download)
{
    int result=-3;float zoom=1.0f;
    console_logf("[vid] playback started");
    // Dim the chat behind a "Loading video" overlay during the blocking download.
    for (int f = 0; f < 2; f++) {  // both display buffers
        vita2d_start_drawing();
        ui_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0xE6));
        const char *lm = TR("Loading video...","Carregando vídeo...");
        int lw = ui_text_w(FS_BODY, lm);
        ui_text(SCREEN_W / 2 - lw / 2, SCREEN_H / 2 - 12, FS_BODY, COL_TEXT_BRIGHT, lm);
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    // 1. Fetch the whole file (attachments <= 25 MB).
    unsigned char *data = NULL; int n = 0; long http = 0;
    net_lock();
    int rc = https_get_mbedtls(url, cacert_path, &data, &n, &http, VID_MAX_BYTES);
    net_unlock();
    if (rc != 0 || !data) { console_logf("[vid] fetch fail rc=%d http=%ld", rc, http); free(data);return http>=400?-(int)http:-2; }

    // 2. Demux.
    mp4_video mv;
    if (mp4_parse(data, n, &mv) != 0 || mv.num_samples < 1 || !mv.sps || !mv.pps) {
        console_logf("[vid] demux fail"); free(data); return -4;
    }
    int W = mv.width, H = mv.height;
    if(W<=0||H<=0||W>1920||H>1088||mv.nal_length_size<1||mv.nal_length_size>4){console_logf("[vid] unsupported dimensions or stream");mp4_free(&mv);free(data);return -4;}
    console_logf("[vid] %dx%d samples=%d timescale=%u bytes=%d", W,H,mv.num_samples,mv.timescale,n);

    // 3. Decoder setup. The HW AVC decoder needs multiple-of-16 dimensions;
    // a raw 480x854 fails initLibrary.
    int aW = (W + 15) & ~15, aH = (H + 15) & ~15;
    sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);  // ok if already loaded
    SceVideodecQueryInitInfoHwAvcdec init; memset(&init, 0, sizeof(init));
    init.size = sizeof(init); init.horizontal = aW; init.vertical = aH;
    init.numOfRefFrames = 3; init.numOfStreams = 1;
    SceUID fb_id = -1, ob_id = -1; void *fb = NULL, *ob = NULL;
    SceAvcdecCtrl dec; memset(&dec, 0, sizeof(dec));
    int lib_ok = 0, dec_ok = 0;
    SceUID athread = -1; short *apcm = NULL; int ach = 0, aframes = 0;
    volatile int astop = 0;

    sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);  // clear a stale init
    int ilr = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
    if (ilr < 0) {
        console_logf("[vid] initLibrary fail 0x%08X (%dx%d aligned)", (unsigned)ilr, aW, aH);
        goto cleanup;
    }
    lib_ok = 1;
    SceAvcdecQueryDecoderInfo q; memset(&q, 0, sizeof(q));
    q.horizontal = aW; q.vertical = aH; q.numOfRefFrames = 3;
    SceAvcdecDecoderInfo di; memset(&di, 0, sizeof(di));
    if (sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &q, &di) < 0) {
        console_logf("[vid] queryMemSize fail"); goto cleanup;
    }
    fb = phys_alloc((int)di.frameMemSize, &fb_id);
    if (!fb) { console_logf("[vid] frameBuf alloc fail"); goto cleanup; }
    dec.frameBuf.pBuf = fb; dec.frameBuf.size = di.frameMemSize;
    if (sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &dec, &q) < 0) {
        console_logf("[vid] createDecoder fail"); goto cleanup;
    }
    dec_ok = 1;
    const int bpp=4;
    ob = phys_alloc(aW*aH*bpp,&ob_id);
    if (!ob) { console_logf("[vid] outBuf alloc fail");goto cleanup; }

    // Scratch AU buffer: largest sample + SPS/PPS + start codes.
    unsigned maxs = 0;
    for (int i = 0; i < mv.num_samples; i++) if (mv.samples[i].size > maxs) maxs = mv.samples[i].size;
    size_t au_cap=(size_t)maxs*5+mv.sps_len+mv.pps_len+64;
    unsigned char *au = au_cap<=64u*1024*1024?malloc(au_cap):NULL;
    vita2d_texture *tex=vita2d_create_empty_texture(aW,aH);
    int dma_ok=1,dma_frames=0,uploads=0;
    if (!au || !tex) { console_logf("[vid] scratch/tex alloc fail"); free(au); if (tex) vita2d_free_texture(tex); goto cleanup; }
    if(vita2d_texture_get_stride(tex)<(unsigned)aW*bpp){vita2d_free_texture(tex);free(au);result=-3;goto cleanup;}
    vita2d_texture_set_filters(tex,SCE_GXM_TEXTURE_FILTER_LINEAR,SCE_GXM_TEXTURE_FILTER_LINEAR);
    console_logf("[vid] screen=960x544 target_hz=60 output_bpp=%d source=%dx%d",bpp*8,W,H);

    // 3b. Decode audio up front, then start a real-time playback thread.
    int audio_rate=mv.audio_rate>0?mv.audio_rate:44100;
    aframes = decode_audio(&mv, data, n, &apcm, &ach,&audio_rate);
    audio_ctx actx = { apcm, aframes,audio_rate, ach, &astop, 1, -1 };
    audio_ctx *actxp = &actx;
    if (aframes > 0) {
        athread = sceKernelCreateThread("cl_aud", audio_thread, 0x10000100, 0x4000, 0, 0, NULL);
        if(athread>=0 && sceKernelStartThread(athread,sizeof(actxp),&actxp)<0){sceKernelDeleteThread(athread);athread=-1;}
        if(athread<0)console_logf("[vid] audio thread start failed");
        else console_logf("[vid] audio %dch %dHz frames=%d",ach,actx.rate,aframes);
    }

    // Twitch-style transport: keep the last decoded frame during pause/seek.
    // Time table uses cumulative ticks, avoiding rounding drift at 30/60 fps.
    long long *pts=calloc((size_t)mv.num_samples+1,sizeof *pts);
    if(!pts){vita2d_free_texture(tex);free(au);goto cleanup;}
    unsigned long long ticks=0;for(int j=0;j<mv.num_samples;j++){ticks+=mv.samples[j].duration;pts[j+1]=mv.timescale&&ticks?ticks*1000ULL/mv.timescale:pts[j]+40;if(pts[j+1]<=pts[j])pts[j+1]=pts[j]+1;}
    long long *display_pts=calloc((size_t)mv.num_samples,sizeof *display_pts);
    if(!display_pts){free(pts);vita2d_free_texture(tex);free(au);goto cleanup;}
    long long dts=0;int offsets=0;
    for(int j=0;j<mv.num_samples;j++){
        long long ticks=dts+mv.samples[j].composition_offset;
        display_pts[j]=mv.timescale?ticks*1000000LL/mv.timescale:pts[j]*1000;
        if(mv.samples[j].composition_offset)offsets++;
        dts+=mv.samples[j].duration;
    }
    if(offsets){
        qsort(display_pts,mv.num_samples,sizeof *display_pts,compare_timestamp);
        long long first=display_pts[0];for(int j=0;j<mv.num_samples;j++)display_pts[j]-=first;
    }else for(int j=0;j<mv.num_samples;j++)display_pts[j]=pts[j]*1000;
    console_logf("[vid] composition offsets=%d/%d",offsets,mv.num_samples);
    long long duration=pts[mv.num_samples],position=0,anchor=sceKernelGetProcessTimeWide()/1000ULL;
    int output_index=0,new_picture=0,vbase=-1,last_vcount=-1;
    long long vbase_pts=0,picture_us=0;
    unsigned gaps[8]={0};int missed_vblank=0;
    int closed=0,paused=0,i=0,seek_target=-1,have_frame=0,was_touch=tapped();
    SceCtrlData pad={0};sceCtrlPeekBufferPositive(0,&pad,1);unsigned prev=pad.buttons;
    /* Start the audio clock only when the first decoded picture is ready. */
    int clock_started=0,decoded=0,presented=0,skipped=0,errors=0,redraw=1;
    int controls=1,cap_skips=0;long long controls_until=anchor+2500,last_slot=-1;
    int cap_high_rate=duration>0&&(long long)mv.num_samples*1000>duration*61;
    unsigned long long decode_us=0,upload_us=0,wait_us=0,draw_us=0,max_decode_us=0,max_late=0;
    long long last_draw=-1000,stats_at=anchor;
    console_logf("[vid] duration_ms=%lld nominal_fps_x100=%lld",duration,duration?(long long)mv.num_samples*100000/duration:0);
    result=0;
    while(!closed){
        SceCtrlData cur={0};sceCtrlPeekBufferPositive(0,&cur,1);unsigned press=cur.buttons&~prev;prev=cur.buttons;
        if(press&SCE_CTRL_CIRCLE)break;
        if(press){redraw=1;controls=1;controls_until=sceKernelGetProcessTimeWide()/1000ULL+2500;}
        if(press&SCE_CTRL_SELECT){controls=0;controls_until=0;}
        if(can_download&&(press&SCE_CTRL_TRIANGLE)){result=1;break;}
        if(press&SCE_CTRL_RTRIGGER)zoom+=0.5f;if(press&SCE_CTRL_LTRIGGER)zoom-=0.5f;
        long long want=-1;
        if(press&SCE_CTRL_LEFT)want=position-10000;
        if(press&SCE_CTRL_RIGHT)want=position+10000;
        if(press&SCE_CTRL_SQUARE)want=0;
        int toggle=!!(press&SCE_CTRL_CROSS);
        SceTouchData td={0};int touching=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&td,1)>=0&&td.reportNum>0;
        if(touching&&!was_touch){redraw=1;int x=td.report[0].x*SCREEN_W/1920,y=td.report[0].y*SCREEN_H/1088;
            int was_visible=controls;controls=1;controls_until=sceKernelGetProcessTimeWide()/1000ULL+2500;
            if(!was_visible){was_touch=touching;continue;}
            if(x>884&&y<62)break;
            if(can_download&&y<62&&x>=810){result=1;break;}
            if(y<62&&x>=730&&x<800)zoom+=0.5f;
            else if(y<62&&x>=650&&x<730)zoom-=0.5f;
            else if(y>=444&&y<478&&x>=32&&x<=928)want=(long long)(x-32)*duration/896;
            else if(y>=478){if(x<160)want=position-10000;else if(x<340)toggle=1;else if(x<520)want=position+10000;else if(x<700)want=0;else break;}
            else toggle=1;
        }was_touch=touching;
        if(zoom<1)zoom=1;if(zoom>3)zoom=3;
        if(toggle){if(i>=mv.num_samples)want=0;paused=!paused;anchor=sceKernelGetProcessTimeWide()/1000ULL-position;vbase=-1;last_vcount=-1;__atomic_store_n(&actx.paused,paused||!clock_started,__ATOMIC_RELEASE);}
        if(want!=-1){
            if(want<0)want=0;if(want>=duration)want=duration>0?duration-1:0;
            int lo=0,hi=mv.num_samples;while(lo+1<hi){int mid=lo+(hi-lo)/2;if(pts[mid]<=want)lo=mid;else hi=mid;}
            seek_target=lo;int key=lo;while(key>0&&!mv.samples[key].keyframe)key--;
            __atomic_store_n(&actx.paused,1,__ATOMIC_RELEASE);
            sceAvcdecDeleteDecoder(&dec);dec_ok=0;dec.frameBuf.pBuf=fb;dec.frameBuf.size=di.frameMemSize;
            if(sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC,&dec,&q)<0){result=-3;break;}
            dec_ok=1;i=key;output_index=key;position=pts[lo];last_slot=-1;vbase=-1;last_vcount=-1;
            long long af=position*actx.rate/1000;if(af>aframes)af=aframes;__atomic_store_n(&actx.seek_frame,(int)af,__ATOMIC_RELEASE);
        }
        long long now=sceKernelGetProcessTimeWide()/1000ULL;
        if(i>=mv.num_samples&&!paused&&now-anchor>=duration){paused=1;position=duration;redraw=1;__atomic_store_n(&actx.paused,1,__ATOMIC_RELEASE);}
        int oi=output_index<mv.num_samples?output_index:mv.num_samples-1;
        long long next_us=display_pts[oi];
        /* Decode up to 12 ms early; present only at the target display slot. */
        if(i<mv.num_samples&&(seek_target>=0||(!paused&&(!clock_started||now-anchor+12>=next_us/1000)))){
        unsigned long long t0=sceKernelGetProcessTimeWide();
        if(clock_started&&seek_target<0&&now-anchor>next_us/1000&&(unsigned long long)(now-anchor-next_us/1000)>max_late)max_late=now-anchor-next_us/1000;
        mp4_sample *s = &mv.samples[i];
        if (s->offset > (unsigned)n || s->size > (unsigned)n-s->offset){i++;continue;}
        // Build an Annex-B access unit (SPS/PPS before each keyframe).
        int p = 0;
        if (s->keyframe || i==0) {
            au[p++]=0;au[p++]=0;au[p++]=0;au[p++]=1; memcpy(au+p, mv.sps, mv.sps_len); p += mv.sps_len;
            au[p++]=0;au[p++]=0;au[p++]=0;au[p++]=1; memcpy(au+p, mv.pps, mv.pps_len); p += mv.pps_len;
        }
        const unsigned char *sp = data + s->offset; int rem = (int)s->size;
        while (rem > mv.nal_length_size) {
            unsigned nl = 0;
            for (int k = 0; k < mv.nal_length_size; k++) nl = (nl << 8) | sp[k];
            sp += mv.nal_length_size; rem -= mv.nal_length_size;
            if (!nl||nl > (unsigned)rem||(size_t)p+4+nl>au_cap) break;
            au[p++]=0;au[p++]=0;au[p++]=0;au[p++]=1;
            memcpy(au+p, sp, nl); p += nl; sp += nl; rem -= nl;
        }

        SceAvcdecAu adu; memset(&adu, 0, sizeof(adu));
        adu.es.pBuf = au; adu.es.size = p;
        // The HW decoder needs the "no timestamp" sentinel (0xFFFFFFFF) per videodec.h;
        // with pts/dts left 0 it swallows every frame (numOfOutput stays 0).
        adu.pts.upper = adu.pts.lower = 0xFFFFFFFF;
        adu.dts.upper = adu.dts.lower = 0xFFFFFFFF;
        SceAvcdecFrame fr; memset(&fr, 0, sizeof(fr));
        fr.pixelType=SCE_AVCDEC_PIXELFORMAT_RGBA8888;
        fr.framePitch  = aW; fr.frameWidth = aW; fr.frameHeight = aH;  // aligned; pitch==width
        fr.opt.rgba.alpha = 0xFF;  // opaque (0 -> transparent -> invisible)
        fr.pPicture[0] = ob;
        SceAvcdecPicture pic; memset(&pic, 0, sizeof(pic));
        pic.size = sizeof(pic); pic.frame = fr;
        SceAvcdecPicture *picp = &pic;
        SceAvcdecArrayPicture arr; memset(&arr, 0, sizeof(arr));
        arr.numOfElm = 1; arr.pPicture = &picp;

        int dr = sceAvcdecDecode(&dec, &adu, &arr);
        unsigned long long dt=sceKernelGetProcessTimeWide()-t0;decode_us+=dt;if(dt>max_decode_us)max_decode_us=dt;decoded++;if(dr<0)errors++;
        if (i < 4) console_dbgf("[vid] frame%d dr=0x%08X out=%d au=%d",
                                i, (unsigned)dr, (int)arr.numOfOutput, p);
        /* If we are more than one picture late, decode references but do not
         * upload/present obsolete output. Catch up without losing AVC references. */
        long long after=sceKernelGetProcessTimeWide()/1000ULL;
        int overdue=clock_started&&seek_target<0&&oi+1<mv.num_samples&&after-anchor>=display_pts[oi+1]/1000+17;
        long long slot=(next_us*60+500000)/1000000;
        if(dr>=0&&arr.numOfOutput>0){
            output_index++;
            if(cap_high_rate&&seek_target<0&&have_frame&&slot==last_slot){cap_skips++;}
            else if(overdue&&have_frame){skipped++;}
            else if(seek_target<0||oi>=seek_target||!have_frame){
                unsigned long long up=sceKernelGetProcessTimeWide();
                vita2d_wait_rendering_done();
                unsigned long long cp=sceKernelGetProcessTimeWide();wait_us+=cp-up;
                dma_frames+=upload_frame(tex,ob,aW,aH,aW,bpp,&dma_ok);uploads++;last_slot=slot;
                upload_us+=sceKernelGetProcessTimeWide()-cp;
                have_frame=1;redraw=1;new_picture=1;picture_us=next_us;
            }
        }
        i++;
        if(seek_target>=0&&output_index<=seek_target&&i<mv.num_samples){if((i&7)==0){vita2d_start_drawing();vita2d_clear_screen();if(have_frame){float sc=960.0f/W;if(440.0f/H<sc)sc=440.0f/H;vita2d_draw_texture_part_scale(tex,(960-W*sc)/2,(440-H*sc)/2,0,0,W,H,sc,sc);}ui_text(32,482,FS_BODY,COL_WHITE,TR("Seeking...","Avançando vídeo..."));vita2d_end_drawing();vita2d_swap_buffers();}continue;}
        if(seek_target>=0){seek_target=-1;clock_started=0;vbase=-1;anchor=sceKernelGetProcessTimeWide()/1000ULL-position;redraw=1;}
        else if(new_picture)position=picture_us/1000;
        if(overdue&&!redraw)continue;
        }
        now=sceKernelGetProcessTimeWide()/1000ULL;
        if(now-stats_at>=2000){
            console_logf("[vid] perf dec=%d present=%d skip=%d err=%d dma=%d avg_decode_us=%llu avg_copy_us=%llu avg_wait_us=%llu avg_draw_us=%llu late_ms=%llu",decoded,presented,skipped,errors,dma_frames,decoded?decode_us/decoded:0,uploads?upload_us/uploads:0,uploads?wait_us/uploads:0,presented?draw_us/presented:0,max_late);
            stats_at=now;
        }
        /* Avoid redrawing unchanged video frames at display refresh rate. */
        if(controls&&!paused&&now>=controls_until){controls=0;redraw=1;}
        if(!redraw&&(!controls||now-last_draw<250)){sceKernelDelayThread(1000);continue;}
        redraw=0;last_draw=now;
        unsigned long long draw_start=sceKernelGetProcessTimeWide();
        float sx=960.0f/W,sy=544.0f/H,sc=(sx<sy?sx:sy)*zoom;
        int dw=(int)(W*sc),dh=(int)(H*sc);
        vita2d_start_drawing();vita2d_clear_screen();ui_rect(0,0,SCREEN_W,SCREEN_H,RGBA8(0,0,0,255));
        if(have_frame)vita2d_draw_texture_part_scale(tex,(960-dw)/2,(544-dh)/2,0,0,W,H,sc,sc);
        if(controls||paused){
        ui_rounded_rect(650,10,72,40,8,COL_ELEVATED);ui_text(672,16,FS_BODY,COL_WHITE,"-");
        ui_rounded_rect(730,10,72,40,8,COL_ELEVATED);ui_text(752,16,FS_BODY,COL_WHITE,"+");
        if(can_download){ui_rounded_rect(810,10,72,40,8,COL_ELEVATED);pi_draw(PI_ARROW_DOWN,846,30,26,COL_WHITE);}
        ui_rounded_rect(890,10,56,40,8,COL_ELEVATED);ui_text(908,16,FS_BODY,COL_WHITE,"X");
        ui_rect(0,440,960,104,COL_SIDEBAR);
        ui_rounded_rect(32,455,896,8,4,COL_ELEVATED);int fill=duration?(int)(896*position/duration):0;if(fill>0)ui_rounded_rect(32,455,fill,8,4,COL_BLURPLE);vita2d_draw_fill_circle(32+fill,459,8,COL_WHITE);
        char ts[64];snprintf(ts,sizeof ts,"%02lld:%02lld / %02lld:%02lld",position/60000,(position/1000)%60,duration/60000,(duration/1000)%60);
        ui_text_clip(32,476,FS_TINY,COL_TEXT_MUTED,ts,280);
        ui_text_clip(18,509,FS_SMALL,COL_WHITE,"-10s",130);
        ui_text_clip(170,502,FS_BODY,COL_WHITE,paused?TR("Play","Reproduzir"):TR("Pause","Pausar"),158);
        ui_text_clip(352,502,FS_BODY,COL_WHITE,"+10s",150);
        ui_text_clip(530,502,FS_BODY,COL_WHITE,TR("Restart","Reiniciar"),155);
        ui_text_clip(716,502,FS_BODY,COL_WHITE,TR("Close","Fechar"),200);
        }
        vita2d_end_drawing();
        draw_us+=sceKernelGetProcessTimeWide()-draw_start;
        if(new_picture){
            /* Render before deadline, queue for the preceding VBlank. The
             * display callback latches on the next refresh. */
            vita2d_wait_rendering_done();
            int vc=sceDisplayGetVcount();
            if(vbase<0){vbase=vc+1;vbase_pts=picture_us;}
            int target=vbase+(int)(((picture_us-vbase_pts)*60+500000)/1000000);
            if(target>vc+1&&target-vc<=8){
                while(sceDisplayGetVcount()<target-1)sceDisplayWaitVblankStart();
            }
            int submitted=sceDisplayGetVcount();
            if(submitted>target-1)missed_vblank++;
            vita2d_swap_buffers();sceGxmDisplayQueueFinish();
            int shown=sceDisplayGetVcount();
            if(last_vcount>=0){int gap=shown-last_vcount;if(gap<0)gap=0;if(gap>7)gap=7;gaps[gap]++;}
            last_vcount=shown;
            if(!clock_started){clock_started=1;anchor=sceKernelGetProcessTimeWide()/1000ULL-picture_us/1000;__atomic_store_n(&actx.paused,paused,__ATOMIC_RELEASE);}
            new_picture=0;
        }else vita2d_swap_buffers();
        presented++;
    }
    console_logf("[vid] summary dec=%d present=%d skip=%d err=%d dma=%d avg_copy_us=%llu avg_wait_us=%llu late_ms=%llu",decoded,presented,skipped,errors,dma_frames,uploads?upload_us/uploads:0,uploads?wait_us/uploads:0,max_late);
    console_logf("[vid] native=960x544 max_present_hz=60 bpp=%d cap_skip=%d",bpp*8,cap_skips);
    console_logf("[vid] display gaps 0=%u 1=%u 2=%u 3=%u 4=%u 5=%u 6=%u 7plus=%u missed=%d outputs=%d inputs=%d",gaps[0],gaps[1],gaps[2],gaps[3],gaps[4],gaps[5],gaps[6],gaps[7],missed_vblank,output_index,i);
    free(display_pts);free(pts);
    // Stop audio (signal + wake any blocked Output by waiting it out).
    __atomic_store_n(&astop,1,__ATOMIC_RELEASE);
    if (athread >= 0) { sceKernelWaitThreadEnd(athread, NULL, NULL); sceKernelDeleteThread(athread); athread = -1; }
    free(apcm); apcm = NULL;

    // Drain the closing tap.
    for (int i = 0; i < 150 && tapped(); i++) sceKernelDelayThread(8000);
    vita2d_wait_rendering_done();vita2d_free_texture(tex); free(au);

cleanup:
    __atomic_store_n(&astop,1,__ATOMIC_RELEASE);
    if (athread >= 0) { sceKernelWaitThreadEnd(athread, NULL, NULL); sceKernelDeleteThread(athread); }
    free(apcm);
    if (dec_ok) sceAvcdecDeleteDecoder(&dec);
    if (ob_id >= 0) sceKernelFreeMemBlock(ob_id);
    if (fb_id >= 0) sceKernelFreeMemBlock(fb_id);
    if (lib_ok) sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
    mp4_free(&mv);
    free(data);
    console_logf("[vid] finished result=%d",result);
    return result;
}
int video_play_attachment(const char *url,const char *ca,int can_download){
    imagecache_pause(true);
    int rc=video_play_internal(url,ca,can_download);
    imagecache_pause(false);
    return rc;
}
void video_play(const char *url,const char *ca){(void)video_play_attachment(url,ca,0);}
