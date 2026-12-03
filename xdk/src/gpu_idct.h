/* GPU IDCT pass of the own GPU decoder (docs/GPU_DECODER_PLAN.md, pass 1): FFmpeg's parse writes the coded blocks'
 * coefficients into lists (GpuCoefLists, h264.h), the GPU turns them into the residual buffer. Test only so far. */
#ifndef GPU_IDCT_H
#define GPU_IDCT_H
#include <stdint.h>
#include <stddef.h>

struct gpu_idct_stats {
    unsigned pictures, blocks4, blocks8, overflow;
    unsigned wrong_gpu;         /* blocks where the GPU residual differs from the C model */
    unsigned wrong_model;       /* blocks where the C model differs from FFmpeg's own IDCT (unclipped pixels) */
    unsigned clipped;           /* pixels FFmpeg's IDCT clipped (not comparable) */
    double ms, max_ms;          /* pass time with the fence wait */
};

/* Allocates for one picture size and makes FFmpeg (gpujob mode 8) fill the coefficient lists. */
bool gpu_idct_open(int width, int height);
void gpu_idct_close(void);
/* Before each decode call: empties the lists. */
void gpu_idct_begin(void);
/* After it: runs the pass (live); false on a list overflow. */
bool gpu_idct_run(void);
/* Early mode (live): each slice's blocks run when the slice is parsed (gpu_idct_slice, on the slice thread inside
 * gfx_begin/gfx_end); gpu_idct_run then runs only what is left. */
extern bool gpu_idct_early;
struct D3DDevice;
/* On the slice thread when its slice is parsed: closes the context's chunks and tags them for the slice; returns the
 * tag (0: none left, gpu_idct_run draws them). */
int gpu_idct_slice_close(int ctx);
/* Draws the chunks of a tag (inside gfx_begin/gfx_end). */
void gpu_idct_slice_draw(struct D3DDevice *d, int tag);
/* After it: runs the pass, compares (test), adds to *s; the first differences go into msg. */
void gpu_idct_check(struct gpu_idct_stats *s, char *msg, size_t max);

/* The residual buffer (GPU memory, float per pixel) for the passes after the IDCT; NULL when closed. */
const void *gpu_idct_residual(unsigned *bytes);

#endif
