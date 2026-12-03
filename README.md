# MoonX360 GPU

Moonlight client for the Xbox 360, with H.264 decoded on the console's GPU. Based on [MoonX360](https://github.com/fransley2/MoonX360) by fransley2.

The old CPU decoder tops out around 50 fps on a busy scene. This one holds 60 and shows the picture sooner.

720p60, 20 Mbit/s, Sunshine host, busy scene:

| | CPU client (fastest mode, no deblocking) | MoonX360 GPU |
|---|---|---|
| Frames per second | ~50 | 60 |
| First packet to screen | ~26 ms | 17 ms |
| PC to capture card, median | 301 ms | 150 ms |
| Deblocking filter | skipped | on, bit-exact |

On an easy scene the gap shrinks to 7 ms on the console and about 30 ms end to end. Details are at the bottom.

Beta. Tested on one RGH console with Sunshine on Windows. Apollo and Vibepollo are untested.

## Install

1. You need an RGH or JTAG Xbox 360 with DashLaunch, and a PC running Sunshine with H.264 on.
2. Download `MoonX360-GPU-v0.1-beta.zip` from the release page and extract it.
3. Copy the `MoonX360` folder to the console, for example `Hdd1:\Apps\MoonX360\`. Add it to Aurora's game list and start `default.xex`.
4. Pick your PC on Home (or add it by IP), enter the PIN on the Sunshine pairing page, then press A on an app.
5. To update, replace `default.xex` and keep the `moonlight` folder next to it. It holds your settings, hosts and pairing.

Back + Start opens the Quick Menu during a stream. Hold LB + RB + L3 + R3 for two seconds to leave it.

## Settings

Stream Settings, on each PC's page. They apply from the next connection.

- Resolution, FPS, Bitrate: default 1280x720, 60 FPS, 20 Mbit/s.
- V-Sync: on by default. It costs about 11 ms and tears less. Off is the fastest and tears.
- Tear limit (V-Sync off only): 30, 60 or 90 percent of the screen, or Off.

Client Settings (LB / RB switches between Home and Client Settings) covers the console's own options: controller, interface, language, audio, advanced options and diagnostics.

## Known issues

- In long still scenes the picture can slowly turn pink. A refresh every 5 seconds limits it (on by default, Advanced > Video Refresh).
- 1080p is untested.
- With V-Sync off the picture tears.

---

## Technical details

### How the decoder works

The CPU only parses the H.264 stream, using FFmpeg's parser on four threads. Vertex shaders on the GPU do the rest: inverse transform, motion compensation, intra prediction and the deblocking filter. The output matches FFmpeg's software decoder bit for bit.

There is no FFmpeg fallback. A stream the GPU decoder cannot build ends with an error.

Supported: H.264 High profile, 8-bit 4:2:0, progressive, CABAC and CAVLC, I/P/B pictures, multiple slices, multiple references, weighted prediction.
Not supported: interlaced video, sub-8x8 motion partitions, HEVC, AV1, HDR.

The interface is also simpler than the original: Home lists the PCs, a PC opens its page with the apps as tiles and a Stream Settings button, and Y opens the host actions.

### How the latency was measured

Settings: 720p60, 20 Mbit/s, Sunshine on a PC. A millisecond clock page on the PC is the timestamp, and an HDMI capture card on the Xbox records it. The compared CPU client is the original MoonX360 in its fastest mode: FFmpeg with the deblocking filter skipped, so its picture is worse.

Two scenes: "still" is the clock page alone, with little to decode. "Moving" adds a panning textured scene whose parse time (8.5 ms) is close to a real game (about 9.5 ms measured on BeamNG).

V-Sync off flips at once and tears. V-Sync on waits for the next vertical blank when a picture is ready late in the scan-out. In the runs, 0 to 20 percent of the pictures still tore, near the top of the screen.

### Time per picture on the console, in ms

GPU columns are measured on the console (median, averaged over six blocks of 512 pictures). CPU columns are computed from the client's stats line plus the same network and scan-out numbers, because the old client has no latency log.

| Step | Still, CPU | Still, GPU | Moving, CPU | Moving, GPU |
|---|---|---|---|---|
| Host: encode and send | 1.1 | 1.1 | 1.3 | 1.3 |
| First to last packet | 0.6 | 0.6 | 2.3 | 2.3 |
| Last packet to parsed (CPU: fully decoded) | 12.2 | 4.6 | 18.1 | 8.5 |
| GPU reconstruction and present call | 0 | 0.8 | 0 | 0.8 |
| Present to visible on screen | 5.0 | 5.0 | 5.3 | 5.3 |
| First packet to screen, V-Sync off | 18 | 11 | 26 | 17 |
| V-Sync on, extra wait | +16 | +11 to +13 | +16 | +12 |
| First packet to screen, V-Sync on | 34 | 22 to 24 | 42 | 29 |

The host row is not part of the "first packet to screen" sums.

### End to end, in ms

From the PC's clock to the capture card, median. Still scene: two runs each. Moving scene: one run. The capture card and the PC add about 140 ms to every number. Two runs of the same setting differ by up to 30 ms, so read the still rows as roughly 30 ms accurate.

| | Still, CPU | Still, GPU | Moving, CPU | Moving, GPU |
|---|---|---|---|---|
| V-Sync off | 167, 184 | 163, 131 | 301 | 150 |
| V-Sync on | 199, 199 | 151, 167 | 303 | 170 |

On the still scene the GPU build is about 28 ms faster with V-Sync off and about 40 ms faster with V-Sync on. On the moving scene the CPU client cannot keep up: it receives and shows about 50 pictures per second, and the delay grows.

### Build

You need the Xbox 360 SDK (not included) and Python 3. `python xdk/build.py app xex` writes `xdk/build/default.xex`. See [xdk/README.md](xdk/README.md).

### License

GPL-3.0, see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). MoonX360 builds on Xenonlight and Moonlight.
