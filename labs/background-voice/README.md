# ThePurpleChat — Background Voice Lab 1 (source only)

Isolated proof of concept. The installed ThePurpleChat remains VDSC00001. The lab uses TPCBG0001 (launcher) and TPCBG0002 (OS-paired background service). The launcher asks the OS to start eboot2.bin, writes diagnostics and exits. The service records a heartbeat every second for at most 180 seconds of monotonic time; no credentials, Discord connection, microphone, audio, hooks, sleep override or always-on daemon. Starting the lab is an explicit opt-in. No claim of live calling yet.

## Build gate
Requires a compatible DolceSDK with dolce-make-bootparam and dolce_create_self BOOT_PARAM support, as demonstrated by BG-App-PSV. The main app's VitaSDK CI does not build this standalone directory. The SDK/packaging and hardware have not yet been validated. Build from this directory:
```sh
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE="$DOLCESDK/share/dolce.toolchain.cmake"
cmake --build build
```
Before installing, inspect the resulting VPK: eboot.bin, eboot2.bin, sce_sys/param.sfo and sce_sys/param2.sfo must be present with the two lab IDs. Do not install if packaging fails or if either ID conflicts with an installed title.

## Hardware test after a verified build
1. Close ThePurpleChat; back up prior log ux0:data/TPC-BG-Lab1.log or remove it.
2. Open the lab bubble once. It intentionally exits after requesting the background service. Leave its LiveArea card intact.
3. Open a native game immediately and play for 60–120 seconds. Repeat a separate run for Adrenaline, RetroArch and a memory-heavy native game.
4. After 3 minutes check ux0:data/TPC-BG-Lab1.log in VitaShell. Expect launcher module/start success, regularly spaced service ticks and END. Report gaps or missing END, game, firmware and loaded plugins. Do not test sleep as a success criterion yet. Restarting the Vita ends any remaining probe.
5. No plugin installation is required by this probe. Test stock behavior before considering LowMemMode, NoSharedFb or other system modifications.

## References and credits
- GrapheneCt, BG-App-PSV: https://github.com/GrapheneCt/BG-App-PSV — separate process, boot params and SFO pairing; API identifiers from the sample (no source copied).
- GrapheneCt, BGFTP (MIT): https://github.com/GrapheneCt/BGFTP — minimal launcher exiting and service coexistence, termination caveats.
- GrapheneCt, PSVshellPlus (MIT), and Electry's PSVshell: https://github.com/GrapheneCt/PSVshellPlus — future quick-menu integration.
- Vita-shell-companion by Breezyslasher and ElevenMPV-A by GrapheneCt: https://github.com/Breezyslasher/vita-shell-companion — reference only, its plugin is GPL-3.0; no code imported into MIT ThePurpleChat.
- MusicPremium: https://github.com/swimming92404/MusicPremium — background output policy reference, not evidence of microphone capture or voice calls.
