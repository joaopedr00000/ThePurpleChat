#pragma once
#include <vita2d.h>
#define VF_CALL_PANEL RGBA8(8,8,9,235)
#define VF_CALL_NORMAL_BG RGBA8(18,18,19,255)
#define VF_CALL_MUTED_BG RGBA8(42,15,15,255)
#define VF_CALL_MUTED_FG RGBA8(250,70,65,255)
#define VF_CALL_NORMAL_FG RGBA8(226,226,230,255)
#define VF_CALL_HANG_BG RGBA8(255,56,52,255)
static inline unsigned vf_call_button_bg(int hang,int muted){return hang?VF_CALL_HANG_BG:muted?VF_CALL_MUTED_BG:VF_CALL_NORMAL_BG;}
static inline unsigned vf_call_button_fg(int hang,int muted){return hang?RGBA8(255,255,255,255):muted?VF_CALL_MUTED_FG:VF_CALL_NORMAL_FG;}
