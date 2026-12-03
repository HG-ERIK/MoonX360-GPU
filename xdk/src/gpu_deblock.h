/* H.264 deblocking on the GPU for the FFmpeg path (gpu_deblock.cpp). FFmpeg decodes the slices in parallel with
 * its loop filter only recording the edges; gpu_deblock_frame() then filters the picture on the GPU, bit-exact,
 * and writes it back into FFmpeg's planes before the next picture uses it as a reference. */
#ifndef GPU_DEBLOCK_H
#define GPU_DEBLOCK_H
#include <stdint.h>

struct gpu_deblock_times {
    double jobs_ms, copy_in_ms, gpu_ms, copy_out_ms;
    int steps, luma_jobs, chroma_jobs;
    double stage_ms[4];             /* test bit 1: edges, tile, steps, detile on the GPU (fence wait after each) */
    int mc_jobs;                    /* GPU motion compensation: luma 4x4 jobs */
    int mc_wrong, mc_first;         /* test bit 2: tile bytes the MC wrote differently from FFmpeg; first macroblock */
    double mc_ms;                   /* test bit 2: MC and intra passes with the fence wait */
    double in_ms, recjobs_ms;       /* test bit 1: intra pass; CPU time building the MC and intra job lists */
    double mcjobs_ms;               /* of that, the MC job list */
    int in_jobs, in_levels, in_bad; /* GPU intra: jobs, levels (export steps), unsupported macroblocks */
};

/* Test only: 1 = time each GPU stage (fence wait after each), 2 = check the GPU motion compensation, 4 = wait
 * for the GPU after each picture (total time). */
extern int gpu_deblock_test;

/* Allocates for one picture size (up to 1920x1088) and makes FFmpeg record instead of filter. */
/* gpu_edges: FFmpeg neither filters nor records (skip_loop_filter); it fills a GpuJobMb per macroblock
 * (ff_h264_gpujob_mode 8) and the GPU computes the edges from them. */
bool gpu_deblock_open(int width, int height, bool gpu_edges = false);
/* Test only: the GPU edge pass vs the recorded edge tables; returns the macroblocks that differ. */
int gpu_deblock_check_edges(char *msg, size_t max, double *gpu_ms);
/* FFmpeg filters on the CPU again. */
void gpu_deblock_close(void);
/* Deblocks the picture FFmpeg decoded last, in place, once. Takes the device with gfx_begin(). False when no
 * new picture was decoded since the last call. */
bool gpu_deblock_frame(struct gpu_deblock_times *t);
/* Hash of the recorded edges (test only). */
uint32_t gpu_deblock_hash(void);
int gpu_deblock_mb_hashes(uint32_t *out, int max);
size_t gpu_deblock_copy_tables(void *dst, size_t max);
/* GPU motion compensation and intra prediction in the gpu_edges mode (test so far): mem = the GPU IDCT's residual (gpu_idct.h), whose
 * pass must have run for the picture before gpu_deblock_frame; NULL = off. Call after gpu_deblock_open. */
void gpu_deblock_set_residual(const void *mem, unsigned bytes);
/* Full GPU decoding: FFmpeg only parses (gpujob mode 2 | 8); no pixels are copied in or out, MC and intra build
 * every macroblock (needs the residual set). */
void gpu_deblock_set_full(bool full);
/* Early mode (full decoding): each slice's IDCT and MC run on the GPU when the slice is parsed (the slice hook);
 * gpu_deblock_frame then runs the edges, the intra blocks and the deblocking. */
void gpu_deblock_set_early(bool early);
/* Early mode: waits until the feeder thread has sent every parsed slice to the GPU (call before gpu_idct_begin and
 * gpu_idct_run). */
void gpu_deblock_sync(void);
/* The planes of the last finished picture in GPU memory (linear; also the next picture's reference) and LIN_L8
 * texture headers over them (D3DTexture *). False when closed. */
bool gpu_deblock_planes(uint8_t *planes[3], int pitch[3], void *tex[3]);
/* Test: drops the CPU's cached lines of the planes before the CPU reads them. */
void gpu_deblock_invalidate_planes(void);
/* Full GPU decoding: before each picture's parse, switch to the other set of CPU-written inputs (waits only if
 * the GPU still reads it). gpu_deblock_wait: until the last picture's GPU work is done (before CPU reads). */
void gpu_deblock_begin_picture(void);
/* Takes back the last picture (bad: not shown, not a reference); the one before is shown again. */
void gpu_deblock_drop_last(void);
void gpu_deblock_wait(void);
/* Forgets what was recorded (after a decode error). */
void gpu_deblock_discard(void);

#endif
