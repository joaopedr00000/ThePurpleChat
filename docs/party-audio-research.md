# Party audio research — VitaParty Bridge (01.38)

## Confirmed behavior
Sony's manual distinguishes Prioritize Chat Audio for Party (other apps' chat I/O disabled) from Optimize Volume (other apps' program output lowered). Disable Microphone is a separate global control. The native label is not proof of a functional Discord route.

## Native APIs
- SceAudioOut: MAIN (program), BGM, VOICE. Existing TPC background code chooses VOICE, foreground normally MAIN. Existing voice pipeline decodes/mixes mono at 48 kHz, 960 samples (20 ms), and captures via AudioIn VOICE at 16 kHz/256 samples. Preserve Opus and DAVE; the native SceVoice codec is CELP, not Opus.
- SceAudioInGetStatus(SCE_AUDIO_IN_GETSTATUS_MUTE) is a documented query for system microphone mute (0/1 or negative error on FW 3.60). The resident lab records this and VOICE adoption state, but never opens a mic or changes the user's setting. Future sender must fail closed on unavailable/unknown mute status and discard pending mic frames when mute changes; do not auto-unmute.
- SceVoice provides IN_DEVICE -> OUT_PCMAUDIO and IN_PCMAUDIO -> OUT_DEVICE port topologies to investigate. The Party uses application profile 0x20000000 per VitaSDK reverse-engineered docs for 3.60. Its working memory is 0x40000 bytes (256 KiB), not the entire service's memory. Its PCM format is 16-bit mono 16 kHz; the encoded ports use native CELP. Do not initialize or end a process-global SceVoice instance in SceShell without checking ownership: that could disrupt existing Party services. First test in an isolated app.
- User AudioOut gain/adoption calls affect only the calling process. Kernel AudioOut has PID-specific gain/adoption controls, including ksceAudioOutSetPortVolumeForPid and ksceAudioOutGetPortVolumeForPid. This is a potential ducking mechanism, not proof that Party uses it. Do not hook or replace global voice open/release callbacks, alter other processes, or patch kernel offsets in Lab 1. A later experiment needs verified 3.74 export/permission, process identity, saved gain, bounded ramp, exact restore on stop/disconnect/game switch, recovery and concurrency checks. Never use global master gain as a substitute.
- Menu priority label test remains visual only; do not conflate it with real routing. Existing native microphone checkbox should be reused as a state source, not replaced. Add duration and end-call only when native UI widget lifecycle is validated.
- LowMemMode bypasses a launch-budget check on supported SceShell module IDs; no verified 3.74 offset. Do not incorporate. Allocate dedicated bounded working memory on demand, measure before/after, and release it. Use fixed audio buffers and avoid storing chat UI, messages, avatars or video in resident service.
## Physical tests
1. Install standard 01.38 VPK; manually enable one lab plugin, never both initially. See vitaparty-lab1.md.
2. Start a game and create tone.request; confirm quiet tone audible alongside game; record whether game sound changes. Compare bridge.log actual len/rate/mode, voice_adopt, free memory.
3. If system Disable Microphone is visible, toggle it and confirm mute query tracks it. No capture. Repeat with headphones; do not claim audio/mute success from API return codes alone.
4. Later isolated SceVoice PCM test, then explicit-consent mic test, then real Opus/DAVE service. No Party replacement, kernel module or permanent system modification in this revision.
## References
- https://manuals.playstation.net/document/pb/psvita/party/duringparty.html
- https://manuals.playstation.net/document/en/psvita/basic/menu.html
- https://docs.vitasdk.org/group__SceVoiceUser.html
- https://docs.vitasdk.org/group__SceAudioInUser.html
- https://docs.vitasdk.org/group__SceAudioKernel.html
- https://github.com/vitasdk/vita-headers/blob/master/include/psp2/audioout.h
- https://github.com/GrapheneCt/LowMemMode
Most API semantics documented from firmware 3.60, not measured on 3.74.
