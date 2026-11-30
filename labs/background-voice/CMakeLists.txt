cmake_minimum_required(VERSION 3.10)
if(NOT DEFINED ENV{DOLCESDK})
  message(FATAL_ERROR "Set DOLCESDK to a compatible DolceSDK installation (boot parameters required)")
endif()
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{DOLCESDK}/share/dolce.toolchain.cmake" CACHE PATH "toolchain")
endif()
project(TPCBackgroundLab C)
include("$ENV{DOLCESDK}/share/dolce.cmake" REQUIRED)
set(CMAKE_C_STANDARD 99)
add_compile_options(-Wall -Wextra)
# Separate package; never overwrite VDSC00001 or its data.
set(LAB_ID TPCBG0001)
set(SERVICE_ID TPCBG0002)
set(BOOT_MAIN "${CMAKE_CURRENT_BINARY_DIR}/boot_param.bin")
set(BOOT_BG "${CMAKE_CURRENT_BINARY_DIR}/boot_param2.bin")
add_custom_command(OUTPUT "${BOOT_MAIN}" "${BOOT_BG}"
  COMMAND dolce-make-bootparam app_memsize 0x1000 "${BOOT_MAIN}"
  COMMAND dolce-make-bootparam app_memsize 0x1000 attribute 0x03 "${BOOT_BG}"
  VERBATIM)
add_custom_target(lab_boot_params DEPENDS "${BOOT_MAIN}" "${BOOT_BG}")
dolce_gen_libs(TPCBgAppUtil_stubs SceBgAppUtil.yml LIB SceBgAppUtil_stub_weak)
add_executable(tpc_bg_launcher launcher.c)
target_link_libraries(tpc_bg_launcher SceLibKernel_stub SceIofilemgr_stub SceSysmodule_stub SceAppMgr_stub SceBgAppUtil_stub_weak)
add_dependencies(tpc_bg_launcher lab_boot_params)
dolce_create_self(eboot.bin tpc_bg_launcher UNSAFE BOOT_PARAM "${BOOT_MAIN}")
add_executable(tpc_bg_service service.c)
target_link_libraries(tpc_bg_service SceLibKernel_stub SceIofilemgr_stub SceAppMgr_stub)
add_dependencies(tpc_bg_service lab_boot_params)
dolce_create_self(eboot2.bin tpc_bg_service UNSAFE BOOT_PARAM "${BOOT_BG}")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo"
  COMMAND dolce-mksfoex -s APP_VER=01.00 -d ATTRIBUTE=17305600 -s CATEGORY=gdd
    -s INSTALL_DIR_ADDCONT=${LAB_ID} -s INSTALL_DIR_SAVEDATA=${LAB_ID}
    -s TITLE_ID=${SERVICE_ID} -s STITLE=TPC-BG-Lab -s TITLE=TPC-BG-Lab-Service
    TPC-BG-Lab-Service "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo" VERBATIM)
set(DOLCE_MKSFOEX_FLAGS "${DOLCE_MKSFOEX_FLAGS} -d ATTRIBUTE=16809984 -s CATEGORY=gdc -s PUBTOOLINFO=has_bg=1")
dolce_create_vpk(TPC-BG-Lab1.vpk ${LAB_ID} eboot.bin
  VERSION 01.00 NAME "TPC Background Lab 1"
  FILE "${CMAKE_CURRENT_BINARY_DIR}/eboot2.bin" eboot2.bin
  FILE "${CMAKE_CURRENT_BINARY_DIR}/param2.sfo" sce_sys/param2.sfo
  FILE "${CMAKE_CURRENT_SOURCE_DIR}/../../sce_sys/icon0.png" sce_sys/icon0.png)
