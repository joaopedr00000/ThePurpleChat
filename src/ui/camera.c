#include "ui/camera.h"
#include "console.h"
#include "ui/ui.h"
#include "ui/theme.h"
#include "model/settings.h"
#include <psp2/camera.h>
#include <psp2/ctrl.h>
#include <stdint.h>
#include <stdio.h>

#include <stdlib.h>
#include <string.h>

#include <vita2d.h>
#include <psp2/common_dialog.h>  // SceCommonDialogParam, magic number, PSP2_SDK_VERSION
#include <psp2/gxm.h>  // texture formats, sceGxmMapMemory
#include <psp2/display.h>  // sceDisplayWaitVblankStart
#include <psp2/touch.h>
#include <psp2/kernel/sysmem.h>  // memblocks
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/clib.h>  // sceClibMemset

// Structs adapted from LifeLua (github.com/HarommelRabbid/LifeLua).
#define CL_CAM_WORKING_BUFFER_SIZE   (2 * 1024 * 1024)
#define CL_CAM_OUT_CAP               (4 * 1024 * 1024)
#define CL_CAM_OUT_MODE_JPEG         0x00000001U
#define CL_CAM_RES_640X480           0x00000001U
#define CL_CAM_RES_640X360           0x00000002U
#define CL_CAM_RES_480X480           0x00000004U
#define CL_CAM_DEV_FRONT             0x00000001U
#define CL_CAM_DEV_REAR              0x00000002U
#define CL_CAM_ROT_ENABLE            0x00000001U
#define CL_CAM_OVERLAY_NOT_USE       0x00000000U

typedef struct {
    void     *buffer;
    SceSize   bufferSize;
    SceChar8  reserved[32];
} ClCamJpegParam;

typedef struct {
    void               *buffer;
    SceSize             bufferSize;
    SceGxmTextureType   texType;
    SceGxmTextureFormat texFormat;
    SceChar8            reserved[32];
} ClCamRawParam;

typedef struct {
    void               *buffer;
    SceSize             bufferSize;
    SceUInt32           width, height, stride;
    SceGxmTextureType   texType;
    SceGxmTextureFormat texFormat;
    SceChar8            reserved[32];
} ClCamOverlayImage;

typedef struct {
    SceUInt32            sdkVersion;
    SceCommonDialogParam commonParam;
    SceUInt32            outputMode;
    ClCamRawParam       *memRawParam;
    ClCamJpegParam      *memJpegParam;
    SceChar8             reserved1[8];
    void                *workingBuffer;
    SceInt32             workingBufferSize;
    SceUInt32            availableResolution;
    SceUInt32            initialResolution;
    SceUInt32            availableDevice;
    SceUInt32            initialDevice;
    SceUInt32            rotationMode;
    SceUInt32            overlayMode;
    ClCamOverlayImage   *overlayImage;
    SceChar8             reserved2[48];
} ClCamParam;

typedef struct {
    SceSize   size;
    SceUInt32 width, height, device, orientation;
    SceChar8  reserved[32];
} ClCamOutputParam;

typedef struct {
    SceInt32         result;
    ClCamOutputParam output;
    SceChar8         reserved[32];
} ClCamResult;

extern int sceCameraImportDialogInit(ClCamParam *param);
extern int sceCameraImportDialogGetStatus(void);
extern int sceCameraImportDialogGetResult(ClCamResult *result);
extern int sceCameraImportDialogTerm(void);

bool camera_capture(unsigned char **out, int *out_len)
{
    *out = NULL; *out_len = 0;

    // Camera pipeline scratch: phys-contiguous, GXM-mapped.
    SceUID workId = sceKernelAllocMemBlock("cl_cam_work",
        SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW,
        CL_CAM_WORKING_BUFFER_SIZE, NULL);
    if (workId < 0) { console_logf("[cam] work alloc 0x%08X", (unsigned)workId); return false; }
    void *work = NULL;
    sceKernelGetMemBlockBase(workId, &work);
    sceGxmMapMemory(work, CL_CAM_WORKING_BUFFER_SIZE, SCE_GXM_MEMORY_ATTRIB_READ);

    // Output buffer for the encoded JPEG.
    SceUID outId = sceKernelAllocMemBlock("cl_cam_out",
        SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, CL_CAM_OUT_CAP, NULL);
    if (outId < 0) {
        console_logf("[cam] out alloc 0x%08X", (unsigned)outId);
        sceGxmUnmapMemory(work); sceKernelFreeMemBlock(workId);
        return false;
    }
    void *outbuf = NULL;
    sceKernelGetMemBlockBase(outId, &outbuf);

    ClCamJpegParam jpeg;
    sceClibMemset(&jpeg, 0, sizeof(jpeg));
    jpeg.buffer     = outbuf;
    jpeg.bufferSize = CL_CAM_OUT_CAP;

    ClCamParam p;
    sceClibMemset(&p, 0, sizeof(p));
    _sceCommonDialogSetMagicNumber(&p.commonParam);
    p.sdkVersion          = PSP2_SDK_VERSION;
    p.outputMode          = CL_CAM_OUT_MODE_JPEG;
    p.memJpegParam        = &jpeg;
    p.memRawParam         = NULL;
    p.workingBuffer       = work;
    p.workingBufferSize   = CL_CAM_WORKING_BUFFER_SIZE;
    p.availableResolution = CL_CAM_RES_640X480 | CL_CAM_RES_640X360 | CL_CAM_RES_480X480;
    p.initialResolution   = CL_CAM_RES_640X480;
    p.availableDevice     = CL_CAM_DEV_FRONT | CL_CAM_DEV_REAR;
    p.initialDevice       = CL_CAM_DEV_REAR;
    p.rotationMode        = CL_CAM_ROT_ENABLE;
    p.overlayMode         = CL_CAM_OVERLAY_NOT_USE;
    p.overlayImage        = NULL;

    bool ok = false;
    int ir = sceCameraImportDialogInit(&p);
    if (ir >= 0) {
        // Dialog pump: prime a frame, then end_drawing, update, swap, vblank until FINISHED.
        vita2d_start_drawing();
        vita2d_clear_screen();
        while (sceCameraImportDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) {
            vita2d_end_drawing();
            vita2d_common_dialog_update();
            vita2d_wait_rendering_done();
            vita2d_swap_buffers();
            sceDisplayWaitVblankStart();
            vita2d_start_drawing();
            vita2d_clear_screen();
        }
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_wait_rendering_done();
        vita2d_swap_buffers();
        sceDisplayWaitVblankStart();

        ClCamResult r;
        sceClibMemset(&r, 0, sizeof(r));
        sceCameraImportDialogGetResult(&r);
        if (r.result == SCE_COMMON_DIALOG_RESULT_OK) {
            unsigned char *jb = (unsigned char *)outbuf;
            int len = (int)r.output.size;
            // If the reported size is out of range, scan for the JPEG end-of-image marker.
            if (len <= 2 || len > CL_CAM_OUT_CAP) {
                len = 0;
                for (int i = 2; i < CL_CAM_OUT_CAP - 1; i++)
                    if (jb[i] == 0xFF && jb[i + 1] == 0xD9) { len = i + 2; break; }
            }
            if (len > 2 && jb[0] == 0xFF && jb[1] == 0xD8) {
                unsigned char *cp = malloc((size_t)len);
                if (cp) {
                    memcpy(cp, jb, (size_t)len);
                    *out = cp; *out_len = len; ok = true;
                }
            } else {
                console_logf("[cam] bad jpeg (len=%d b0=%02X b1=%02X)",
                             len, jb[0], jb[1]);
            }
        }
        sceCameraImportDialogTerm();
    } else {
        console_logf("[cam] init 0x%08X", (unsigned)ir);
    }

    sceGxmUnmapMemory(work);
    sceKernelFreeMemBlock(outId);
    sceKernelFreeMemBlock(workId);

    // Drain the dismiss touch; bounded.
    for (int i = 0; i < 150; i++) {
        SceTouchData td;
        if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1) < 0 || td.reportNum == 0) break;
        sceKernelDelayThread(8000);
    }
    return ok;
}

/* Local camera + H264 encoding lab. Capture/encoder parameters adapted from
 * VitaFlux native_video.c (MIT); no network or storage, no video advertised. */
#define MINIH264_IMPLEMENTATION
#define H264E_SVC_API 0
#define H264E_MAX_THREADS 0
#include "minih264e.h"
#define LAB_W 320
#define LAB_H 240
#define LAB_Y (LAB_W*LAB_H)
#define LAB_U (LAB_Y/4)
static unsigned char lab_clip(int v){return v<0?0:v>255?255:(unsigned char)v;}
static void lab_convert(vita2d_texture *tex,const unsigned char *src,int mirror){
    unsigned char *dst=vita2d_texture_get_datap(tex);
    unsigned stride=vita2d_texture_get_stride(tex);
    for(int y=0;y<LAB_H;y++)for(int x=0;x<LAB_W;x++){
        int sx=mirror?LAB_W-1-x:x;
        int c=(int)src[y*LAB_W+sx]-16;
        int u=(int)src[LAB_Y+(y/2)*(LAB_W/2)+sx/2]-128;
        int v=(int)src[LAB_Y+LAB_U+(y/2)*(LAB_W/2)+sx/2]-128;
        if(c<0)c=0;
        unsigned char *p=dst+y*stride+x*4;
        p[0]=lab_clip((298*c+409*v+128)>>8);
        p[1]=lab_clip((298*c-100*u-208*v+128)>>8);
        p[2]=lab_clip((298*c+516*u+128)>>8);p[3]=255;
    }
}
void camera_preview_lab(void){
    unsigned long long start=sceKernelGetProcessTimeWide(),last_read=0,last_frame=~0ULL;
    SceUID mem=sceKernelAllocMemBlock("tpc_cam_lab",SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW,2*1024*1024,NULL);
    void *raw=NULL;vita2d_texture *tex=NULL;
    if(mem>=0&&sceKernelGetMemBlockBase(mem,&raw)>=0&&raw)tex=vita2d_create_empty_texture(LAB_W,LAB_H);
    H264E_create_param_t cfg={0};cfg.width=LAB_W;cfg.height=LAB_H;cfg.gop=15;cfg.const_input_flag=1;cfg.enableNEON=1;cfg.vbv_size_bytes=30000;
    int ep=0,sp=0,encoded=0,encode_errors=0,force_key=1,last_bytes=0;
    H264E_persist_t *enc=NULL;H264E_scratch_t *scratch=NULL;
    if(tex&&H264E_sizeof(&cfg,&ep,&sp)==0&&ep>0&&sp>0&&ep<=4*1024*1024&&sp<=4*1024*1024){enc=malloc((size_t)ep);scratch=malloc((size_t)sp);if(!enc||!scratch||H264E_init(enc,&cfg)){free(enc);free(scratch);enc=NULL;scratch=NULL;}}
    console_logf("[video-lab] H264 available=%d persist=%d scratch=%d",enc!=NULL,ep,sp);
    int dev=g_settings.camera_device?SCE_CAMERA_DEVICE_BACK:SCE_CAMERA_DEVICE_FRONT,opened=0,started=0,rc=tex?0:-1,frames=0,errors=0,have=0,change=1;
    if(!tex)console_logf("[video-lab] allocation failed rc=%d",(int)mem);
    SceCtrlData pad={0};sceCtrlPeekBufferPositive(0,&pad,1);unsigned prev=pad.buttons;
    int prev_touch=1;
    while(sceKernelGetProcessTimeWide()-start<30000000ULL){
        SceCtrlData cur={0};sceCtrlPeekBufferPositive(0,&cur,1);unsigned p=cur.buttons&~prev;prev=cur.buttons;
        SceTouchData td={0};int touch=sceTouchPeek(SCE_TOUCH_PORT_FRONT,&td,1)>=0&&td.reportNum>0;
        if(touch&&!prev_touch){int x=td.report[0].x*960/1920,y=td.report[0].y*544/1088;if(y>=460){if(x<480)p|=SCE_CTRL_TRIANGLE;else p|=SCE_CTRL_CIRCLE;}}
        prev_touch=touch;
        if(p&SCE_CTRL_CIRCLE)break;
        if(p&SCE_CTRL_TRIANGLE){
            if(started)sceCameraStop(dev);
            if(opened)sceCameraClose(dev);
            started=opened=have=0;force_key=1;dev=dev==SCE_CAMERA_DEVICE_FRONT?SCE_CAMERA_DEVICE_BACK:SCE_CAMERA_DEVICE_FRONT;change=1;
        }
        if(change&&tex){
            change=0;last_frame=~0ULL;memset(raw,0,LAB_Y+2*LAB_U);
            SceCameraInfo info={0};info.size=sizeof info;info.priority=SCE_CAMERA_PRIORITY_SHARE;
            info.format=SCE_CAMERA_FORMAT_YUV420_PLANE;info.resolution=SCE_CAMERA_RESOLUTION_320_240;
            info.framerate=SCE_CAMERA_FRAMERATE_15_FPS;info.width=LAB_W;info.height=LAB_H;info.range=1;
            info.sizeIBase=LAB_Y;info.sizeUBase=LAB_U;info.sizeVBase=LAB_U;
            info.pIBase=raw;info.pUBase=(unsigned char*)raw+LAB_Y;info.pVBase=(unsigned char*)raw+LAB_Y+LAB_U;
            rc=sceCameraOpen(dev,&info);
            if(rc>=0){opened=1;rc=sceCameraStart(dev);if(rc>=0)started=1;}
            console_logf("[video-lab] device=%d open=%d start=%d rc=%d",dev,opened,started,rc);
        }
        unsigned long long now=sceKernelGetProcessTimeWide();
        if(started&&now-last_read>=66000ULL){
            last_read=now;SceCameraRead rd={0};rd.size=sizeof rd;rd.mode=1;
            rc=sceCameraRead(dev,&rd);
            if(rc>=0&&rd.frame!=last_frame){
                vita2d_wait_rendering_done();lab_convert(tex,raw,g_settings.camera_mirror&&dev==SCE_CAMERA_DEVICE_FRONT);last_frame=rd.frame;frames++;have=1;
                if(enc&&scratch){H264E_io_yuv_t yuv={{raw,(unsigned char*)raw+LAB_Y,(unsigned char*)raw+LAB_Y+LAB_U},{LAB_W,LAB_W/2,LAB_W/2}};
                    H264E_run_param_t run={0};run.encode_speed=H264E_SPEED_FASTEST;run.desired_frame_bytes=1800;run.qp_min=22;run.qp_max=48;run.frame_type=force_key?H264E_FRAME_TYPE_KEY:H264E_FRAME_TYPE_DEFAULT;
                    unsigned char *coded=NULL;int n=0;int er=H264E_encode(enc,scratch,&run,&yuv,&coded,&n);
                    if(!er&&coded&&n>0&&n<=256*1024){encoded++;last_bytes=n;force_key=0;}else{encode_errors++;force_key=1;}
                }
            }
            else if(rc<0){errors++;if(errors==1||errors%60==0)console_logf("[video-lab] read error rc=%d count=%d",rc,errors);}
        }
        vita2d_start_drawing();vita2d_clear_screen();ui_rect(0,0,960,544,COL_CHAT);
        ui_text_bold(24,18,FS_TITLE,COL_TEXT_BRIGHT,TR("Video lab - local camera","Laboratório de vídeo - câmera local"));
        ui_text_clip(24,60,FS_SMALL,COL_TEXT_MUTED,TR("Local H264 test. Nothing is transmitted or saved.","Teste H264 local. Nada é transmitido ou salvo."),912);
        if(have)vita2d_draw_texture_scale(tex,240,96,1.4f,1.4f);
        else ui_text_clip(240,250,FS_BODY,COL_TEXT_MUTED,rc<0?TR("Camera unavailable - see diagnostics","Câmera indisponível - veja o diagnóstico"):TR("Waiting for camera frames","Aguardando quadros da câmera"),680);
        char status[120];snprintf(status,sizeof status,"%s | 320x240 / 15 fps | frames=%d | errors=%d | %us/30s",dev==SCE_CAMERA_DEVICE_FRONT?"FRONT":"REAR",frames,errors,(unsigned)((now-start)/1000000ULL));
        ui_text_clip(24,434,FS_TINY,COL_TEXT_MUTED,status,912);
        char enc_status[96];snprintf(enc_status,sizeof enc_status,"H264: %d frames | %d bytes | errors=%d",encoded,last_bytes,encode_errors);ui_text_clip(24,412,FS_TINY,COL_TEXT_MUTED,enc_status,912);
        ui_rounded_rect(24,460,444,60,10,COL_ELEVATED);ui_text_clip(40,477,FS_BODY,COL_TEXT_BRIGHT,TR("Triangle: switch camera","Triângulo: trocar câmera"),412);
        ui_rounded_rect(492,460,444,60,10,COL_BLURPLE);ui_text_clip(508,477,FS_BODY,COL_WHITE,TR("Circle: return to call","Círculo: voltar à chamada"),412);
        vita2d_end_drawing();vita2d_swap_buffers();sceDisplayWaitVblankStart();
    }
    if(started)sceCameraStop(dev);
    if(opened)sceCameraClose(dev);
    vita2d_wait_rendering_done();if(tex)vita2d_free_texture(tex);if(mem>=0)sceKernelFreeMemBlock(mem);
    free(enc);free(scratch);console_logf("[video-lab] H264 frames=%d errors=%d last_bytes=%d",encoded,encode_errors,last_bytes);
    console_logf("[video-lab] end frames=%d errors=%d elapsed_ms=%u",frames,errors,(unsigned)((sceKernelGetProcessTimeWide()-start)/1000ULL));
}
