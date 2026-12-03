# MoonX360: own GPU H.264 decoder, plan (draft 2026-11-20)

Goal: 720p60 Moonlight stream, full quality (bit-exact with FFmpeg, deblocking on), smooth 60 fps, lowest latency.
The CPU only parses; the GPU builds the picture and shows it. Pixels never go back to the CPU.

Labels: [measured] on the console, [stream] measured on a Sunshine H.264 dump with ffmpeg 9.0.2
`-bsf:v trace_headers`, [source] read in the code (file:line), [estimate] not measured.

## 1. What the stream contains [stream]

- 1280x720 (80x45 macroblocks, no cropping), High profile (100), level 3.2, CABAC, 4:2:0, 8-bit, progressive.
- 129 pictures: 38 IDR (I slices) + 91 P. No B, SP or SI slices. Every picture is a reference (nal_ref_idc 3).
  38 IDRs in ~2 s is more than a normal stream; the cause is unknown (probably IDR requests while recording).
- 8 slices per picture, always at the same rows (first_mb 0, 400, 880, 1280, 1760, 2240, 2640, 3120 = 5 or 6
  macroblock rows each).
- SPS: max_num_ref_frames 1, POC type 2, max_num_reorder 0, no scaling matrices. MoonX360 asks for one reference:
  `maxNumReferenceFrames` "1" in `deps/moonlight-common-c/src/SdpGenerator.c:475` [source].
- PPS: transform_8x8_mode 1 (so 8x8 transforms and intra 8x8 must be supported), weighted_pred 0,
  constrained_intra_pred 0 (intra blocks in P pictures read inter neighbours), deblocking control present.
- Slices: deblocking on across slice edges (disable_deblocking_filter_idc 0, offsets 0), no ref count override,
  no list modification, no MMCO, no long-term references.
- Not yet known (counted in M0): share of I4x4 / I8x8 / I16x16 / PCM macroblocks, intra macroblocks in P
  pictures, sub-8x8 partitions.

## 2. Data flow

```
network -> FFmpeg parse (4 slice workers) -> job slot --(flush)--> render thread issues GPU passes -> display
                                                                     1 IDCT        coefficients -> residual
                                                                     2 Inter       reference planes + residual -> tiles
                                                                     3 Intra       levels, tiles -> tiles
                                                                     4 Deblock     248 steps on tiles (existing)
                                                                     5 Detile      tiles -> Y, U, V planes
```

The planes of picture N are the reference of N+1 and what the display shader reads. CPU parses N+1 while the GPU
builds N.

## 3. Cutting FFmpeg down to entropy decoding [source]

FFmpeg fork: `xdk/deps/XBMC-360/libraries/ffmpeg/libavcodec` (libavcodec 54.92). Slice threading
(`thread_type = FF_THREAD_SLICE`, `video_xdk.cpp:551`).

- `decode_slice_body` (`h264.c:4335`) calls `ff_h264_decode_mb_cabac` (entropy) and then `ff_h264_hl_decode_mb`
  (prediction + IDCT on pixels) at `h264.c:4379/4388` (CABAC) and `4451/4459` (CAVLC). In GPU mode the second
  call is replaced by `gpu_job_mb(h)`, which copies the macroblock into the job:
  - type and partitions (`cur_pic.f.mb_type`), motion vectors per 4x4 (`cur_pic.f.motion_val[0]` after
    write-back; ref index must be 0),
  - intra modes (already corrected for missing neighbours by `ff_h264_check_intra4x4_pred_mode` /
    `ff_h264_check_intra_pred_mode`, `h264_cabac.c:2048-2057`) and the availability masks
    (`topleft/topright_samples_available`, used at `h264.c:2258-2290`),
  - coefficients from `h->mb` (already dequantized). The luma DC (I16x16) and chroma DC transforms stay on the
    CPU (`h264_luma_dc_dequant_idct`, chroma DC): they work on coefficients, not pixels,
  - PCM samples.
  Then it zeroes the used coefficient blocks, as the IDCT does today (`h264idct_template.c:65,139`).
- Deblocking: the existing record mode stays as it is. `ff_h264_deblock_hook` records alpha, beta, tc per edge
  instead of filtering (`h264_loopfilter.c:122-250`), the first row of each slice is recorded again after all
  slices (`gpu_deblock_fixup`, `h264.c:4246`). This already decodes slices in parallel with cross-slice
  deblocking and was bit-exact on 129 pictures (commit 71c484a).
- Off in GPU mode, because they touch pixels: `decode_finish_row` edge drawing / band callback, error
  concealment (`error_concealment = 0`).
- Check that the parse never reads pixels: M0 fills FFmpeg's picture buffers with a pattern before each picture;
  the jobs must be identical with and without it.

## 4. Job format (CPU -> GPU)

One job slot per picture, in physical memory (`XPhysicalAlloc`), 3 slots. All records 16 bytes (one vertex
fetch), lists sorted so that each draw reads a contiguous range.

| List | Record | Sorted by |
|---|---|---|
| Header | picture type, size, count and offset of every list below | - |
| Coefficients 4x4 | block address (x, y, plane) + 16 int16 (3 records) | - |
| Coefficients 8x8 | block address + 64 int16 | - |
| Inter blocks | x, y, block size (8x8, or 4x4 for sub-8x8 partitions), mv x/y (quarter pel), coded flag | fraction class (one shader each, as MultiPlex MC) |
| Intra blocks | x, y, size (4x4, 8x8, 16x16, chroma 8x8), mode, availability bits | level, then mode family |
| PCM | x, y + 384 samples | - |
| Deblock | the existing 16-byte jobs (`gpu_deblock.cpp:36`): alpha, beta, tc per edge, x, y, part | step (fixed slot ranges, no sorting) |

P-skip macroblocks are inter blocks with no residual. CPU flushes the written range (`__dcbst` + `__sync`, as
`gpu_deblock.cpp:57`); the render thread calls `InvalidateGpuCache` on it before the first draw
(H3b: without it the GPU reads stale data [measured]).

## 5. GPU passes

All passes: vertex shaders with memexport, one work item = one block or 4 pixels, built on the PC (shader
generator next to `scripts/gen_deblock_shaders.py`). Integer math in floats, exact rules from MultiPlex H2/H3:
read 8-bit as `floor(t*255+0.5)`, `>>` as `floor(v/2^k)`, write `n/255` [measured]. Every shader stays under
30 fetches (about 50 fetches hung the console [measured]).

1. **IDCT** (all coded blocks, no dependencies, 1-2 draws): coefficients -> residual buffer (int16, macroblock
   order). Stores `(idct + 32) >> 6` without clipping; the add and clip happen in the next passes, which gives
   the same result as FFmpeg's `idct_add`.
2. **Inter** (no dependencies): per block, read the reference planes as textures (L8, clamped sampler = FFmpeg's
   edge emulation, bit-exact in MultiPlex H3d [measured]), 6-tap / bilinear by class, add residual, clip, write the
   wave tiles. One reference, no weights, so no second pass and no mixing.
3. **Intra** (dependent): the CPU gives every intra block a level = 1 + highest level of the intra blocks it
   reads (left, up, up-right, up-left; inter blocks are level 0). Level k is one export step (one draw per mode
   family). Intra never reads across a slice edge, so the 8 slices run side by side. Worst case (an IDR made
   only of 4x4 blocks): 319 + 2 x 23 + 1 = 366 levels per 6-row slice [estimate]; P pictures with a few intra
   macroblocks: a handful.
4. **Deblock**: the existing MoonX360 port as is (`gpu_deblock.cpp`, shaders `db_luma_v/h/vs/hs`,
   `db_chroma_v/h`): wave x + y, vertical and horizontal step per wave, 124 waves x 2 = 248 steps at 720p, only
   macroblocks with an edge get a job. The copy-in and copy-out of today's port go away: passes 2 and 3 write
   the tiles directly.
5. **Detile**: the existing `gd_detile_luma/chroma` shaders write the planes with a 256-byte aligned pitch
   (needed for linear texture headers [measured]).

Per-step sync: `BeginExport` / `EndExport` with `D3D__NoExtraVerticesInEndExport = TRUE` (4.8 us per step
instead of 26.6 [measured]).

## 6. Display and memory

- Display: `XGSetTextureHeader` LIN_L8 headers over the three planes, given to the existing YUV shader in place of
  the textures it uploads today (`video_xdk.cpp:674`). No copy.
- 3 plane sets (reference, being written, being shown). With 2 sets a decode draw could overwrite a plane while an
  earlier display draw still reads it [estimate: the GPU can overlap draws].

| Buffer (720p) | Size |
|---|---|
| Planes, 3 sets (luma 1280 x 720, chroma pitch 768) | 4.4 MB |
| Wave tiles (existing layout, (80 + 45) x 68 tiles) | 3.3 MB |
| Residual buffer (int16, every pixel) | 2.8 MB |
| Job slots, 3 x (coefficients 2.8 + records 0.5 + deblock 2.2) | 16.5 MB |
| Total | about 27 MB [estimate] |

Each buffer gets its own stream constant (memexport reaches only the first 32 MB [measured]). Free memory in
the running client is measured in M0. 1080p would need about 2.3x.

## 7. Pipeline and synchronisation

- Decoder thread: parses picture N into a free slot (4 slice workers), runs the fixup, flushes, posts the slot
  to the render thread. If no slot is free it waits on an event.
- Render thread: for each posted slot in order: `InvalidateGpuCache(slot)`, passes 1-5, `InsertFence`; then the
  display draw of the newest picture and `Swap`. The CPU never waits for the GPU here; GPU commands run in order.
- The render thread checks the fence of each slot (`IsFencePending`) and marks it free; only the render thread
  touches the D3D device.
- Every picture must be decoded (it is the next reference); only the display may skip pictures (newest each
  refresh).

## 8. Fallback and errors

Checked in `decode_slice_header` (`h264.c:3173`) and at SPS/PPS. GPU mode needs: profile <= High, chroma 4:2:0,
8-bit, frame_mbs_only, size <= allocated, one slice group, weighted_pred 0, constrained_intra_pred 0, slice type
P or I, nal_ref_idc != 0, one active reference = the previous picture, no list modification, no MMCO, no
long-term. Scaling matrices are fine (dequantization happens in the parse).

- Anything else: switch to the existing CPU FFmpeg path for the rest of the session, request an IDR
  (`LiRequestIdrFrame`, `video_xdk.cpp:176`) because the CPU path has no reference pixels; the last GPU picture
  stays on screen until it arrives.
- Decode error or missing slice: do not submit the picture, return `DR_NEED_IDR` (as today, `video_xdk.cpp:927`),
  drop P pictures until the next IDR, keep showing the last good picture.
- Job list overflow (coefficients beyond the slot): treated as an error (IDR request).

## 9. Targets per stage and how each is measured

| Stage | Target | Basis | Measured with |
|---|---|---|---|
| Parse + job, 4 workers | <= 8 ms avg, <= 12 ms worst | Fast Decode with MC+IDCT+intra on CPU 14-15 ms [measured]; entropy share unknown | QPC around the decode call, benchmark row on the clip + per-second log live |
| GPU IDCT | <= 0.6 ms | [estimate] | fence after each pass in the verify row |
| GPU inter | <= 1 ms P | MultiPlex 1080p P MC 1.0-1.8 ms [measured], 720p = 0.44x the macroblocks | same |
| GPU intra | <= 0.5 ms P, <= 3 ms IDR | 366 levels x 6-7 us [estimate] | same |
| GPU deblock | <= 3.5 ms | 248 steps x about 11 us floor; MultiPlex 1080p I 5.3 ms [measured] | same |
| GPU detile | <= 1 ms | MultiPlex 1080p 1.9 ms [measured] | same |
| GPU total | <= 7 ms P, <= 10 ms IDR | sum | speed row: 3 runs without waits |
| Render-thread command issue | <= 1 ms | 0.5-0.7 ms per 370 steps [measured] | QPC |
| Packet -> swap | <= 30 ms avg | host 3.5 + network 1.5 [measured] + parse 8 + GPU 7 + vblank wait 0-16.7 | existing latency log (`video_xdk.cpp:1040`) |
| Smoothness | 0 repeated or dropped frames in 60 s | - | HDMI capture, `tests\latency\cadrun.ps1` |


## 10. Bit-exact check (every milestone)

- Clip: `sun_dump.h264` -> MLC1 with `scripts/annexb_to_mlc1.py`, played by the benchmark (like rows "GPU deblock
  T4/T5").
- Reference: a second, normal FFmpeg context on the same packets, C loop filter (the VMX horizontal luma filter
  is not bit-exact, MultiPlex H3c [measured]).
- C model: a plain C version of passes 1-5 that reads only the job. It proves the job is complete before any
  shader exists, and gives the expected buffer of every stage.
- Verify row: per picture, the GPU runs pass by pass with a fence wait, the test reads each stage's output back
  (test only) and compares with the C model; the final planes are compared with the reference decoder. The log
  names the first wrong picture, stage, plane and macroblock. Pass = 0 wrong pixels on all 129 pictures, 10 runs.

## 11. Milestones (GPU path behind a setting, off by default until M5; the client works after each)

| # | What | Check |
|---|---|---|
| M0 | Measurements, no shaders: entropy-only parse time (skip `hl_decode_mb`, record-mode deblock); pixel-poison test; macroblock statistics; intra level count; free memory | numbers in the log, kill criteria below |
| M1 | Job emitter + C model | C model == FFmpeg on 129 pictures |
| M2 | GPU IDCT + inter + detile (intra blocks taken from the C model, test only) | per-stage 0 wrong pixels, times |
| M3 | GPU intra | full picture before deblocking 0 wrong pixels |
| M4 | Deblock in the chain | final planes == FFmpeg, 129 pictures x 10 runs |
| M5 | Live: pipeline, display from planes, fallback, IDR on errors | latency log, HDMI cadence 60 s, pulled cable / packet loss test |
| M6 | Tuning, then default on | targets of section 9 |

## 12. Risks and cheap early tests (kill criteria)

| Risk | Early test | Kill / change |
|---|---|---|
| Parse alone too slow | M0 entropy-only time, live 720p60 | > 12 ms avg with 4 workers: stop (no 60 fps) |
| Parse still reads pixels somewhere | M0 pixel-poison test | any difference: find and cut it before M1 |
| Intra levels too many | M0 level count on the 38 IDRs | IDR > 500 levels: IDR pictures may be slow (rare live); P pictures > 30 levels: rethink |
| GPU reads stale data between passes or pictures (export -> texture cache) | M2 chain over 129 pictures x 10 runs | mismatches: add `InvalidateGpuCache` per pass, re-measure |
| Shader with too many fetches hangs the console | every shader <= 30 fetches, generator checks it | recovery: `tests\latency\recover.ps1` (plug cycle + IR) |
| GPU time over budget | M2/M4 stage times | GPU total > 12 ms on P pictures after one tuning round: stop |
| Display tearing/garbage from shared planes | 3 plane sets; M5 HDMI capture | - |
| Sunshine settings change (other size, more refs) | header checks | fallback to CPU path |

Shaders and code are our own. Microsoft code or decompiled code never goes into git.
