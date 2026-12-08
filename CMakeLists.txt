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
set(VITA_APP_NAME  "VitaParty Native Lab")
set(VITA_TITLEID   "TPCBG0011")
set(VITA_VERSION   "01.69" CACHE STRING "Monotonic VPK APP_VER (NN.NN)")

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
add_executable(${PROJECT_NAME}
  src/main.c
  src/storage.c
  src/party_lab/installer.c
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
target_compile_definitions(${PROJECT_NAME} PRIVATE APP_TITLEID="${VITA_TITLEID}" APP_VERSION="${VITA_VERSION}" APP_RELEASE="native-bg-lab-6" APP_REVISION="${TPC_REVISION}")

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
  SceSysmodule_stub SceProcessmgr_stub SceIofilemgr_stub SceSysmem_stub
  SceRtc_stub SceCommonDialog_stub SceIme_stub
  SceDisplay_stub SceGxm_stub SceCtrl_stub
  SceAppMgr_stub SceAppUtil_stub SceTouch_stub SceHid_stub ScePower_stub
  SceVideodec_stub SceCodecEngine_stub SceCamera_stub SceKernelDmacMgr_stub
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
option(TPC_INTEGRATED_BG "Native background pair (experimental; promotion fails on tested Vita)" OFF)
if(TPC_INTEGRATED_BG AND VOICE_JOIN_ENABLE AND VOICE_DAVE_ENABLE AND VD_UNSAFE_VPK)
  target_compile_definitions(${PROJECT_NAME} PRIVATE TPC_INTEGRATED_BG=1)
  target_link_libraries(${PROJECT_NAME} SceBgAppUtil_stub)
  get_target_property(BG_SOURCES ${PROJECT_NAME} SOURCES)
  list(REMOVE_ITEM BG_SOURCES src/main.c)
  set(TPC_NATIVE_MIN_BUDGET_KIB "8192" CACHE STRING "Minimal native control USER_RW budget in KiB")
  if(NOT TPC_NATIVE_MIN_BUDGET_KIB MATCHES "^(4096|8192)$")
    message(FATAL_ERROR "Minimal lab supports 4096 or 8192 KiB only")
  endif()
  add_executable(tpc_bg_service src/bg_lab4/minimal_service.c)
  get_target_property(BG_INCLUDES ${PROJECT_NAME} INCLUDE_DIRECTORIES)
  get_target_property(BG_LIBS ${PROJECT_NAME} LINK_LIBRARIES)
  get_target_property(BG_DEFS ${PROJECT_NAME} COMPILE_DEFINITIONS)
  list(REMOVE_ITEM BG_DEFS TPC_INTEGRATED_BG=1)
  target_include_directories(tpc_bg_service PRIVATE ${BG_INCLUDES})
  target_link_libraries(tpc_bg_service SceLibKernel_stub SceKernelThreadMgr_stub SceProcessmgr_stub SceIofilemgr_stub SceAppMgr_stub SceAudio_stub)
  target_compile_definitions(tpc_bg_service PRIVATE ${BG_DEFS} TPC_BG_LAB4=1 TPC_NATIVE_LAB=1 VD_UNSAFE_VPK=1 TPC_NATIVE_MIN_BUDGET_KIB=${TPC_NATIVE_MIN_BUDGET_KIB})
  # Independent, small launcher; only the service contains the voice stack.
  set_property(TARGET ${PROJECT_NAME} PROPERTY SOURCES src/bg_lab4/minimal_launcher.c)
  target_compile_definitions(${PROJECT_NAME} PRIVATE TPC_NATIVE_LAB=1 TPC_NATIVE_MIN_BUDGET_KIB=${TPC_NATIVE_MIN_BUDGET_KIB})
  target_compile_options(${PROJECT_NAME} PRIVATE -ffunction-sections -fdata-sections)
  target_link_options(${PROJECT_NAME} PRIVATE -Wl,--gc-sections)
  target_compile_options(tpc_bg_service PRIVATE -ffunction-sections -fdata-sections)
  target_link_options(tpc_bg_service PRIVATE "-Wl,--defsym=__sce_headroom=0x4000" -Wl,--gc-sections)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin"
    COMMAND ${VITA_ELF_CREATE} $<TARGET_FILE:tpc_bg_service> "${CMAKE_CURRENT_BINARY_DIR}/bg-service.velf"
    COMMAND ${VITA_MAKE_FSELF} -c -m ${TPC_NATIVE_MIN_BUDGET_KIB} -at 3 "${CMAKE_CURRENT_BINARY_DIR}/bg-service.velf" "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin"
    DEPENDS tpc_bg_service VERBATIM)
  add_custom_target(tpc_bg_service_self ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin")
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo"
    COMMAND ${VITA_MKSFOEX} -s APP_VER=${VITA_VERSION} -d ATTRIBUTE=528384 -d ATTRIBUTE2=0 -d PARENTAL_LEVEL=1 -d REGION_DENY=0 -d SAVEDATA_MAX_SIZE=1048576 -s VERSION=01.00 -s CONTENT_ID=HB0001-TPCBG0012_00-0000000000000000 -s CATEGORY=gdd -s INSTALL_DIR_ADDCONT=TPCBG0011 -s INSTALL_DIR_SAVEDATA=TPCBG0011 -s TITLE_ID=TPCBG0012 -s STITLE=TPC-Voice -s TITLE=TPC-Voice TPC-Voice "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo" VERBATIM)
  add_custom_target(tpc_bg_param ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo")
  set(VITA_MKSFOEX_FLAGS "-d ATTRIBUTE=16814080 -d ATTRIBUTE_MINOR=17 -d ATTRIBUTE2=0 -d PARENTAL_LEVEL=1 -s PSP2_DISP_VER=03.600 -d PSP2_SYSTEM_VER=56623104 -s CONTENT_ID=HB0001-TPCBG0011_00-0000000000000000 -s CATEGORY=gdc -s PUBTOOLINFO=has_bg=1")
  set(TPC_BG_VPK_FILES FILE "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin" eboot2.bin FILE "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo" sce_sys/param2.sfo)
endif()
# Voice-only module, loaded on explicit handoff, never in tai config.
option(TPC_SHELL_VOICE "Experimental on-demand SceShell voice service" ON)
if(TPC_SHELL_VOICE AND VOICE_JOIN_ENABLE AND VOICE_DAVE_ENABLE AND VD_UNSAFE_VPK AND NOT TPC_INTEGRATED_BG)
  target_compile_definitions(${PROJECT_NAME} PRIVATE TPC_INTEGRATED_BG=1 TPC_SHELL_VOICE_UI=1)
  get_target_property(SHELL_SOURCES ${PROJECT_NAME} SOURCES)
  list(REMOVE_ITEM SHELL_SOURCES src/main.c src/party_lab/installer.c)
  add_executable(VitaPartyVoice_elf src/party_lab/voice_module.c src/bg_lab4/service.c ${SHELL_SOURCES})
  get_target_property(SHELL_INCLUDES ${PROJECT_NAME} INCLUDE_DIRECTORIES)
  get_target_property(SHELL_LIBS ${PROJECT_NAME} LINK_LIBRARIES)
  get_target_property(SHELL_DEFS ${PROJECT_NAME} COMPILE_DEFINITIONS)
  list(REMOVE_ITEM SHELL_DEFS TPC_INTEGRATED_BG=1 TPC_SHELL_VOICE_UI=1)
  target_include_directories(VitaPartyVoice_elf PRIVATE ${SHELL_INCLUDES})
  target_link_libraries(VitaPartyVoice_elf ${SHELL_LIBS} taihen_stub SceSysmem_stub)
  target_compile_definitions(VitaPartyVoice_elf PRIVATE ${SHELL_DEFS} TPC_BG_LAB4=1 TPC_SHELL_VOICE=1 TPC_LAB_VERSION="${VITA_VERSION}" VD_UNSAFE_VPK=1)
  target_compile_options(VitaPartyVoice_elf PRIVATE -g0 -ffunction-sections -fdata-sections)
  target_link_options(VitaPartyVoice_elf PRIVATE "-Wl,--defsym=__sce_headroom=0x4000" -Wl,-e,module_start -Wl,--undefined=module_stop -Wl,--gc-sections)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/VitaPartyVoice.suprx"
    COMMAND ${VITA_ELF_CREATE} -e "${CMAKE_SOURCE_DIR}/src/party_lab/VitaPartyVoice.yml" $<TARGET_FILE:VitaPartyVoice_elf> "${CMAKE_CURRENT_BINARY_DIR}/VitaPartyVoice.velf"
    COMMAND ${VITA_MAKE_FSELF} -c "${CMAKE_CURRENT_BINARY_DIR}/VitaPartyVoice.velf" "${CMAKE_CURRENT_BINARY_DIR}/VitaPartyVoice.suprx"
    DEPENDS VitaPartyVoice_elf "${CMAKE_SOURCE_DIR}/src/party_lab/VitaPartyVoice.yml" VERBATIM)
  add_custom_target(VitaPartyVoice_self ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/VitaPartyVoice.suprx")
  list(APPEND TPC_PARTY_FILES FILE "${CMAKE_CURRENT_BINARY_DIR}/VitaPartyVoice.suprx" "data/plugins/VitaPartyVoice.suprx")
endif()
# Optional, explicitly enabled by the tester outside the app. Never auto-edit tai config.
option(TPC_PARTY_LABS "Bundle experimental SceShell plugins" OFF)
if(NOT TPC_INTEGRATED_BG OR TPC_PARTY_LABS)
  message(FATAL_ERROR "Native lab requires TPC_INTEGRATED_BG=ON and TPC_PARTY_LABS=OFF")
endif()
if(TPC_PARTY_LABS)
  list(APPEND TPC_PARTY_FILES
    FILE "${CMAKE_SOURCE_DIR}/assets/qmr/QuickMenuReborn.suprx" "data/plugins/QuickMenuReborn.suprx"
    FILE "${CMAKE_SOURCE_DIR}/assets/qmr/qmr_plugin.rco" "data/plugins/qmr_plugin.rco"
    FILE "${CMAKE_SOURCE_DIR}/assets/qmr/SHA256SUMS" "data/plugins/QMR-SHA256SUMS")
  # QuickMenuReborn user-library import stub; no direct PAF hooks.
  set(TPC_QMR_STUB_DIR "${CMAKE_CURRENT_BINARY_DIR}/qmr_stubs")
  add_custom_command(OUTPUT "${TPC_QMR_STUB_DIR}/libQuickMenuReborn_stub.a"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${TPC_QMR_STUB_DIR}"
    COMMAND vita-libs-gen-2 "-yml=${CMAKE_SOURCE_DIR}/src/party_lab/qmr_imports.yml" "-output=${TPC_QMR_STUB_DIR}"
    COMMAND make -s -C "${TPC_QMR_STUB_DIR}"
    DEPENDS "${CMAKE_SOURCE_DIR}/src/party_lab/qmr_imports.yml" VERBATIM)
  add_custom_target(tpc_qmr_stubs DEPENDS "${TPC_QMR_STUB_DIR}/libQuickMenuReborn_stub.a")
  foreach(lab IN ITEMS VitaPartyBridge VitaPartyQuickMenu)
    add_executable(${lab}_elf src/party_lab/${lab}.c)
    target_compile_options(${lab}_elf PRIVATE -Os -g0 -ffunction-sections -fdata-sections)
    target_compile_definitions(${lab}_elf PRIVATE TPC_LAB_VERSION="${VITA_VERSION}")
    target_link_options(${lab}_elf PRIVATE -nostartfiles -nodefaultlibs -Wl,-e,module_start -Wl,--undefined=module_stop -Wl,--gc-sections "-Wl,--defsym=__sce_headroom=0x4000")
    target_link_libraries(${lab}_elf SceLibKernel_stub SceKernelThreadMgr_stub SceKernelModulemgr_stub SceProcessmgr_stub SceIofilemgr_stub SceSysmem_stub SceAudio_stub SceAudioIn_stub taihen_stub gcc)
    if(lab STREQUAL "VitaPartyQuickMenu")
      add_dependencies(${lab}_elf tpc_qmr_stubs)
      target_link_libraries(${lab}_elf "${TPC_QMR_STUB_DIR}/libQuickMenuReborn_stub.a")
    endif()
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${lab}.suprx"
      COMMAND ${VITA_ELF_CREATE} -e "${CMAKE_SOURCE_DIR}/src/party_lab/${lab}.yml" $<TARGET_FILE:${lab}_elf> "${CMAKE_CURRENT_BINARY_DIR}/${lab}.velf"
      COMMAND ${VITA_MAKE_FSELF} -c "${CMAKE_CURRENT_BINARY_DIR}/${lab}.velf" "${CMAKE_CURRENT_BINARY_DIR}/${lab}.suprx"
      DEPENDS ${lab}_elf "${CMAKE_SOURCE_DIR}/src/party_lab/${lab}.yml" VERBATIM)
    add_custom_target(${lab}_self ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${lab}.suprx")
    list(APPEND TPC_PARTY_FILES FILE "${CMAKE_CURRENT_BINARY_DIR}/${lab}.suprx" "data/plugins/${lab}.suprx")
  endforeach()
endif()
if(VD_UNSAFE_VPK)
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
  ${TPC_PARTY_FILES}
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
  FILE    third_party/licenses/QuickMenuReborn.txt data/licenses/QuickMenuReborn.txt
  FILE third_party/licenses/VitaFlux-MIT.txt data/licenses/VitaFlux-MIT.txt
  FILE    third_party/minih264-LICENSE.txt data/licenses/minih264.txt
)

if(TARGET tpc_bg_service_self)
  add_dependencies(${PROJECT_NAME}.vpk-vpk tpc_bg_service_self tpc_bg_param)
endif()

if(TPC_PARTY_LABS)
  add_dependencies(${PROJECT_NAME}.vpk-vpk VitaPartyBridge_self VitaPartyQuickMenu_self)
endif()
if(TARGET VitaPartyVoice_self)
  add_dependencies(${PROJECT_NAME}.vpk-vpk VitaPartyVoice_self)
endif()
