cmake_minimum_required(VERSION 3.10)

## VitaSDK toolchain bootstrap ------------------------------------------------
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake"
        CACHE PATH "VitaSDK toolchain")
  else()
    message(FATAL_ERROR "VITASDK is not set. `export VITASDK=/usr/local/vitasdk`.")
  endif()
endif()

project(discord C CXX)
include("${VITASDK}/share/vita.cmake" REQUIRED)

## App identity ---------------------------------------------------------------
set(VITA_APP_NAME  "Discord")
set(VITA_TITLEID   "VDSC00001")
option(TPC_BG_LAB4 "Isolated background voice lab package" ON)
if(TPC_BG_LAB4)
  set(VITA_APP_NAME "TPC Party Real B1")
  set(VITA_TITLEID "TPCBG0008")
endif()
set(VITA_VERSION   "01.17" CACHE STRING "Monotonic VPK APP_VER (NN.NN)")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter -O2 -g -fno-pic -fno-pie)
# Enable RTTI and exceptions; silence psabi notes.
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -frtti -fexceptions -Wno-psabi")

## Exit after auto-running spikes on boot.
option(CORDLESS_AUTOEXIT "Exit after auto-running spikes (for Vita3K capture)" OFF)

## Keep chain-trust verification on but skip TLS hostname matching.
option(CORDLESS_INSECURE_TLS "Obsolete insecure TLS option (rejected)" OFF)

## Sources --------------------------------------------------------------------
if(TPC_BG_LAB4)
  option(TPC_BG4_PARTY_PROBE "Minimal offline Party-style probe" OFF)
  if(TPC_BG4_PARTY_PROBE)
    set(TPC_ENTRY src/bg_lab4/party_service.c src/bg_lab4/sim_call.c src/bg_lab4/party_log.c src/log_format.c)
  else()
    set(TPC_ENTRY src/bg_lab4/service.c src/bg_lab4/sim_call.c)
  endif()
else()
  set(TPC_ENTRY src/main.c)
endif()
add_executable(${PROJECT_NAME}
  ${TPC_ENTRY}
  src/storage.c
  src/update/updater.c
  src/update/notice.c
  src/update/notice_format.c
  src/console.c
  src/log_format.c
  src/net_common.c
  src/tls/vita_mbedtls_port.c
  src/tls/https_get.c
  src/tls/ca_bundle.c
  src/tls/ws_client.c
  src/media/sounds.c
  src/media/mp4.c
  src/media/video_player.c
  src/media/audio_player.c
  src/media/record.c
  src/util/b64.c
  src/util/clipboard.c
  src/auth/racrypto.c
  src/auth/remoteauth.c
  src/auth/native_login.c
  src/auth/tokenstore.c
  src/auth/privatefile.c
  src/api/discord.c
  src/gateway/gateway.c
  src/voice/voice.c
  src/voice/voice_crypto.c
  src/voice/voice_audio.c
  src/voice/dave_frame.c
  src/voice/dave.cpp
  src/model/store.c
  src/model/settings.c
  src/model/i18n.c
  src/ui/qr.c
  src/ui/ime.c
  src/ui/inlinekbd.c
  src/ui/photo.c
  src/ui/camera.c
  src/ui/theme.c
  src/ui/phosphor.c
  src/ui/ui.c
  src/ui/browser.c
  src/ui/imagecache.c
  third_party/qrcodegen.c
  third_party/stb_impl.c
)

if(TPC_BG_LAB4 AND TPC_BG4_PARTY_PROBE)
  # Replace the full app source list, rather than relying on linker dead-code elimination.
  set_property(TARGET ${PROJECT_NAME} PROPERTY SOURCES ${TPC_ENTRY})
  target_compile_definitions(${PROJECT_NAME} PRIVATE TPC_BG4_PARTY_PROBE=1)
endif()

# Embed original SVG paths into a generated C string array.
set(PI_NAMES chat-circle users compass notepad plus gear microphone microphone-slash phone phone-disconnect push-pin magnifying-glass caret-left caret-right hash user shield paint-brush monitor translate code sign-out smiley image at x list text-aa arrow-down speaker-slash speaker-high headphones headphones-slash star star-fill)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/phosphor_data.h" "static const char *const pi_svg[] = {\n")
foreach(PI IN LISTS PI_NAMES)
  file(READ "${CMAKE_SOURCE_DIR}/third_party/phosphor/${PI}.svg" SVG)
  string(REPLACE "currentColor" "#ffffff" SVG "${SVG}")
  string(REPLACE "\n" "" SVG "${SVG}")
  string(REPLACE "\r" "" SVG "${SVG}")
  string(REPLACE "\"" "\\\"" SVG "${SVG}")
  file(APPEND "${CMAKE_CURRENT_BINARY_DIR}/phosphor_data.h" "\"${SVG}\",\n")
endforeach()
file(APPEND "${CMAKE_CURRENT_BINARY_DIR}/phosphor_data.h" "};\n")
target_include_directories(${PROJECT_NAME} PRIVATE
  ${CMAKE_CURRENT_BINARY_DIR}
  src
  third_party
  third_party/mbedtls/include
  ${VITASDK}/arm-vita-eabi/include/freetype2
  # vendored mlspp headers plus bytes/tls/hpke helpers
  third_party/mlspp/include
  third_party/mlspp/lib/bytes/include
  third_party/mlspp/lib/tls_syntax/include
  third_party/mlspp/lib/hpke/include
)

## Pass the title ID to the app as APP_TITLEID.
execute_process(COMMAND git -c safe.directory=${CMAKE_SOURCE_DIR} rev-parse --short=12 HEAD WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE TPC_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT TPC_REVISION MATCHES "^[0-9a-f]+$")
  set(TPC_REVISION "unknown")
endif()
target_compile_definitions(${PROJECT_NAME} PRIVATE APP_TITLEID="${VITA_TITLEID}" APP_VERSION="${VITA_VERSION}" APP_RELEASE="1.0.1-beta.1" APP_REVISION="${TPC_REVISION}")

if(TPC_BG_LAB4)
  if(NOT VOICE_JOIN_ENABLE OR NOT VOICE_DAVE_ENABLE)
    # The options are supplied by the existing voice-experimental CI.
    message(FATAL_ERROR "BG Lab 4 requires both voice and DAVE enabled")
  endif()
  target_compile_definitions(${PROJECT_NAME} PRIVATE TPC_BG_LAB4=1)
  if(NOT TPC_BG4_PARTY_PROBE)
    target_compile_options(${PROJECT_NAME} PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(${PROJECT_NAME} PRIVATE -Wl,--gc-sections)
  endif()
endif()
if(CORDLESS_AUTOEXIT)
  target_compile_definitions(${PROJECT_NAME} PRIVATE CORDLESS_AUTOEXIT=1)
endif()
if(CORDLESS_INSECURE_TLS)
  message(FATAL_ERROR "Disabling TLS hostname verification is not supported")
endif()
# Optional override for the Discord client_build_number.
# Refresh with scripts/refresh_build_number.sh, then pass -DCLIENT_BUILD_NUMBER=NNN.
if(DEFINED CLIENT_BUILD_NUMBER)
  target_compile_definitions(${PROJECT_NAME} PRIVATE CLIENT_BUILD_NUMBER=${CLIENT_BUILD_NUMBER})
endif()

option(VOICE_JOIN_ENABLE "Experimental voice channel join (untested)" OFF)
option(VOICE_DAVE_ENABLE "Experimental DAVE voice encryption (untested)" OFF)
if(VOICE_JOIN_ENABLE AND NOT VOICE_DAVE_ENABLE)
  message(FATAL_ERROR "Voice testing requires VOICE_DAVE_ENABLE=ON")
endif()
if(VOICE_JOIN_ENABLE)
  target_compile_definitions(${PROJECT_NAME} PRIVATE VOICE_JOIN_ENABLE=1)
endif()
if(VOICE_DAVE_ENABLE)
  target_compile_definitions(${PROJECT_NAME} PRIVATE VOICE_DAVE_ENABLE=1)
endif()

## Link libraries.
# Reserve room for SCE module metadata inserted by vita-elf-create.
target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--defsym=__sce_headroom=0x4000")
target_link_libraries(${PROJECT_NAME}
  # JSON
  jansson
  # MLS engine for DAVE voice E2EE (mlspp core + mbedTLS HPKE shim).
  ${CMAKE_SOURCE_DIR}/third_party/mlspp/lib/libmlspp_core.a
  # mbedTLS 3.6 (vendored) TLS libraries
  ${CMAKE_SOURCE_DIR}/third_party/mbedtls/lib/libmbedtls.a
  ${CMAKE_SOURCE_DIR}/third_party/mbedtls/lib/libmbedx509.a
  ${CMAKE_SOURCE_DIR}/third_party/mbedtls/lib/libmbedcrypto.a
  # graphics libraries
  vita2d
  freetype png jpeg webpdemux webp pthread bz2 z
  # Opus codec for voice audio (VitaSDK portlib)
  opus
  ScePgf_stub ScePvf_stub
  # Sce stubs
  SceNet_stub SceNetCtl_stub
  SceLibKernel_stub SceKernelThreadMgr_stub SceKernelModulemgr_stub
  SceSysmodule_stub SceProcessmgr_stub SceIofilemgr_stub
  SceRtc_stub SceCommonDialog_stub SceIme_stub
  SceDisplay_stub SceGxm_stub SceCtrl_stub
  SceAppMgr_stub SceAppUtil_stub SceTouch_stub SceHid_stub ScePower_stub
  SceVideodec_stub SceCodecEngine_stub SceCamera_stub
  SceAudiodec_stub SceAudio_stub SceAudioIn_stub
  SceClipboard_stub
  m
)

# A release signing key is public, never a private signing secret.
set(VD_UPDATE_PUBLIC_KEY "" CACHE STRING "Ed25519 release public key (64 hex characters)")
if(NOT VD_UPDATE_PUBLIC_KEY STREQUAL "")
  string(LENGTH "${VD_UPDATE_PUBLIC_KEY}" VD_KEY_LEN)
  if(NOT VD_KEY_LEN EQUAL 64 OR NOT VD_UPDATE_PUBLIC_KEY MATCHES "^[0-9a-fA-F]+$")
    message(FATAL_ERROR "Invalid Ed25519 release public key")
  endif()
  find_library(VD_SODIUM_LIB sodium)
  find_path(VD_SODIUM_INCLUDE sodium.h)
  if(NOT VD_SODIUM_LIB OR NOT VD_SODIUM_INCLUDE)
    message(FATAL_ERROR "Signed updates require the VitaSDK libsodium port")
  endif()
  target_include_directories(${PROJECT_NAME} PRIVATE ${VD_SODIUM_INCLUDE})
  target_link_libraries(${PROJECT_NAME} ${VD_SODIUM_LIB})
  target_compile_definitions(${PROJECT_NAME} PRIVATE VD_UPDATE_SIGNING_KEY="${VD_UPDATE_PUBLIC_KEY}")
else()
  message(STATUS "No release trust key: automatic updates disabled")
endif()

# Independent public trust anchor for startup notices.
set(VD_NOTICE_PUBLIC_KEY "" CACHE STRING "Ed25519 notice public key (64 hex characters)")
if(NOT VD_NOTICE_PUBLIC_KEY STREQUAL "")
  string(LENGTH "${VD_NOTICE_PUBLIC_KEY}" VD_NOTICE_KEY_LEN)
  if(NOT VD_NOTICE_KEY_LEN EQUAL 64 OR NOT VD_NOTICE_PUBLIC_KEY MATCHES "^[0-9a-fA-F]+$")
    message(FATAL_ERROR "Invalid Ed25519 notice public key")
  endif()
  find_library(VD_SODIUM_LIB sodium)
  find_path(VD_SODIUM_INCLUDE sodium.h)
  if(NOT VD_SODIUM_LIB OR NOT VD_SODIUM_INCLUDE)
    message(FATAL_ERROR "Signed notices require the VitaSDK libsodium port")
  endif()
  target_include_directories(${PROJECT_NAME} PRIVATE ${VD_SODIUM_INCLUDE})
  target_link_libraries(${PROJECT_NAME} ${VD_SODIUM_LIB})
  target_compile_definitions(${PROJECT_NAME} PRIVATE VD_NOTICE_SIGNING_KEY="${VD_NOTICE_PUBLIC_KEY}")
else()
  message(STATUS "No notice trust key: remote safety notices disabled")
endif()

# Optional echo cancellation, using the VitaSDK portlib if present.
find_library(SPEEXDSP_LIB speexdsp)
if(SPEEXDSP_LIB)
  target_link_libraries(${PROJECT_NAME} ${SPEEXDSP_LIB})
  target_compile_definitions(${PROJECT_NAME} PRIVATE VD_HAVE_AEC=1)
endif()

## VPK assembly ---------------------------------------------------------------
# Optional user-provided sound pack; files are PCM s16le mono 48kHz.
set(SOUND_VPK_FILES)
foreach(SOUND mute unmute message join leave ring ringback)
  if(EXISTS "${CMAKE_SOURCE_DIR}/assets/sounds/${SOUND}.pcm")
    list(APPEND SOUND_VPK_FILES FILE "assets/sounds/${SOUND}.pcm" "data/sounds/${SOUND}.pcm")
  endif()
endforeach()
option(VD_UNSAFE_VPK "Allow elevated Vita homebrew permissions" ON)
if(TPC_BG_LAB4)
  target_compile_definitions(${PROJECT_NAME} PRIVATE VD_UNSAFE_VPK=1)
  # Explicit SELF flags: current VitaSDK supports -m (KiB) and -at (attribute).
  # Independent BG process; no assumptions about older tools silently accepting flags.
  add_executable(tpc_bg_launcher src/bg_lab4/launcher.c)
  target_include_directories(tpc_bg_launcher PRIVATE src)
  if(TPC_BG4_PARTY_PROBE)
    target_compile_definitions(tpc_bg_launcher PRIVATE TPC_BG4_PARTY_PROBE=1)
    set(BG4_BUDGET 16384)
    set(BG4_SFO_ATTR 528384)
  else()
    set(BG4_BUDGET 32768)
    set(BG4_SFO_ATTR 528384)
  endif()
  target_link_options(tpc_bg_launcher PRIVATE "-Wl,--defsym=__sce_headroom=0x4000")
  target_link_libraries(tpc_bg_launcher vita2d freetype png jpeg webp pthread bz2 z ScePgf_stub ScePvf_stub SceDisplay_stub SceGxm_stub SceCtrl_stub SceAppMgr_stub SceLibKernel_stub SceKernelThreadMgr_stub SceProcessmgr_stub SceIofilemgr_stub SceSysmodule_stub SceBgAppUtil_stub SceRtc_stub ScePower_stub SceCommonDialog_stub m)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin"
    COMMAND ${VITA_ELF_CREATE} $<TARGET_FILE:${PROJECT_NAME}> "${CMAKE_CURRENT_BINARY_DIR}/bg4-service.velf"
    COMMAND ${VITA_MAKE_FSELF} -c -m ${BG4_BUDGET} -at 3 "${CMAKE_CURRENT_BINARY_DIR}/bg4-service.velf" "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin"
    DEPENDS ${PROJECT_NAME} VERBATIM)
  add_custom_target(tpc_bg_service_self ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin")
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo"
    COMMAND ${VITA_MKSFOEX} -s APP_VER=01.17 -d ATTRIBUTE=${BG4_SFO_ATTR} -s CATEGORY=gdd -s INSTALL_DIR_ADDCONT=TPCBG0008 -s INSTALL_DIR_SAVEDATA=TPCBG0008 -s TITLE_ID=TPCBG0009 -s STITLE=TPC-BG4 -s TITLE=TPC-BG4-Service TPC-BG4-Service "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo" VERBATIM)
  add_custom_target(tpc_bg_param ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo")
  vita_create_self(${PROJECT_NAME}.self tpc_bg_launcher UNSAFE)
  if(TPC_BG4_PARTY_PROBE)
    set(VITA_MKSFOEX_FLAGS "-d ATTRIBUTE=16814080 -d ATTRIBUTE_MINOR=17 -s CATEGORY=gdc -s PUBTOOLINFO=has_bg=1")
  else()
    set(VITA_MKSFOEX_FLAGS "-d ATTRIBUTE=16814080 -d ATTRIBUTE_MINOR=17 -s CATEGORY=gdc -s PUBTOOLINFO=has_bg=1")
  endif()
  set(TPC_BG_VPK_FILES FILE "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin" eboot2.bin FILE "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo" sce_sys/param2.sfo)
elseif(VD_UNSAFE_VPK)
  target_compile_definitions(${PROJECT_NAME} PRIVATE VD_UNSAFE_VPK=1)
  vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME} UNSAFE)
else()
  target_compile_definitions(${PROJECT_NAME} PRIVATE VD_UNSAFE_VPK=0)
  vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME})
endif()
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} ${PROJECT_NAME}.self
  VERSION ${VITA_VERSION}
  NAME    ${VITA_APP_NAME}
  ${SOUND_VPK_FILES}
  ${TPC_BG_VPK_FILES}
  # Custom LiveArea art (scripts/gen_livearea.py).
  FILE    sce_sys/icon0.png                     sce_sys/icon0.png
  FILE    sce_sys/pic0.png                      sce_sys/pic0.png
  FILE    sce_sys/livearea/contents/bg.png      sce_sys/livearea/contents/bg.png
  FILE    sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE    sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE    assets/discord-loading.png   data/discord-loading.png
  FILE    assets/cacert.pem            data/cacert.pem
  FILE    assets/fonts/Inter-Regular.ttf   data/fonts/Inter-Regular.ttf
  FILE    assets/fonts/Inter-SemiBold.ttf  data/fonts/Inter-SemiBold.ttf
  FILE    assets/emoji_atlas.png           data/emoji_atlas.png
  FILE    third_party/licenses/Phosphor.txt data/licenses/Phosphor.txt
  FILE    third_party/licenses/NanoSVG.txt data/licenses/NanoSVG.txt
)

# The SDK vita_create_vpk macro does not necessarily track FILE inputs as
# generated targets. Explicit ordering prevents packaging a partially written SELF.
if(TPC_BG_LAB4)
  add_dependencies(${PROJECT_NAME}.vpk-vpk tpc_bg_service_self tpc_bg_param)
endif()
