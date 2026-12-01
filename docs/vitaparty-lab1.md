# VitaParty Bridge Lab 1 / QuickMenu Lab 1 — 01.37
CangaçoDev BR. Experimental, no Discord network or microphone in these plugins yet. No live Party patch, no kernel plugin, no permanent system files modified. The regular gd VPK and original VDSC00001 title are unchanged. Both SUPRX binaries are bundled at data/plugins/; no automatic loading or config.txt modification. 

## Test one plugin at a time
Backup the active tai config (ur0:tai/config.txt or ux0:tai/config.txt depending on setup) first. Copy VitaPartyBridge.suprx from ux0:app/VDSC00001/data/plugins/ to ur0:tai/. Under existing *main add ur0:tai/VitaPartyBridge.suprx, reboot. No other changes. Start a game, keep it running 30-60s, read ux0:data/discord/party-lab/bridge.log. Heartbeat every five seconds, global free memory counters (not a process RSS measure), 15-minute maximum. For audio: while the game is running create an empty tone.request in that directory using FTP, one quiet 5-second tone through VOICE port. No capture. To stop create bridge.stop (remove before future tests), then remove config line and reboot. If shell fails to load, use HENkaku plugin bypass (hold L during boot where supported) or recovery method appropriate to your setup, restore config. Do not test both modules together initially.

QuickMenu: remove bridge config line, add ur0:tai/VitaPartyQuickMenu.suprx under *main after copying. Default is observation only. Check quickmenu.log for hook status and matched label; open actual quick menu while in Party to expose native priority control. To try visual substitution create empty menu-label-test.enable before reboot. It changes only matching English/PT labels returned through the documented ScePafToplevel API; on 3.74 the API or resource may be different, and the hook may fail or never match. The native Party callback is unchanged: this is NOT Discord audio prioritization. No hardcoded firmware offsets, no arbitrary memory writes. Remove the config line and reboot to revert. The actual timer, native mic mute and ducking will require confirmed UI and audio control paths.

## Memory
LowMemMode disables SceShell's launch budget check for certain firmware module IDs; its source lacks a verified 3.74 ID. It neither compresses RAM nor allocates a dedicated voice budget. Do not incorporate its bypass. Bridge lab allocates a 64 KiB USER_RW block only during tone, uses one 32 KiB worker stack and logs free memory before/after; it frees the block and port. No game budget changes. Next measure real voice-service memory and implement bounded Opus/DAVE pools; stop cleanly if capacity insufficient. No promise of 64 KiB for actual Discord.
## References
https://github.com/GrapheneCt/LowMemMode
https://github.com/GrapheneCt/PSVshellPlus
https://github.com/psv-plugins-archive/QuickMenuPlus/blob/master/ScePaf.yml (PAF NIDs, no GPL source copied)
https://manuals.playstation.net/document/en/psvita/party/duringparty.html


01.38: bridge additionally records the native system microphone mute query, VOICE adoption, and actual PCM port configuration. These calls are read-only and do not open or record the microphone. Test with the native Disable Microphone checkbox off/on while a game is running; if the option is not exposed, do not force it. `native_mic_mute=0` means unmuted, 1 means muted (documented on 3.60), negative values mean unsupported/error. A successful VOICE port open alone does not prove that the game will hear its output. See `docs/party-audio-research.md`.


01.39: fix missing SceSysmem user stub for memory APIs and use sceClibMemset rather than compiler-generated libc memset in the no-default-libraries plugins. CI builds and converts both lab modules before the main application, so future plugin build failures surface earlier. No change to runtime features or permissions; physical tests still required.


01.40: explicitly retain module_stop at link time (the linker garbage collector previously removed the unreferenced stop symbol). CI checks both module_start and module_stop with nm before attempting SELF conversion. Both entrypoints are required, not optional.


01.41 boot diagnostics: the first action in module_start writes `ur0:tai/TPC-bridge-boot.log` or `ur0:tai/TPC-quickmenu-boot.log` before SceShell lookup. Then log the actual return codes from lookup, mkdir, thread creation/start or PAF hook. If ux0 is not ready, normal log writes retry directory creation and fall back to `ur0:tai/TPC-bridge.log` or `ur0:tai/TPC-quickmenu.log`. No permission or mount bypass; if neither boot log is produced, verify active tai config, exact copied module path and a full reboot (absence alone cannot distinguish loader rejection from I/O permission failure). No audio is played automatically. Test one plugin at a time, copy the new binaries over the old copies in ur0:tai and reboot. Do not create logs manually. This is diagnostic only, not real Discord calls.


01.42: hardware boot logs from 01.41 confirmed both module entrypoints ran, SceShell lookup succeeded, Bridge created its worker and started it; QuickMenu's export hook returned 0x90010002 (TAI_ERROR_NOT_FOUND). taiHEN USAGE.md documents that shared-library exports cannot be hooked. Try the SceShell import of the same known PAF function instead, without guessing firmware offsets. Log first invocation separately from matching Party priority label; allow both bate-papo and bate papo. Keep visual substitution opt-in and original native callback unchanged. If import lookup also fails, identify the actual caller and import NIDs rather than force a patch. Bridge remains a tone-only lab; collect bridge.log (not only boot log) while a game runs and after tone.request. References: https://github.com/yifanlu/taiHEN/blob/master/error.h and https://github.com/yifanlu/taiHEN/blob/master/USAGE.md.
