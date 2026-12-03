# MoonX360 GPU v0.1 beta

## Video

- New GPU H.264 decoder: the CPU parses the stream and the GPU rebuilds the pictures. About 11 ms from the first packet to the screen at 720p60 (22 ms with V-Sync on).
- It is always on and shown in Stream Settings as "Video decoder: GPU (hardware accelerated)". There is no FFmpeg fallback: a stream the GPU decoder cannot handle ends with an error.
- V-Sync on uses a present threshold of 30 percent: few tears, about 11 ms more delay than V-Sync off.
- Known issue: the picture can slowly turn pink in still scenes. A refresh every 5 seconds limits it and is on by default.

## Interface

- Home lists your computers. Select one to open its page: apps (A starts one), Stream Settings, refresh, wake, unpair, details and host settings.
- The Library, All Apps and Library & Hosts screens are gone. Recent games and the bottom bar are gone from Home.
- Settings is now Client Settings (MoonX360's own settings, not the host's). Connection test moved to Advanced > Technical diagnostics and now shows its result.
- Stream Settings has Resolution, FPS, Bitrate and V-Sync. With V-Sync off, Tear limit (30, 60, 90 or Off) sets how late in the frame a new picture may still be shown at once.
- Stream profiles, Image Quality, Streaming Recommendations and Fast Decode are removed. Saved profile files are ignored.

- The Quick Menu opens with Back + Start (was Back + L3) during a stream.

## Defaults for new installs

720p, 60 FPS, 20 Mbit/s, V-Sync on, refresh every 5 seconds. Existing settings are kept.

## Build

- The earlier system-decoder code (xdk/gpudec, xav.lib) is removed. The build no longer links xav.lib.
