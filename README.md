# MoonX360 GPU

A game streaming client for the Xbox 360 (Moonlight protocol, for Sunshine hosts). This fork decodes H.264 on the console's GPU.

It is based on [MoonX360](https://github.com/fransley2/MoonX360) by fransley2, which builds on Xenonlight and Moonlight. GPL-3.0, see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Status: v0.1 beta. Tested on one RGH console with Sunshine on Windows. Apollo and Vibepollo are not tested.

## What is different

The original MoonX360 decodes video with FFmpeg on the CPU. Here the CPU only parses the H.264 stream (FFmpeg's parser, four threads). Vertex shaders on the GPU do the rest: inverse transform, motion compensation, intra prediction and the deblocking filter. The output is bit-exact with FFmpeg's software decoder.

- Decoding is GPU only. There is no FFmpeg fallback. A stream the GPU decoder cannot build ends with an error.
- Supported: H.264 High profile, 8-bit 4:2:0, progressive, CABAC and CAVLC, I/P/B pictures, multiple slices, multiple references, weighted prediction. Not supported: interlaced video, sub-8x8 motion partitions, HEVC, AV1, HDR.
- Simpler interface: Home lists the PCs, a PC opens its page with the apps as tiles and a Stream Settings button, Y opens the host actions.

## Latency

720p60, 20 Mbit/s, Sunshine on a PC, a millisecond clock page on the PC as the timestamp. Compared: the original CPU client in its fastest mode (FFmpeg with the deblocking filter skipped, so a worse picture) and this build (bit-exact). Two kinds of content: "still" is the clock page alone (little to decode), "moving" adds a panning textured scene (parse time like a real game, about 9.5 ms measured on BeamNG). V-Sync off flips at once and tears. V-Sync on is this build's default: a picture that is ready late in the scan-out waits for the next vertical blank (in the runs 0 to 20 percent of the pictures still tore, near the top of the screen).

Time per picture on the console, in ms. GPU column: measured on the console (median, average over six blocks of 512 pictures). CPU column: computed from the client's stats line plus the same network and scan-out numbers (the old client has no latency log).

| Step | Still: CPU | Still: GPU | Moving: CPU | Moving: GPU |
|---|---|---|---|---|
| Host: encode and send | 1.1 | 1.1 | 1.3 | 1.3 |
| Console: first to last packet | 0.6 | 0.6 | 2.3 | 2.3 |
| Console: last packet to parsed (CPU: fully decoded) | 12.2 | 4.6 | 18.1 | 8.5 |
| Console: GPU reconstruction and present call | 0 | 0.8 | 0 | 0.8 |
| Console: present to visible on screen | 5.0 | 5.0 | 5.3 | 5.3 |
| **First packet to screen, V-Sync off** | **18** | **11** | **26** | **17** |
| V-Sync on: extra wait | +16 | +11 to +13 | +16 | +12 |
| **First packet to screen, V-Sync on** | **34** | **22 to 24** | **42** | **29** |

With moving content the CPU client cannot keep up: it receives and shows about 50 pictures per second instead of 60 and the delay grows. The GPU build holds 60.

End to end, from the PC's clock to the capture card, median in ms (still: two runs each; moving: one run). The capture card and the PC add about 140 ms to every number, and two runs of one setting differ by up to 30 ms, so read the still rows as roughly 30 ms accurate.

| | Still: CPU | Still: GPU | Moving: CPU | Moving: GPU |
|---|---|---|---|---|
| V-Sync off | 167, 184 | 163, 131 | 301 | 150 |
| V-Sync on | 199, 199 | 151, 167 | 303 | 170 |

With still content the GPU build is about 28 ms faster with V-Sync off and about 40 ms faster with V-Sync on. With moving content it is about 150 ms faster, because the CPU client falls behind.

## Install

1. Needs an RGH or JTAG Xbox 360 with DashLaunch, and a PC with Sunshine (H.264 on).
2. Download `MoonX360-GPU-v0.1-beta.zip` from the release page and extract it.
3. Copy the `MoonX360` folder to the console, for example `Hdd1:\Apps\MoonX360\`. Add it to Aurora's game list and start `default.xex`.
4. Home lists the PCs it finds. Pick one (or choose Add host manually), enter the PIN on the Sunshine pairing page, then start an app with A.
5. Updating: replace `default.xex` and keep the `moonlight` folder next to it (settings, hosts and pairing).

During a stream, Back + Start opens the Quick Menu. LB + RB + L3 + R3 held for two seconds leaves the stream.

## Settings

Stream Settings (on a PC's page), applied on the next connection:

- Resolution, FPS, Bitrate. Defaults: 1280x720, 60 FPS, 20 Mbit/s.
- V-Sync. On (default): fewer tears, about 11 ms more delay. Off: lowest delay, tears.
- Tear limit (V-Sync off only): 30, 60 or 90 percent of the screen, or Off.

Client Settings (LB / RB switches between Home and Client Settings) holds the console's own options: controller, interface, language, audio, advanced options and diagnostics.

## Known issues

- In long still scenes the picture can slowly turn pink. A refresh every 5 seconds limits it (on by default, Advanced > Video Refresh).
- 1080p is untested.
- With V-Sync off the picture tears.

## Build

Needs the Xbox 360 SDK (not included) and Python 3. `python xdk/build.py app xex` writes `xdk/build/default.xex`. See [xdk/README.md](xdk/README.md).
