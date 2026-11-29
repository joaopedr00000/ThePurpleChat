# Go Live viewer — 360p/30 target (not yet implemented)

The current Voice Experimental build receives voice audio with DAVE and can display the remote user's streaming flag. It does **not** subscribe to Go Live or decode live video. The MP4 attachment player already uses Vita hardware AVC decoding, but it is not a Go Live receiver.

## Required implementation and acceptance gates

- Subscribe to one authorized Go Live stream with its own stream gateway/transport/session; do not reuse the voice-only session or bypass DAVE. Handle STREAM_CREATE, STREAM_SERVER_UPDATE, stream termination and disconnect. Do not advertise a video decoder until available.
- Negotiate H.264 (hardware AVC) and request at most 360p/30 FPS via receive quality controls. If the sender cannot supply a suitable layer, do not accept unbounded frames. A local downscale happens after decode and does not reduce source decoder memory requirements. Unsupported codecs or oversized sources must fail safely.
- Implement authenticated video DAVE framing with codec-specific unencrypted ranges, per-sender keys, replay protection, RTP sequence/timestamp handling, bounded reassembly and keyframe requests. Validate against official DAVE vectors and real Discord sessions.
- Allocate only one decoder and bounded packet/frame buffers. Keep voice audio, stream audio if supported, and stream/control rendering live. Stop and release on source change, leaving stream, error or call ending.
- Exclusive viewing mode: enter only after a valid stream subscription and decoder are ready. Suppress chat/sidebar/settings interactions, pause image downloads/decodes, message rendering and other foreground media; retain gateway heartbeat and minimal voice state. Do not suspend the whole network or voice workers. Only exit controls are accepted. Restore the prior call layout and resume normal UI after cleanup. A frozen chat image must not allocate another full-size texture if RAM is tight.
- Verify real hardware RAM/VRAM use and 30 FPS, packet loss, reconnect, stream quality switch, call continuity, and memory recovery. No performance target is claimed until measured on Vita.

Reference: https://discord.com/blog/how-it-all-goes-live-an-overview-of-discords-streaming-technology
DAVE: https://github.com/discord/dave-protocol/blob/main/protocol.md

This build's incoming/outgoing, compact and expanded call UI is independent of the future Go Live receiver.
