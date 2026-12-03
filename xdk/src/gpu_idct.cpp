/* GPU IDCT pass (gpu_idct.h). Coefficient records and the residual live in one physical allocation: 4x4 records,
 * 8x8 records (read as vertices, 16-byte elements), then the residual (written through a 32-bit float stream).
 * Shaders: scripts/gen_decode_shaders.py. */
#include "xdk.h"
#include "gpu_idct.h"
#include <d3dx9shader.h>
#include <xgraphics.h>
#include <d3d9gpu.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#include "gpu_decode_shaders/dec_idct4.h"
#include "gpu_decode_shaders/dec_idct8.h"

/* Same layout and constants as GpuCoefLists in h264.h. */
#define GJ_CHUNK4 64
#define GJ_CHUNK8 16
#define GJ_CTX    32
struct CoefLists {
    int16_t *b4, *b8;
    int cap4, cap8;
    volatile long n4, n8;
    struct { long cur4, end4, cur8, end8, pad[28]; } ctx[GJ_CTX];
    uint8_t *own4, *own8;
    int nown4, nown8;
};

extern "C" {
extern CoefLists *ff_h264_gpujob_coefs;
void ff_h264_idct_add_8_c(uint8_t *dst, int16_t *block, int stride);
void ff_h264_idct8_add_8_c(uint8_t *dst, int16_t *block, int stride);
}

namespace {

int g_mbs;
DWORD g_size, g_off8, g_offRes, g_setBytes, g_fence[2];
int g_set;
BYTE *g_mem;
__declspec(align(128)) CoefLists g_lists;   /* each context's chunk state in its own cache line */
IDirect3DVertexBuffer9 g_vb[2];
IDirect3DVertexDeclaration9 *g_decl;
IDirect3DPixelShader9 *g_ps;
IDirect3DVertexShader9 *g_vs4, *g_vs8;
GPU_MEMEXPORT_STREAM_CONSTANT g_sc;
LARGE_INTEGER g_freq;

void Flush(const void *p, size_t n)
{
    const BYTE *b = (const BYTE *)((size_t)p & ~(size_t)127), *e = (const BYTE *)p + n;
    for (; b < e; b += 128) __dcbst(0, b);
    __sync();
}

void Invalidate(const void *p, size_t n)
{
    const BYTE *b = (const BYTE *)((size_t)p & ~(size_t)127), *e = (const BYTE *)p + n;
    for (; b < e; b += 128) __dcbf(0, b);
    __sync();
}

/* The pass on the current list set; wait: block until done (returns the time with the fence wait). */
double Run(int n4, int n8, bool wait)
{
    BYTE *lists = g_mem + g_set * g_setBytes;
    Flush(lists, (size_t)n4 * 48);
    Flush(lists + g_off8, (size_t)n8 * 144);
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    D3DDevice *d = gfx_begin();
    DWORD colorWrite;
    d->GetRenderState(D3DRS_COLORWRITEENABLE, &colorWrite);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    d->InvalidateGpuCache(lists, g_setBytes, 0);
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb[g_set], 0, 16);
    d->SetPixelShader(g_ps);
    float k01[4] = { 0, 1, 0, 0 };
    d->SetVertexShaderConstantF(0, g_sc.c, 1);
    d->SetVertexShaderConstantF(2, k01, 1);
    d->BeginExport(0, &g_vb[g_set], D3DBEGINEXPORT_VERTEXSHADER);
    if (n4) {
        float w[4] = { 0, 0, 0, 0 };
        d->SetVertexShaderConstantF(1, w, 1);
        d->SetVertexShader(g_vs4);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, n4);
    }
    if (n8) {
        float w[4] = { (float)(g_off8 / 16), 0, 0, 0 };
        d->SetVertexShaderConstantF(1, w, 1);
        d->SetVertexShader(g_vs8);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, n8);
    }
    d->EndExport(0, &g_vb[g_set], 0);
    d->SetStreamSource(0, NULL, 0, 0);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
    DWORD fence = d->InsertFence();
    gfx_end();
    g_fence[g_set] = fence;
    if (wait)
        D3DDevice_BlockOnFence(fence);
    QueryPerformanceCounter(&t1);
    return (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)g_freq.QuadPart;
}

/* FFmpeg's IDCT without the add: (idct + 32) >> 6, pass 1 stored in int16 as FFmpeg does. out[x * n + y]. */
void Model4(const int16_t *in, int *out)
{
    int16_t b[16];
    memcpy(b, in, sizeof(b));
    b[0] += 32;
    for (int i = 0; i < 4; i++) {
        int z0 = b[i] + b[i + 8], z1 = b[i] - b[i + 8], z2 = (b[i + 4] >> 1) - b[i + 12], z3 = b[i + 4] + (b[i + 12] >> 1);
        b[i] = (int16_t)(z0 + z3); b[i + 4] = (int16_t)(z1 + z2); b[i + 8] = (int16_t)(z1 - z2); b[i + 12] = (int16_t)(z0 - z3);
    }
    for (int i = 0; i < 4; i++) {
        const int16_t *r = b + 4 * i;
        int z0 = r[0] + r[2], z1 = r[0] - r[2], z2 = (r[1] >> 1) - r[3], z3 = r[1] + (r[3] >> 1);
        out[i * 4 + 0] = (z0 + z3) >> 6; out[i * 4 + 1] = (z1 + z2) >> 6;
        out[i * 4 + 2] = (z1 - z2) >> 6; out[i * 4 + 3] = (z0 - z3) >> 6;
    }
}

void Model8(const int16_t *in, int *out)
{
    int16_t b[64];
    memcpy(b, in, sizeof(b));
    b[0] += 32;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < 8; i++) {
            int s = pass ? 1 : 8, o = pass ? 8 * i : i;
#define B(k) b[o + (k) * s]
            int a0 = B(0) + B(4), a2 = B(0) - B(4), a4 = (B(2) >> 1) - B(6), a6 = (B(6) >> 1) + B(2);
            int b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
            int a1 = -B(3) + B(5) - B(7) - (B(7) >> 1), a3 = B(1) + B(7) - B(3) - (B(3) >> 1);
            int a5 = -B(1) + B(7) + B(5) + (B(5) >> 1), a7 = B(3) + B(5) + B(1) + (B(1) >> 1);
            int b1 = (a7 >> 2) + a1, b3 = a3 + (a5 >> 2), b5 = (a3 >> 2) - a5, b7 = a7 - (a1 >> 2);
            int r[8] = { b0 + b7, b2 + b5, b4 + b3, b6 + b1, b6 - b1, b4 - b3, b2 - b5, b0 - b7 };
            for (int k = 0; k < 8; k++) {
                if (pass)
                    out[i * 8 + k] = r[k] >> 6;      /* column x = i, row y = k */
                else
                    B(k) = (int16_t)r[k];
            }
#undef B
        }
}

/* FFmpeg's own C IDCT on a 128 block: compares the unclipped pixels with the model. out[x * n + y]. */
int CheckFfmpeg(const int16_t *in, const int *model, int n, unsigned *clipped)
{
    uint8_t px[64];
    int16_t c[64];
    memset(px, 128, sizeof(px));
    memcpy(c, in, n * n * sizeof(int16_t));
    if (n == 4) ff_h264_idct_add_8_c(px, c, 8);
    else ff_h264_idct8_add_8_c(px, c, 8);
    int bad = 0;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int v = px[y * 8 + x];
            if (v == 0 || v == 255) { ++*clipped; continue; }
            bad |= v - 128 != model[x * n + y];
        }
    return bad;
}

void Add(char *msg, size_t max, const char *fmt, ...)
{
    size_t used = strlen(msg);
    if (used + 1 >= max) return;
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(msg + used, max - used - 1, fmt, ap);
    va_end(ap);
    msg[max - 1] = 0;
}

void Release()
{
    ff_h264_gpujob_coefs = NULL;
    free(g_lists.own4); free(g_lists.own8);
    g_lists.own4 = g_lists.own8 = NULL;
    if (g_vs4) { g_vs4->Release(); g_vs4 = NULL; }
    if (g_vs8) { g_vs8->Release(); g_vs8 = NULL; }
    if (g_ps) { g_ps->Release(); g_ps = NULL; }
    if (g_decl) { g_decl->Release(); g_decl = NULL; }
    if (g_mem) { XPhysicalFree(g_mem); g_mem = NULL; }
}

}

bool gpu_idct_open(int width, int height)
{
    gpu_idct_close();
    QueryPerformanceFrequency(&g_freq);
    g_mbs = ((width + 15) / 16) * ((height + 15) / 16);
    if (g_mbs > 8160)
        return false;
    g_lists.cap4 = g_mbs * 24 + GJ_CTX * GJ_CHUNK4;     /* room for the unused rest of every context's last chunk */
    g_lists.cap8 = g_mbs * 4 + GJ_CTX * GJ_CHUNK8;
    g_lists.nown4 = g_lists.cap4 / GJ_CHUNK4;
    g_lists.nown8 = g_lists.cap8 / GJ_CHUNK8;
    g_lists.own4 = (uint8_t *)calloc(g_lists.nown4, 1);
    g_lists.own8 = (uint8_t *)calloc(g_lists.nown8, 1);
    g_off8 = (DWORD)g_lists.cap4 * 48;
    g_setBytes = (g_off8 + (DWORD)g_lists.cap8 * 144 + 4095) & ~4095u;
    g_offRes = 2 * g_setBytes;              /* two list sets: parse picture N+1 while the GPU reads N's */
    g_size = g_offRes + (DWORD)(g_mbs + 1) * 384 * 4;      /* + the spare macroblock of the chunk fill */
    g_set = 0;
    g_fence[0] = g_fence[1] = 0;
    g_mem = (BYTE *)XPhysicalAlloc(g_size, MAXULONG_PTR, 4096, PAGE_READWRITE);
    if (!g_mem)
        return false;
    memset(g_mem, 0, g_size);
    Flush(g_mem, g_size);
    g_lists.b4 = (int16_t *)g_mem;
    g_lists.b8 = (int16_t *)(g_mem + g_off8);
    g_lists.n4 = g_lists.n8 = 0;
    for (int k = 0; k < 2; k++) {
        XGSetVertexBufferHeader(g_setBytes, 0, 0, 0, &g_vb[k]);
        XGOffsetResourceAddress(&g_vb[k], g_mem + k * g_setBytes);
    }
    GPU_SET_MEMEXPORT_STREAM_CONSTANT(&g_sc, g_mem + g_offRes, (g_mbs + 1) * 384 - 1, SURFACESWAP_LOW_RED, GPUSURFACENUMBER_FLOAT,
                                      GPUCOLORFORMAT_32_FLOAT, GPUENDIAN128_8IN32);
    D3DVERTEXELEMENT9 el[4] = {
        { 0, 0, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 0, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        { 0, 8, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
        D3DDECL_END()
    };
    D3DDevice *d = gfx_begin();
    d->CreateVertexDeclaration(el, &g_decl);
    const char *src = "float4 main() : COLOR { return 0; }";
    ID3DXBuffer *code = NULL;
    if (SUCCEEDED(D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", "ps_3_0", 0, &code, NULL, NULL)) && code) {
        d->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &g_ps);
        code->Release();
    }
    bool ok = g_decl && g_ps;
    ok = SUCCEEDED(d->CreateVertexShader(g_vs_dec_idct4, &g_vs4)) && ok;
    ok = SUCCEEDED(d->CreateVertexShader(g_vs_dec_idct8, &g_vs8)) && ok;
    gfx_end();
    if (!ok) {
        Release();
        return false;
    }
    ff_h264_gpujob_coefs = &g_lists;
    return true;
}

void gpu_idct_close(void)
{
    if (g_mem) {
        D3DDevice *d = gfx_begin();
        d->SetVertexShader(NULL);       /* the device must not keep our shaders and buffers bound after Release */
        d->SetPixelShader(NULL);
        d->SetVertexDeclaration(NULL);
        for (int i = 0; i < 4; i++) { d->SetStreamSource(i, NULL, 0, 0); d->SetTexture(i, NULL); }
        DWORD fence = d->InsertFence();
        gfx_end();
        D3DDevice_BlockOnFence(fence);
    }
    Release();
}

const void *gpu_idct_residual(unsigned *bytes)
{
    *bytes = (unsigned)g_mbs * 384 * 4;
    return g_mem ? g_mem + g_offRes : NULL;
}

static volatile long g_tag;             /* the last slice tag of the picture (chunk owners above GJ_CTX) */

void gpu_idct_begin(void)
{
    if (g_mem) {
        g_set ^= 1;
        if (g_fence[g_set])
            D3DDevice_BlockOnFence(g_fence[g_set]);
        g_fence[g_set] = 0;
        g_lists.b4 = (int16_t *)(g_mem + g_set * g_setBytes);
        g_lists.b8 = (int16_t *)(g_mem + g_set * g_setBytes + g_off8);
    }
    g_lists.n4 = g_lists.n8 = 0;
    memset(g_lists.ctx, 0, sizeof(g_lists.ctx));
    g_tag = GJ_CTX;
    if (g_lists.own4) memset(g_lists.own4, 0, g_lists.nown4);
    if (g_lists.own8) memset(g_lists.own8, 0, g_lists.nown8);
}

/* The unused rest of a context's chunks: records for the spare macroblock (zero coefficients). */
static void FillCtx(int k)
{
    for (long a = g_lists.ctx[k].cur4; a < g_lists.ctx[k].end4 && a < g_lists.cap4; a++) {
        memset(g_lists.b4 + a * 24, 0, 48);
        g_lists.b4[a * 24] = (int16_t)g_mbs;
    }
    for (long a = g_lists.ctx[k].cur8; a < g_lists.ctx[k].end8 && a < g_lists.cap8; a++) {
        memset(g_lists.b8 + a * 72, 0, 144);
        g_lists.b8[a * 72] = (int16_t)g_mbs;
    }
    g_lists.ctx[k].cur4 = g_lists.ctx[k].end4;
    g_lists.ctx[k].cur8 = g_lists.ctx[k].end8;
}

static void FillChunks(void)
{
    for (int k = 0; k < GJ_CTX; k++)
        FillCtx(k);
}

bool gpu_idct_early;

/* Draws the chunks taken by context who - 1 (who 0: every chunk not drawn yet), inside gfx_begin/gfx_end. */
static void DrawOwned(D3DDevice *d, int who)
{
    BYTE *lists = g_mem + g_set * g_setBytes;
    int c4[1024], c8[1024], n4 = 0, n8 = 0;
    for (int c = 0; c < g_lists.nown4; c++) {
        int o = g_lists.own4[c];
        if (o && o != 255 && (!who || o == who) && n4 < 1024 && (c + 1) * GJ_CHUNK4 <= g_lists.cap4) {
            Flush(lists + c * GJ_CHUNK4 * 48, GJ_CHUNK4 * 48);
            g_lists.own4[c] = 255;
            c4[n4++] = c;
        }
    }
    for (int c = 0; c < g_lists.nown8; c++) {
        int o = g_lists.own8[c];
        if (o && o != 255 && (!who || o == who) && n8 < 1024 && (c + 1) * GJ_CHUNK8 <= g_lists.cap8) {
            Flush(lists + g_off8 + c * GJ_CHUNK8 * 144, GJ_CHUNK8 * 144);
            g_lists.own8[c] = 255;
            c8[n8++] = c;
        }
    }
    __sync();
    if (!n4 && !n8)
        return;
    DWORD colorWrite;
    d->GetRenderState(D3DRS_COLORWRITEENABLE, &colorWrite);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    d->InvalidateGpuCache(lists, g_setBytes, 0);
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb[g_set], 0, 16);
    d->SetPixelShader(g_ps);
    float k01[4] = { 0, 1, 0, 0 };
    d->SetVertexShaderConstantF(0, g_sc.c, 1);
    d->SetVertexShaderConstantF(2, k01, 1);
    d->BeginExport(0, &g_vb[g_set], D3DBEGINEXPORT_VERTEXSHADER);
    d->SetVertexShader(g_vs4);
    for (int i = 0; i < n4; i++) {
        float w[4] = { (float)(c4[i] * GJ_CHUNK4 * 3), 0, 0, 0 };
        d->SetVertexShaderConstantF(1, w, 1);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, GJ_CHUNK4);
    }
    d->SetVertexShader(g_vs8);
    for (int i = 0; i < n8; i++) {
        float w[4] = { (float)(g_off8 / 16 + c8[i] * GJ_CHUNK8 * 9), 0, 0, 0 };
        d->SetVertexShaderConstantF(1, w, 1);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, GJ_CHUNK8);
    }
    d->EndExport(0, &g_vb[g_set], 0);
    d->SetStreamSource(0, NULL, 0, 0);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
}


int gpu_idct_slice_close(int ctx)
{
    if (!g_mem || ctx < 0 || ctx >= GJ_CTX)
        return 0;
    FillCtx(ctx);
    long tag = InterlockedIncrement(&g_tag);
    if (tag > 254)
        return 0;
    for (int c = 0; c < g_lists.nown4; c++)
        if (g_lists.own4[c] == ctx + 1) g_lists.own4[c] = (uint8_t)tag;
    for (int c = 0; c < g_lists.nown8; c++)
        if (g_lists.own8[c] == ctx + 1) g_lists.own8[c] = (uint8_t)tag;
    return (int)tag;
}

void gpu_idct_slice_draw(D3DDevice *d, int tag)
{
    if (g_mem && tag)
        DrawOwned(d, tag);
}

bool gpu_idct_run(void)
{
    if (!g_mem)
        return false;
    FillChunks();
    int n4 = g_lists.n4, n8 = g_lists.n8;
    if (n4 > g_lists.cap4 || n8 > g_lists.cap8)
        return false;
    if (gpu_idct_early) {               /* the slices ran theirs: only what is left */
        D3DDevice *d = gfx_begin();
        DrawOwned(d, 0);
        g_fence[g_set] = d->InsertFence();
        gfx_end();
        return true;
    }
    Run(n4, n8, false);
    return true;
}

void gpu_idct_check(struct gpu_idct_stats *s, char *msg, size_t max)
{
    if (!g_mem)
        return;
    FillChunks();
    int n4 = g_lists.n4, n8 = g_lists.n8;
    if (n4 > g_lists.cap4 || n8 > g_lists.cap8) {
        s->overflow++;
        n4 = n4 > g_lists.cap4 ? g_lists.cap4 : n4;
        n8 = n8 > g_lists.cap8 ? g_lists.cap8 : n8;
    }
    /* test: poison the residual so a block the GPU skipped cannot pass */
    float *res = (float *)(g_mem + g_offRes);
    for (int i = 0; i < g_mbs * 384; i++) res[i] = -99999.0f;
    Flush(res, (size_t)g_mbs * 384 * 4);
    double ms = Run(n4, n8, true);
    Invalidate(res, (size_t)g_mbs * 384 * 4);
    s->pictures++;
    s->blocks4 += n4;
    s->blocks8 += n8;
    s->ms += ms;
    if (ms > s->max_ms) s->max_ms = ms;
    int model[64];
    for (int k = 0; k < n4 + n8; k++) {
        bool big = k >= n4;
        const int16_t *r = big ? g_lists.b8 + (k - n4) * 72 : g_lists.b4 + k * 24;
        int n = big ? 8 : 4, mb = r[0], blk = big ? r[1] * 4 : r[1];
        if (big) Model8(r + 8, model); else Model4(r + 8, model);
        if (CheckFfmpeg(r + 8, model, n, &s->clipped)) {
            if (!s->wrong_model++)
                Add(msg, max, "  idct: model differs from FFmpeg, picture %u mb %d block %d (%dx%d)\n", s->pictures, mb, r[1], n, n);
        }
        const float *g = res + mb * 384 + blk * 16;
        int bad = -1;
        for (int x = 0; x < n && bad < 0; x++)
            for (int y = 0; y < n && bad < 0; y++) {
                /* 8x8: 4x4 block (x / 4) + 2 * (y / 4) of the four, column-major inside */
                float v = n == 4 ? g[x * 4 + y] : g[((y >> 2) * 2 + (x >> 2)) * 16 + (x & 3) * 4 + (y & 3)];
                if (v != (float)model[x * n + y]) bad = x * n + y;
            }
        if (bad >= 0 && !s->wrong_gpu++) {
            Add(msg, max, "  idct: GPU differs, picture %u mb %d block %d (%dx%d) at x %d y %d: model", s->pictures, mb, r[1], n, n,
                bad / n, bad % n);
            for (int i = 0; i < n * n && i < 16; i++) Add(msg, max, " %d", model[i]);
            Add(msg, max, " | gpu");
            for (int i = 0; i < 16; i++) Add(msg, max, " %g", n == 4 ? g[i] : g[i]);
            Add(msg, max, " | coef");
            for (int i = 0; i < 16; i++) Add(msg, max, " %d", r[8 + i]);
            Add(msg, max, "\n");
        }
    }
}
