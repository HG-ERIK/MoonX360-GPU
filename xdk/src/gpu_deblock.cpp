/* H.264 deblocking on the GPU (vertex shaders with memexport), from the MultiPlex project's own-decoder work
 * (docs/own-decoder-design.md there): the picture is copied into macroblock tiles stored wave by wave, every
 * wave of macroblocks (x + y) is filtered in a vertical-edge step and a horizontal-edge step, and the tiles are
 * copied back. Only macroblocks with a filtered edge get a job. Bit-exact with FFmpeg's C loop filter. */
#include "xdk.h"
#include "gpu_deblock.h"
#include "gpu_idct.h"
#include <d3dx9shader.h>
#include <xgraphics.h>
#include <d3d9gpu.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>

#include "gpu_deblock_shaders/db_luma_v.h"
#include "gpu_deblock_shaders/db_luma_h.h"
#include "gpu_deblock_shaders/db_luma_vs.h"
#include "gpu_deblock_shaders/db_luma_hs.h"
#include "gpu_deblock_shaders/db_chroma_v.h"
#include "gpu_deblock_shaders/db_chroma_h.h"
#include "gpu_deblock_shaders/gd_tile_luma.h"
#include "gpu_deblock_shaders/gd_detile_luma.h"
#include "gpu_deblock_shaders/gd_tile_chroma.h"
#include "gpu_deblock_shaders/gd_detile_chroma.h"
#include "gpu_deblock_shaders/db_edges_v.h"
#include "gpu_deblock_shaders/db_edges_h.h"
#include "gpu_deblock_shaders/db_luma_vr.h"
#include "gpu_deblock_shaders/db_luma_hm.h"
#include "gpu_deblock_shaders/db_chroma_vr.h"
#include "gpu_deblock_shaders/db_chroma_hm.h"
#include "gpu_decode_shaders/dec_mc_luma0.h"
#include "gpu_decode_shaders/dec_mc_luma1.h"
#include "gpu_decode_shaders/dec_mc_luma2.h"
#include "gpu_decode_shaders/dec_mc_luma3.h"
#include "gpu_decode_shaders/dec_mc_luma4.h"
#include "gpu_decode_shaders/dec_mc_luma5.h"
#include "gpu_decode_shaders/dec_mc_chroma.h"
#include "gpu_decode_shaders/dec_i16_m0.h"
#include "gpu_decode_shaders/dec_i16_m1.h"
#include "gpu_decode_shaders/dec_i16_m2.h"
#include "gpu_decode_shaders/dec_i16_m3.h"
#include "gpu_decode_shaders/dec_i16_m4.h"
#include "gpu_decode_shaders/dec_i16_m5.h"
#include "gpu_decode_shaders/dec_i16_m6.h"
#include "gpu_decode_shaders/dec_i8_m0.h"
#include "gpu_decode_shaders/dec_i8_m1.h"
#include "gpu_decode_shaders/dec_i8_m2.h"
#include "gpu_decode_shaders/dec_i8_m3.h"
#include "gpu_decode_shaders/dec_i8_m4.h"
#include "gpu_decode_shaders/dec_i8_m5.h"
#include "gpu_decode_shaders/dec_i8_m6.h"
#include "gpu_decode_shaders/dec_i8_m7.h"
#include "gpu_decode_shaders/dec_i8_m8.h"
#include "gpu_decode_shaders/dec_i8_m9.h"
#include "gpu_decode_shaders/dec_i8_m10.h"
#include "gpu_decode_shaders/dec_i8_m11.h"
#include "gpu_decode_shaders/dec_i4_m0.h"
#include "gpu_decode_shaders/dec_i4_m1.h"
#include "gpu_decode_shaders/dec_i4_m2.h"
#include "gpu_decode_shaders/dec_i4_m3.h"
#include "gpu_decode_shaders/dec_i4_m4.h"
#include "gpu_decode_shaders/dec_i4_m5.h"
#include "gpu_decode_shaders/dec_i4_m6.h"
#include "gpu_decode_shaders/dec_i4_m7.h"
#include "gpu_decode_shaders/dec_i4_m8.h"
#include "gpu_decode_shaders/dec_i4_m9.h"
#include "gpu_decode_shaders/dec_i4_m10.h"
#include "gpu_decode_shaders/dec_i4_m11.h"
#include "gpu_decode_shaders/dec_c8_m0.h"
#include "gpu_decode_shaders/dec_c8_m1.h"
#include "gpu_decode_shaders/dec_c8_m2.h"
#include "gpu_decode_shaders/dec_c8_m3.h"
#include "gpu_decode_shaders/dec_c8_m4.h"
#include "gpu_decode_shaders/dec_c8_m5.h"
#include "gpu_decode_shaders/dec_c8_m6.h"

extern "C" {
extern void *ff_h264_gpujob_mbs;    /* GpuJobMb (h264.h), 80 bytes per macroblock */
void ff_h264_gpujob_tables(float out[104][4]);
extern void (*ff_h264_deblock_hook)(int kind, const uint8_t *pix, int alpha, int beta, const int8_t *tc);
extern uint8_t *ff_h264_deblock_plane[3];
extern int ff_h264_deblock_linesize[2];
extern int ff_h264_deblock_frames;
extern BOOL D3D__NoExtraVerticesInEndExport;
extern void (*ff_h264_gpujob_slice_hook)(int ctx, int first_mb, int mbs);
}

namespace {

/* Luma: alpha, beta, tc per edge (tc: 0 = off, tc0 + 1, 255 = strong). Chroma: a = alpha of edge 0, 1, beta of
 * edge 0, 1; b = tc per lane of edge 0, t = of edge 1 (0 = off, 255 = strong). */
struct Job { BYTE a[4], b[4], t[4], x, y, part, pad; };

const int ROWS = 68;                /* the shaders' tile layout: macroblock (x, y) is tile (x + y) * 68 + y */
int g_mbw, g_mbh, g_mbs, g_w, g_h, g_steps, g_stepJobs;
int g_lumaBase, g_cplane, g_chromaBase, g_ljob, g_cjob, g_plane, g_pitchY, g_pitchC, g_planeU, g_planeV;
int g_planeC, g_planeIn, g_planeInU, g_planeInV;   /* planes: out set (detile, next picture's reference), in set (copy in) */
DWORD g_size;
BYTE *g_mem;
Job *g_lj, *g_cj;                   /* [direction][macroblock][part], filled by the hook */
BYTE *g_touched;                    /* [macroblock]: the hook wrote a job of it */
int *g_count;                       /* [3][steps]: luma, chroma, luma with a strong edge 0 */
IDirect3DVertexBuffer9 g_vb;
IDirect3DVertexDeclaration9 *g_decl;
IDirect3DPixelShader9 *g_ps;
IDirect3DVertexShader9 *g_vs[16];
/* GPU edges: the edge pass reads FFmpeg's GpuJobMb records (g_rec) and writes every step's jobs in fixed slots
 * (macroblock row * 4 + part): luma (normal and strong in one list), chroma. The step shaders (db_*m) take a
 * job's position from its slot, so the pixel fetches do not wait for the job fetch. */
bool g_gpuEdges;
/* GPU motion compensation (gpu_deblock_set_residual): P blocks are predicted from the out planes of the previous
 * picture (L8 textures), the residual of the GPU IDCT added, and written into the tiles over the copied-in pixels. */
int g_mcl, g_mcc;                   /* job lists: luma 4x4 (16 bytes, by fraction class), chroma quadrants (32 bytes) */
int g_mcCount[7], g_mcFirst[7];
const void *g_resMem;
bool g_full;                        /* parse-only FFmpeg: no copy in or out, the GPU builds every macroblock */
DWORD g_resBytes;
IDirect3DVertexBuffer9 g_resVb;
IDirect3DVertexDeclaration9 *g_mcDecl;
IDirect3DVertexShader9 *g_mcVs[7];
/* Three output plane sets (detile target, read by the next picture's MC and by the display): picture N is written
 * to set g_cur, the previous one (g_last) is its reference, and the display may still show the one before. */
int g_set[3], g_setSize, g_cur, g_last = -1, g_prev = -1;
IDirect3DTexture9 g_setTex[3][3];
IDirect3DTexture9 *g_ref;
BYTE *g_snap;                       /* test bit 2: tiles after the copy in (= FFmpeg's unfiltered picture) */
/* GPU intra prediction: every intra block gets a level (1 + the highest level of the intra blocks it reads in its
 * slice; inter blocks are 0) and level k runs as one export step. Shaders: 0-6 I16x16 4x4 blocks by mode, 7-18
 * I8x8 blocks by mode, 19-25 chroma 8x8 blocks by mode, 26-37 I4x4 4x4 blocks by mode (FFmpeg's mode numbers). */
const int IN_SHADERS = 38;
int g_inj;                          /* job list (16 bytes per job, sorted by level and shader) */
int *g_cell;                        /* levels: luma 4x4 cells [mbh * 4][mbw * 4], then chroma per macroblock */
int *g_inCount;                     /* [level][shader] */
int g_inLevels, g_inMax;
int g_inNeed[120 + 68];             /* per deblock wave w: the last intra level in macroblocks with x + y <= w + 2 */
struct InJob { int key; short j[4]; } *g_inTmp;
short g_mbLevel[120 * 68];           /* per macroblock: its last intra level (0: inter) */
IDirect3DVertexDeclaration9 *g_inDecl;
IDirect3DVertexShader9 *g_inVs[IN_SHADERS];
}
int gpu_deblock_test;
namespace {
int g_rec;
/* CPU-written GPU inputs (records, MC and intra job lists: g_rec .. g_plane) exist twice: picture N+1 is parsed
 * into one set while the GPU still reads picture N's from the other (gpu_deblock_begin_picture). */
int g_rec0, g_mcl0, g_mcc0, g_inj0, g_recOff[2], g_bufSet;
DWORD g_setFence[2];
float g_tables[104][4];
GPU_MEMEXPORT_STREAM_CONSTANT g_sc;
LARGE_INTEGER g_freq;
int g_done;                         /* ff_h264_deblock_frames already deblocked */

double Ms(LARGE_INTEGER a, LARGE_INTEGER b) { return (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)g_freq.QuadPart; }
LARGE_INTEGER Now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t; }

void FlushLines(const void *p, size_t n)        /* CPU writes -> memory, before the GPU reads (then __sync) */
{
    const BYTE *b = (const BYTE *)((size_t)p & ~(size_t)127), *e = (const BYTE *)p + n;
    for (; b < e; b += 128) __dcbst(0, b);
}

void Flush(const void *p, size_t n)
{
    FlushLines(p, n);
    __sync();
}

void Invalidate(const void *p, size_t n)        /* drop CPU cache lines before reading what the GPU wrote */
{
    const BYTE *b = (const BYTE *)((size_t)p & ~(size_t)127), *e = (const BYTE *)p + n;
    for (; b < e; b += 128) __dcbf(0, b);
    __sync();
}

void Hook(int kind, const uint8_t *pix, int alpha, int beta, const int8_t *tc)
{
    if (kind < 0) {                             /* forget a macroblock (recorded again) */
        int ls = ff_h264_deblock_linesize[0], off = (int)(pix - ff_h264_deblock_plane[0]), y = off / ls, x = off - y * ls;
        int mb = (y >> 4) * g_mbw + (x >> 4);
        for (int d = 0; d < 2; d++) {
            memset(&g_lj[(d * g_mbs + mb) * 4], 0, 4 * sizeof(Job));
            memset(&g_cj[(d * g_mbs + mb) * 4], 0, 4 * sizeof(Job));
        }
        return;
    }
    if (kind < 2) {
        int ls = ff_h264_deblock_linesize[0], off = (int)(pix - ff_h264_deblock_plane[0]), y = off / ls, x = off - y * ls;
        int ed = ((kind ? y : x) & 15) >> 2;
        g_touched[(y >> 4) * g_mbw + (x >> 4)] = 1;
        Job *j = &g_lj[(kind * g_mbs + (y >> 4) * g_mbw + (x >> 4)) * 4];
        for (int p = 0; p < 4; p++) {
            j[p].a[ed] = (BYTE)alpha;
            j[p].b[ed] = (BYTE)beta;
            j[p].t[ed] = tc ? (BYTE)(tc[p] + 1) : 255;
        }
        return;
    }
    int ls = ff_h264_deblock_linesize[1], plane = 1, off = (int)(pix - ff_h264_deblock_plane[1]);
    if (off < 0 || off >= ls * g_mbh * 8) {
        plane = 2;
        off = (int)(pix - ff_h264_deblock_plane[2]);
    }
    int y = off / ls, x = off - y * ls, dir = kind - 2, ed = ((dir ? y : x) & 7) >> 2;
    g_touched[(y >> 3) * g_mbw + (x >> 3)] = 1;
    Job *j = &g_cj[(dir * g_mbs + (y >> 3) * g_mbw + (x >> 3)) * 4 + (plane - 1) * 2];
    for (int sub = 0; sub < 2; sub++) {
        j[sub].a[ed] = (BYTE)alpha;
        j[sub].a[2 + ed] = (BYTE)beta;
        BYTE *t = ed ? j[sub].t : j[sub].b;
        for (int lane = 0; lane < 4; lane++) {
            int v = tc ? tc[2 * sub + lane / 2] : 255;
            t[lane] = (BYTE)(v > 0 ? v : 0);
        }
    }
}

/* Recorded edges -> jobs in each step's slots (and the hook's tables cleared for the next picture). */
void BuildJobs(int *lumaJobs, int *chromaJobs)
{
    memset(g_count, 0, 3 * g_steps * sizeof(int));
    *lumaJobs = *chromaJobs = 0;
    for (int c = 0; c < 2; c++) {
        Job *table = c ? g_cj : g_lj;
        BYTE *dst = g_mem + (c ? g_cjob : g_ljob) * 4;
        for (int dir = 0; dir < 2; dir++)
            for (int mb = 0; mb < g_mbs; mb++) {
                if (!g_touched[mb])
                    continue;
                Job *j = &table[(dir * g_mbs + mb) * 4];
                int mx = mb % g_mbw, my = mb / g_mbw, step = (mx + my) * 2 + dir;
                for (int p = 0; p < 4; p++, j++) {
                    DWORD active = c ? (*(DWORD *)j->b | *(DWORD *)j->t) : *(DWORD *)j->t;
                    if (!active)
                        continue;
                    j->x = (BYTE)mx;
                    j->y = (BYTE)my;
                    j->part = (BYTE)p;
                    int slot = !c && j->t[0] == 255 ? g_stepJobs - ++g_count[2 * g_steps + step] : g_count[c * g_steps + step]++;
                    memcpy(dst + (step * g_stepJobs + slot) * 16, j, sizeof(Job));
                    memset(j, 0, sizeof(Job));
                    ++*(c ? chromaJobs : lumaJobs);
                }
            }
        for (int s = 0; s < g_steps; s++) {
            BYTE *range = dst + s * g_stepJobs * 16;
            FlushLines(range, g_count[c * g_steps + s] * 16);
            if (!c && g_count[2 * g_steps + s])
                FlushLines(range + (g_stepJobs - g_count[2 * g_steps + s]) * 16, g_count[2 * g_steps + s] * 16);
        }
    }
    __sync();
    memset(g_touched, 0, g_mbs);
}

void CopyIn(uint8_t *const planes[3], const int linesize[3])
{
    for (int y = 0; y < g_h; y++)
        memcpy(g_mem + (g_planeIn + y * g_pitchY) * 4, planes[0] + y * linesize[0], g_w);
    for (int y = 0; y < g_h / 2; y++) {
        memcpy(g_mem + (g_planeInU + y * g_pitchC) * 4, planes[1] + y * linesize[1], g_w / 2);
        memcpy(g_mem + (g_planeInV + y * g_pitchC) * 4, planes[2] + y * linesize[2], g_w / 2);
    }
    Flush(g_mem + g_planeIn * 4, (g_planeInV + g_planeC - g_planeIn) * 4);
}

void CopyOut(uint8_t *const planes[3], const int linesize[3])
{
    Invalidate(g_mem + g_plane * 4, (g_planeV + g_planeC - g_plane) * 4);
    for (int y = 0; y < g_h; y++)
        memcpy(planes[0] + y * linesize[0], g_mem + (g_plane + y * g_pitchY) * 4, g_w);
    for (int y = 0; y < g_h / 2; y++) {
        memcpy(planes[1] + y * linesize[1], g_mem + (g_planeU + y * g_pitchC) * 4, g_w / 2);
        memcpy(planes[2] + y * linesize[2], g_mem + (g_planeV + y * g_pitchC) * 4, g_w / 2);
    }
}

void Constants(D3DDevice *d, float w0, float w1, float w2, float w3, float pitch)
{
    float w[4] = { w0, w1, w2, w3 }, r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)g_cplane, pitch };
    d->SetVertexShaderConstantF(1, w, 1);
    d->SetVertexShaderConstantF(3, r, 1);
}

/* Draws the copy of macroblock rows y0..y0+rows-1 (inside an export). */
void CopyRows(D3DDevice *d, bool toTiles, int y0, int rows)
{
    float first = (float)(y0 * g_mbw * 4);
    Constants(d, first, (float)(toTiles ? g_planeIn : g_plane), (float)g_lumaBase, 0, (float)g_pitchY);
    d->SetVertexShader(g_vs[toTiles ? 6 : 7]);
    d->DrawPrimitive(D3DPT_POINTLIST, 0, rows * g_mbw * 4);
    Constants(d, first, (float)(toTiles ? g_planeInU : g_planeU), (float)g_chromaBase, (float)g_planeC, (float)g_pitchC);
    d->SetVertexShader(g_vs[toTiles ? 8 : 9]);
    d->DrawPrimitive(D3DPT_POINTLIST, 0, rows * g_mbw * 4);
}

void Copy(D3DDevice *d, bool toTiles, int y0 = 0)
{
    d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
    CopyRows(d, toTiles, y0, g_mbh - y0);
    d->EndExport(0, &g_vb, 0);
}

/* Edge pass: both directions' jobs from the records. */
void EdgeDraws(D3DDevice *d)
{
    float w[4] = { (float)g_rec, (float)g_ljob, 0, (float)g_cjob };
    float r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)(g_stepJobs * 4), (float)(g_mbw + 1) };
    d->SetVertexShaderConstantF(1, w, 1);
    d->SetVertexShaderConstantF(3, r, 1);
    d->SetVertexShaderConstantF(16, &g_tables[0][0], 104);
    for (int dir = 0; dir < 2; dir++) {
        d->SetVertexShader(g_vs[10 + dir]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, g_mbs * 2);
    }
}

void Edges(D3DDevice *d)
{
    d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
    EdgeDraws(d);
    d->EndExport(0, &g_vb, 0);
}

/* Steps over the fixed slots of the edge pass: every step, only the rows of its wave. */
void IntraLevel(D3DDevice *d, int L, int *first);

/* intra: also runs the intra levels (Intra() not called): level L shares an export with a deblock step once every
 * wave that needs it (g_inNeed) is later; level L's blocks are then on diagonals the step neither reads nor writes. */
int StepsFixed(D3DDevice *d, bool intra)
{
    int level = 1, ifirst = 0, levels = intra ? g_inLevels : 0, alone = 0;
    for (int s = 0; s < g_steps; s++) {
        int w = s >> 1, y0 = w - g_mbw + 1 > 0 ? w - g_mbw + 1 : 0, y1 = w < g_mbh - 1 ? w : g_mbh - 1, n = (y1 - y0 + 1) * 4;
        int first = s * g_stepJobs + y0 * 4;
        for (; level <= levels && level <= g_inNeed[w]; level++) {     /* levels this wave waits for */
            d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
            IntraLevel(d, level, &ifirst);
            d->EndExport(0, &g_vb, 0);
            alone++;
        }
        d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
        float wave[4] = { (float)w, 0, 0, 0 };
        d->SetVertexShaderConstantF(4, wave, 1);
        /* chroma first: the GPU overlaps the shorter chroma draw with the luma draw better in this order */
        float cc[4] = { (float)(g_cjob / 4 + first), (float)y0, (float)g_chromaBase, (float)g_cplane };
        d->SetVertexShaderConstantF(1, cc, 1);
        d->SetVertexShader(g_vs[14 + (s & 1)]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, s & 1 ? n : n * 4);
        float cl[4] = { (float)(g_ljob / 4 + first), (float)y0, (float)g_lumaBase, 0 };
        d->SetVertexShaderConstantF(1, cl, 1);
        d->SetVertexShader(g_vs[12 + (s & 1)]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, s & 1 ? n : n * 4);    /* V: one item per pixel row (db_*_vr) */
        int row = w - g_mbw - 1;            /* macroblock (x, y) is final after wave x + y + 1: copy out finished rows */
        if (!(s & 1) && row >= 0)
            CopyRows(d, false, row, 1);
        if (level <= levels)
            IntraLevel(d, level++, &ifirst);
        d->EndExport(0, &g_vb, 0);
    }
    return g_steps + alone;                 /* exports */
}

void BeginPasses(D3DDevice *d, DWORD *colorWrite)
{
    float k01[4] = { 0, 1, 0, 0 };
    d->GetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    d->InvalidateGpuCache(g_mem, g_size, 0);
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_vb, 0, 4);
    d->SetStreamSource(2, &g_vb, 0, 4);
    d->SetPixelShader(g_ps);
    d->SetVertexShaderConstantF(0, g_sc.c, 1);
    d->SetVertexShaderConstantF(2, k01, 1);
    D3D__NoExtraVerticesInEndExport = TRUE;
}

void EndPasses(D3DDevice *d, DWORD colorWrite)
{
    D3D__NoExtraVerticesInEndExport = FALSE;
    d->SetStreamSource(0, NULL, 0, 0);
    d->SetStreamSource(1, NULL, 0, 0);
    d->SetStreamSource(2, NULL, 0, 0);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
}

/* Same layout as GpuJobMb (h264.h). */
struct Rec { BYTE intra, t8, qp, qpc[2], filter, alpha_off, beta_off; WORD nnz, slice, coded[2]; short mv[16][2]; };

int McClass(const short *mv)
{
    int fx = mv[0] & 3, fy = mv[1] & 3;
    return !fx && !fy ? 0 : !fy ? 1 : !fx ? 2 : fx == 2 ? 3 : fy == 2 ? 4 : 5;
}

/* MC jobs from FFmpeg's records: one per 8x8 quadrant of an inter macroblock (one vector: no sub-8x8 partitions),
 * sorted by fraction class. Returns the job count; *bad counts quadrants with more than one vector. */
int McJobsRange(int first, int n, int base, int *cnt, int *fst, int *bad);

int McJobs(int *bad)
{
    return McJobsRange(0, g_mbs, 0, g_mcCount, g_mcFirst, bad);
}

/* The jobs of macroblocks first .. first + n - 1, at job base of the list; cnt / fst: per class count and first
 * job (from base), [6] all. */
int McJobsRange(int first, int n, int base, int *cnt, int *fst, int *bad)
{
    /* counters and write pointers stay in registers (an array of them costs a load-hit-store per job) */
    const Rec *rec = (const Rec *)(g_mem + g_rec * 4);
    static BYTE cls[8160 * 4];
    unsigned __int64 lo = 0, hi = 0;        /* job count per class, 16 bits each: classes 0-3, 4-5 */
    for (int mb = first; mb < first + n; mb++) {
        if (!(mb & 1)) __dcbt(256, &rec[mb]);
        if (rec[mb].intra)
            continue;
        for (int q = 0; q < 4; q++) {
            int c = McClass(rec[mb].mv[(q >> 1) * 8 + (q & 1) * 2]);
            cls[mb * 4 + q] = (BYTE)c;
            if (c < 4) lo += 1ull << (c * 16); else hi += 1ull << ((c - 4) * 16);
        }
    }
    int total = 0;
    for (int c = 0; c < 6; c++) {
        cnt[c] = (int)(((c < 4 ? lo : hi) >> ((c & 3) * 16)) & 0xFFFF);
        fst[c] = total;
        total += cnt[c];
    }
    cnt[6] = total;
    fst[6] = 0;
    short *L = (short *)(g_mem + g_mcl * 4) + base * 4;
    short *w0 = L + fst[0] * 4, *w1 = L + fst[1] * 4, *w2 = L + fst[2] * 4,
          *w3 = L + fst[3] * 4, *w4 = L + fst[4] * 4, *w5 = L + fst[5] * 4;
    int nbad = 0;
    for (int mb = first, mx = first % g_mbw, my = first / g_mbw; mb < first + n;
         mb++, mx = mx + 1 == g_mbw ? (my++, 0) : mx + 1) {
        const Rec *r = &rec[mb];
        if (r->intra)
            continue;
        int c0 = r->coded[0], c1 = r->coded[1];
        for (int q = 0; q < 4; q++) {
            int b = (q >> 1) * 8 + (q & 1) * 2;
            const short *mv = r->mv[b];
            int v = *(const int *)mv;
            nbad += *(const int *)r->mv[b + 1] != v || *(const int *)r->mv[b + 4] != v || *(const int *)r->mv[b + 5] != v;
            short *j;
            switch (cls[mb * 4 + q]) {
            case 0: j = w0; w0 += 4; break;
            case 1: j = w1; w1 += 4; break;
            case 2: j = w2; w2 += 4; break;
            case 3: j = w3; w3 += 4; break;
            case 4: j = w4; w4 += 4; break;
            default: j = w5; w5 += 4; break;
            }
            j[0] = (short)((mx * 16 + (q & 1) * 8) * 4 + mv[0]);
            j[1] = (short)((my * 16 + (q >> 1) * 8) * 4 + mv[1]);
            j[2] = (short)mb;
            j[3] = (short)(q + 4 * ((c0 >> (4 * q)) & 15) + 64 * ((c1 >> q) & 1) + 128 * ((c1 >> (4 + q)) & 1));
        }
    }
    *bad += nbad;
    FlushLines(L, total * 8);
    __sync();
    return total * 4;
}

/* edges: the edge pass shares the export (it reads only the records and writes only the edge jobs). */
void Mc(D3DDevice *d, bool edges = false, int base = 0, const int *cnt = g_mcCount, const int *fst = g_mcFirst)
{
    d->InvalidateGpuCache((void *)g_resMem, g_resBytes, 0);
    d->SetVertexDeclaration(g_mcDecl);
    d->SetStreamSource(0, &g_vb, 0, 8);
    d->SetStreamSource(1, &g_resVb, 0, 16);
    DWORD s = D3DVERTEXTEXTURESAMPLER0;
    d->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
    if (edges) {
        d->SetVertexDeclaration(g_decl);
        d->SetStreamSource(0, &g_vb, 0, 16);
        d->SetStreamSource(1, &g_vb, 0, 4);
        EdgeDraws(d);
        d->SetVertexDeclaration(g_mcDecl);
        d->SetStreamSource(0, &g_vb, 0, 8);
        d->SetStreamSource(1, &g_resVb, 0, 16);
    }
    float r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)(g_w - 1), (float)(g_h - 1) };
    float dm[4] = { 1.0f / (float)g_w, 1.0f / (float)g_h, 0, 0 };
    d->SetVertexShaderConstantF(3, r, 1);
    d->SetVertexShaderConstantF(4, dm, 1);
    d->SetTexture(s, &g_ref[0]);
    for (int c = 0; c < 6; c++) {
        if (!cnt[c])
            continue;
        float w[4] = { (float)(g_mcl / 2 + base + fst[c]), 0, (float)g_lumaBase, 0 };
        d->SetVertexShaderConstantF(1, w, 1);
        d->SetVertexShader(g_mcVs[c]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, cnt[c] * 4);
    }
    if (cnt[6]) {
        float rc[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)(g_w / 2 - 1), (float)(g_h / 2 - 1) };
        d->SetVertexShaderConstantF(3, rc, 1);
        d->SetVertexShader(g_mcVs[6]);
        for (int p = 0; p < 2; p++) {
            float w[4] = { (float)(g_mcl / 2 + base), 0, (float)(g_chromaBase + p * g_cplane), 0 };
            float dc[4] = { 2.0f / (float)g_w, 2.0f / (float)g_h, (float)p, 0 };
            d->SetVertexShaderConstantF(1, w, 1);
            d->SetVertexShaderConstantF(4, dc, 1);
            d->SetTexture(s, &g_ref[1 + p]);
            d->DrawPrimitive(D3DPT_POINTLIST, 0, cnt[6]);
        }
    }
    d->EndExport(0, &g_vb, 0);
    d->SetTexture(s, NULL);
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_vb, 0, 4);
}

/* Intra job lists from FFmpeg's records. Returns the jobs; *bad counts unsupported macroblocks (I4x4, PCM, modes). */
/* Intra jobs of macroblocks first .. first + mbs - 1 into g_inTmp from first * 18 (unsorted), each macroblock's
 * last level into g_mbLevel. Neighbours before first are in other slices. Returns the jobs; *maxLevel: the last. */
int IntraRange(int first, int mbs, int *bad, int *maxLevel)
{
    const Rec *rec = (const Rec *)(g_mem + g_rec * 4);
    int w4 = g_mbw * 4, n = first * 18, maxL = 0, nbad = 0;
    int *cell = g_cell, *cl = g_cell + w4 * g_mbh * 4;
    for (int mb = first, mx = first % g_mbw, my = first / g_mbw; mb < first + mbs;
         mb++, mx = mx + 1 == g_mbw ? (my++, 0) : mx + 1) {
        const Rec *r = &rec[mb];
        int cx0 = mx * 4, cy0 = my * 4;
        for (int i = 0; i < 16; i++)            /* inter and unsupported macroblocks: level 0 */
            cell[(cy0 + (i >> 2)) * w4 + cx0 + (i & 3)] = 0;
        cl[mb] = 0;
        g_mbLevel[mb] = 0;
        if (!r->intra)
            continue;
        int n0 = n;
        const BYTE *q = (const BYTE *)r->mv;
        int sl = r->slice;
        int tl = q[8] << 8 | q[9], tr = q[10] << 8 | q[11];
#define CELL(cx, cy) ((cx) < 0 || (cy) < 0 || (cx) >= w4 || ((cy) >> 2) * g_mbw + ((cx) >> 2) < first || \
                      rec[((cy) >> 2) * g_mbw + ((cx) >> 2)].slice != sl ? 0 : cell[(cy) * w4 + (cx)])
#define DEP(cx, cy) do { int v_ = CELL(cx, cy); if (v_ > L) L = v_; } while (0)
        if (q[0] == 1 && q[1] <= 6) {
            int L = 0;
            for (int i = -1; i < 4; i++) DEP(cx0 - 1, cy0 + i);
            for (int i = 0; i < 4; i++) DEP(cx0 + i, cy0 - 1);
            L++;
            for (int i = 0; i < 16; i++) cell[(cy0 + (i >> 2)) * w4 + cx0 + (i & 3)] = L;
            for (int b = 0; b < 16; b++, n++) {
                g_inTmp[n].key = L * IN_SHADERS + q[1];
                short j[4] = { (short)mb, (short)(b + 32 * ((r->coded[0] >> b) & 1)), 0, 0 };
                memcpy(g_inTmp[n].j, j, sizeof(j));
            }
            if (L > maxL) maxL = L;
        } else if (q[0] == 2 && q[3] <= 11 && q[4] <= 11 && q[5] <= 11 && q[6] <= 11) {
            for (int b = 0; b < 4; b++, n++) {
                int cx = cx0 + (b & 1) * 2, cy = cy0 + (b >> 1) * 2, htl = (tl << (4 * b)) & 0x8000, htr = (tr << (4 * b)) & 0x4000;
                int L = 0;
                for (int i = -1; i < 2; i++) DEP(cx - 1, cy + i);
                for (int i = 0; i < (htr ? 4 : 2); i++) DEP(cx + i, cy - 1);
                L++;
                for (int i = 0; i < 4; i++) cell[(cy + (i >> 1)) * w4 + cx + (i & 1)] = L;
                g_inTmp[n].key = L * IN_SHADERS + 7 + q[3 + b];
                short j[4] = { (short)mb, (short)b, (short)((r->coded[0] >> (4 * b)) & 15), (short)((htl ? 1 : 0) + (htr ? 2 : 0)) };
                memcpy(g_inTmp[n].j, j, sizeof(j));
                if (L > maxL) maxL = L;
            }
        } else if (q[0] == 3) {
            int ok = 1;
            for (int b = 0; b < 16; b++) ok &= q[12 + b] <= 11;
            if (!ok) {
                ++nbad;
                continue;
            }
            for (int b = 0; b < 16; b++, n++) {    /* FFmpeg's order: each block's neighbours come first */
                int cx = cx0 + (b & 1) + 2 * ((b >> 2) & 1), cy = cy0 + ((b >> 1) & 1) + 2 * (b >> 3);
                int htr = (tr << b) & 0x8000, L = 0;
                for (int i = -1; i < 1; i++) DEP(cx - 1, cy + i);
                for (int i = 0; i < (htr ? 2 : 1); i++) DEP(cx + i, cy - 1);
                cell[cy * w4 + cx] = ++L;
                g_inTmp[n].key = L * IN_SHADERS + 26 + q[12 + b];
                short j[4] = { (short)mb, (short)(b + 32 * ((r->coded[0] >> b) & 1)), 0, (short)(htr ? 1 : 0) };
                memcpy(g_inTmp[n].j, j, sizeof(j));
                if (L > maxL) maxL = L;
            }
        } else {
            ++nbad;
            continue;
        }
#undef DEP
#undef CELL
        if (q[2] > 6) {
            ++nbad;
            continue;
        }
        int L = 0, nb[3] = { mx ? mb - 1 : -1, my ? mb - g_mbw : -1, mx && my ? mb - g_mbw - 1 : -1 };
        for (int k = 0; k < 3; k++)
            if (nb[k] >= first && rec[nb[k]].slice == sl && cl[nb[k]] > L) L = cl[nb[k]];
        cl[mb] = ++L;
        if (L > maxL) maxL = L;
        for (int p = 0; p < 2; p++, n++) {
            g_inTmp[n].key = L * IN_SHADERS + 19 + q[2];
            short j[4] = { (short)mb, (short)p, (short)((r->coded[1] >> (4 * p)) & 15), 0 };
            memcpy(g_inTmp[n].j, j, sizeof(j));
        }
        for (int i = n0; i < n; i++)            /* the macroblock's last level */
            if (g_inTmp[i].key / IN_SHADERS > g_mbLevel[mb]) g_mbLevel[mb] = (short)(g_inTmp[i].key / IN_SHADERS);
    }
    *bad += nbad;
    *maxLevel = maxL;
    return n - first * 18;
}

/* Sorts the ranges' jobs (ranges[i]: first macroblock, macroblocks, jobs; by first) by level and shader into the
 * job list; each deblock wave's need from the macroblocks' levels. */
int IntraSort(const int (*ranges)[3], int count, int maxL)
{
    int waves = g_mbw + g_mbh - 1;
    memset(g_inNeed, 0, sizeof(g_inNeed));
    for (int mb = 0, mx = 0, my = 0; mb < g_mbs; mb++, mx = mx + 1 == g_mbw ? (my++, 0) : mx + 1)
        if (g_mbLevel[mb] > g_inNeed[mx + my]) g_inNeed[mx + my] = g_mbLevel[mb];
    for (int w = 0, m = 0; w < waves; w++) {    /* wave w modifies diagonals w - 1 and w, which intra blocks up to
                                                   diagonal w + 2 read unfiltered: they must be done before it */
        for (int k = w ? w + 2 : 0; k <= w + 2 && k < waves; k++) if (g_inNeed[k] > m) m = g_inNeed[k];
        g_inNeed[w] = m;
    }
    int keys = (maxL + 1) * IN_SHADERS, n = 0;
    memset(g_inCount, 0, keys * sizeof(int));
    for (int r = 0; r < count; r++)
        for (int i = ranges[r][0] * 18; i < ranges[r][0] * 18 + ranges[r][2]; i++)
            g_inCount[g_inTmp[i].key]++;
    static int *at;
    static int atSize;
    if (atSize < keys) { free(at); at = (int *)malloc(keys * sizeof(int)); atSize = at ? keys : 0; }
    if (!at)
        return 0;
    for (int k = 0, sum = 0; k < keys; k++) { at[k] = sum; sum += g_inCount[k]; }
    short *dst = (short *)(g_mem + g_inj * 4);
    for (int r = 0; r < count; r++)
        for (int i = ranges[r][0] * 18; i < ranges[r][0] * 18 + ranges[r][2]; i++, n++)
            memcpy(dst + at[g_inTmp[i].key]++ * 8, g_inTmp[i].j, 8);
    FlushLines(dst, n * 16);
    __sync();
    g_inLevels = maxL;
    return n;
}

int IntraJobs(int *bad)
{
    int maxL, r[1][3] = { { 0, g_mbs, 0 } };
    r[0][2] = IntraRange(0, g_mbs, bad, &maxL);
    return IntraSort(r, 1, maxL);
}

/* Draws intra level L (inside an export); *first: its first job. Leaves the deblock passes' state set. */
void IntraLevel(D3DDevice *d, int L, int *first)
{
    d->SetVertexDeclaration(g_inDecl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_resVb, 0, 16);
    d->SetStreamSource(2, &g_vb, 0, 4);
    float r[4] = { (float)g_mbw, 1.0f / (float)g_mbw, (float)g_cplane, 0 };
    d->SetVertexShaderConstantF(3, r, 1);
    const int *c = g_inCount + L * IN_SHADERS;
    for (int k = 0; k < IN_SHADERS; k++) {
        if (!c[k])
            continue;
        float w[4] = { (float)(g_inj / 4 + *first), 0, (float)g_lumaBase, (float)g_chromaBase };
        d->SetVertexShaderConstantF(1, w, 1);
        d->SetVertexShader(g_inVs[k]);
        d->DrawPrimitive(D3DPT_POINTLIST, 0, c[k]);
        *first += c[k];
    }
    d->SetVertexDeclaration(g_decl);
    d->SetStreamSource(0, &g_vb, 0, 16);
    d->SetStreamSource(1, &g_vb, 0, 4);
    d->SetStreamSource(2, &g_vb, 0, 4);
}

void Intra(D3DDevice *d)
{
    int first = 0;
    for (int L = 1; L <= g_inLevels; L++) {
        d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
        IntraLevel(d, L, &first);
        d->EndExport(0, &g_vb, 0);
    }
}

/* Test: waits for the GPU (exports complete) and drops the CPU's cached tiles. */
void WaitTiles(D3DDevice *d)
{
    DWORD fence = d->InsertFence();
    D3DDevice_BlockOnFence(fence);
    Invalidate(g_mem, g_cjob * 4);
}

int Steps(D3DDevice *d)
{
    int steps = 0;
    for (int s = 0; s < g_steps; s++) {
        int nl = g_count[s], nc = g_count[g_steps + s], ns = g_count[2 * g_steps + s];
        if (!nl && !nc && !ns)
            continue;
        d->BeginExport(0, &g_vb, D3DBEGINEXPORT_VERTEXSHADER);
        if (nl) {
            float c[4] = { (float)(g_ljob / 4 + s * g_stepJobs), 0, (float)g_lumaBase, 0 };
            d->SetVertexShaderConstantF(1, c, 1);
            d->SetVertexShader(g_vs[s & 1]);
            d->DrawPrimitive(D3DPT_POINTLIST, 0, nl);
        }
        if (ns) {
            float c[4] = { (float)(g_ljob / 4 + (s + 1) * g_stepJobs - ns), 0, (float)g_lumaBase, 0 };
            d->SetVertexShaderConstantF(1, c, 1);
            d->SetVertexShader(g_vs[4 + (s & 1)]);
            d->DrawPrimitive(D3DPT_POINTLIST, 0, ns);
        }
        if (nc) {
            float c[4] = { (float)(g_cjob / 4 + s * g_stepJobs), 0, (float)g_chromaBase, (float)g_cplane };
            d->SetVertexShaderConstantF(1, c, 1);
            d->SetVertexShader(g_vs[2 + (s & 1)]);
            d->DrawPrimitive(D3DPT_POINTLIST, 0, nc);
        }
        d->EndExport(0, &g_vb, 0);
        ++steps;
    }
    return steps;
}

void Release()
{
    for (int i = 0; i < 16; i++)
        if (g_vs[i]) { g_vs[i]->Release(); g_vs[i] = NULL; }
    for (int i = 0; i < 7; i++)
        if (g_mcVs[i]) { g_mcVs[i]->Release(); g_mcVs[i] = NULL; }
    if (g_mcDecl) { g_mcDecl->Release(); g_mcDecl = NULL; }
    for (int i = 0; i < IN_SHADERS; i++)
        if (g_inVs[i]) { g_inVs[i]->Release(); g_inVs[i] = NULL; }
    if (g_inDecl) { g_inDecl->Release(); g_inDecl = NULL; }
    free(g_cell); free(g_inCount); free(g_inTmp);
    g_cell = g_inCount = NULL;
    g_inTmp = NULL;
    free(g_snap);
    g_snap = NULL;
    g_resMem = NULL;
    g_full = false;
    ff_h264_gpujob_mbs = NULL;
    if (g_ps) { g_ps->Release(); g_ps = NULL; }
    if (g_decl) { g_decl->Release(); g_decl = NULL; }
    if (g_mem) { XPhysicalFree(g_mem); g_mem = NULL; }
    free(g_lj); free(g_cj); free(g_count); free(g_touched);
    g_lj = g_cj = NULL;
    g_touched = NULL;
    g_count = NULL;
}

}

/* Test bit 1: waits for the GPU and returns the ms since *t (then *t = now). */
static double Stage(D3DDevice *d, LARGE_INTEGER *t)
{
    if (!(gpu_deblock_test & 1))
        return 0;
    DWORD fence = d->InsertFence();
    D3DDevice_BlockOnFence(fence);
    LARGE_INTEGER n = Now();
    double ms = Ms(*t, n);
    *t = n;
    return ms;
}

/* Copies the recorded edge tables (test only): per direction, macroblock, part a 16-byte job; luma then chroma. */
size_t gpu_deblock_copy_tables(void *dst, size_t max)
{
    size_t n = 2 * (size_t)g_mbs * 4 * sizeof(Job);
    if (!g_mem || 2 * n > max)
        return 0;
    memcpy(dst, g_lj, n);
    memcpy((BYTE *)dst + n, g_cj, n);
    return 2 * n;
}

/* Hashes of the recorded edges, per macroblock and per picture (test only). */
/* A job with the alpha/beta of edges that filter no lane cleared: FFmpeg sometimes reports such edges, the shaders
 * skip them either way. */
static Job Normalized(const Job &in, bool chroma)
{
    Job j = in;
    for (int e = 0; e < (chroma ? 2 : 4); e++) {
        const BYTE *t = chroma ? (e ? j.t : j.b) : &j.t[e];
        int on = 0;
        for (int k = 0; k < (chroma ? 4 : 1); k++) on |= t[k];
        if (!on) {
            if (chroma) j.a[e] = j.a[2 + e] = 0;
            else j.a[e] = j.b[e] = 0;
        }
    }
    return j;
}

static uint32_t MbHash(int mb)
{
    uint32_t x = 2166136261u;
    for (int d = 0; d < 2; d++)
        for (int p = 0; p < 4; p++) {
            Job l = Normalized(g_lj[(d * g_mbs + mb) * 4 + p], false), c = Normalized(g_cj[(d * g_mbs + mb) * 4 + p], true);
            const BYTE *lb = (const BYTE *)&l, *cb = (const BYTE *)&c;
            for (size_t i = 0; i < sizeof(Job); i++)
                x = ((x ^ lb[i]) * 16777619u ^ cb[i]) * 16777619u;
        }
    return x;
}

int gpu_deblock_mb_hashes(uint32_t *out, int max)
{
    if (!g_mem || g_mbs > max)
        return 0;
    for (int mb = 0; mb < g_mbs; mb++)
        out[mb] = MbHash(mb);
    return g_mbs;
}

uint32_t gpu_deblock_hash(void)
{
    uint32_t x = 2166136261u;
    if (!g_mem)
        return 0;
    for (int mb = 0; mb < g_mbs; mb++)
        x = (x ^ MbHash(mb)) * 16777619u;
    return x;
}

static double RunEdges()
{
    Flush(g_mem + g_rec * 4, g_mbs * 80);
    LARGE_INTEGER t0 = Now();
    D3DDevice *d = gfx_begin();
    DWORD colorWrite;
    BeginPasses(d, &colorWrite);
    D3D__NoExtraVerticesInEndExport = FALSE;      /* the CPU reads the result: the export must be complete at the fence */
    Edges(d);
    EndPasses(d, colorWrite);
    DWORD fence = d->InsertFence();
    gfx_end();
    D3DDevice_BlockOnFence(fence);
    double ms = Ms(t0, Now());
    Invalidate(g_mem + g_ljob * 4, (size_t)(g_rec - g_ljob) * 4);
    return ms;
}

static void Add(char *msg, size_t max, size_t *used, const char *fmt, ...)
{
    va_list ap;
    if (*used >= max) return;
    va_start(ap, fmt);
    int n = _vsnprintf(msg + *used, max - *used, fmt, ap);
    va_end(ap);
    *used = n < 0 || (size_t)n >= max - *used ? max : *used + n;
}

static int CompareEdges(char *msg, size_t max, size_t *used)
{
    int wrong = 0;
    for (int mb = 0; mb < g_mbs; mb++) {
        int mx = mb % g_mbw, my = mb / g_mbw, bad = 0;
        for (int k = 0; k < 16; k++) {                  /* luma / chroma, direction, part */
            int c = k >> 3, dir = (k >> 2) & 1, p = k & 3;
            const Job *slot = (const Job *)(g_mem + (c ? g_cjob : g_ljob) * 4) + ((mx + my) * 2 + dir) * g_stepJobs + my * 4 + p;
            Job want = Normalized((c ? g_cj : g_lj)[(dir * g_mbs + mb) * 4 + p], c != 0);
            if (!memcmp(slot, &want, 12) && slot->x == mx && slot->y == my && slot->part == p)
                continue;
            if (!bad++ && wrong < 3 && msg) {
                Add(msg, max, used, "  mb %d,%d %s dir %d part %d: model", mx, my, c ? "chroma" : "luma", dir, p);
                for (int i = 0; i < 12; i++) Add(msg, max, used, " %02x", ((const BYTE *)&want)[i]);
                Add(msg, max, used, " | gpu");
                for (int i = 0; i < 16; i++) Add(msg, max, used, " %02x", ((const BYTE *)slot)[i]);
                Add(msg, max, used, "\n");
                if (!wrong)                             /* the first one: its record and its neighbours' */
                    for (int r = 0; r < 3; r++) {
                        int m = r == 0 ? mb : r == 1 ? (mx ? mb - 1 : mb) : (my ? mb - g_mbw : mb);
                        Add(msg, max, used, "  record %s:", r == 0 ? "mb" : r == 1 ? "left" : "top");
                        for (int i = 0; i < 80; i++) Add(msg, max, used, "%s%02x", i % 4 ? "" : " ", g_mem[g_rec * 4 + m * 80 + i]);
                        Add(msg, max, used, "\n");
                    }
            }
        }
        wrong += bad != 0;
    }
    return wrong;
}

static uint32_t RecordHash()
{
    uint32_t x = 2166136261u;
    const BYTE *r = g_mem + g_rec * 4;
    for (int i = 0; i < g_mbs * 80; i++) x = (x ^ r[i]) * 16777619u;
    return x;
}

/* Test only: runs the edge pass on the jobs FFmpeg filled and compares its slots with the recorded edge tables
 * (12 bytes of each job, normalized, plus its position). Returns the macroblocks that differ; the first ones are
 * described in msg. On a difference the pass runs a second time on the same records. */
int gpu_deblock_check_edges(char *msg, size_t max, double *gpu_ms)
{
    if (!g_mem)
        return -1;
    size_t used = 0;
    msg[0] = 0;
    uint32_t h0 = RecordHash();
    *gpu_ms = RunEdges();
    int wrong = CompareEdges(msg, max, &used);
    if (wrong) {
        uint32_t h1 = RecordHash();
        Invalidate(g_mem + g_rec * 4, g_mbs * 80);    /* test: write back and drop the records' cache lines */
        RunEdges();
        int again = CompareEdges(NULL, 0, &used);
        Add(msg, max, &used, "  second pass after dcbf of the records: %d macroblocks differ; records %s during the check\n",
            again, h0 == h1 ? "unchanged" : "CHANGED");
    }
    return wrong;
}

void gpu_deblock_set_residual(const void *mem, unsigned bytes)
{
    g_resMem = mem;
    g_resBytes = bytes;
    if (mem) {
        XGSetVertexBufferHeader(bytes, 0, 0, 0, &g_resVb);
        XGOffsetResourceAddress(&g_resVb, (void *)mem);
        if (!g_snap && g_mem)
            g_snap = (BYTE *)malloc(g_cjob * 4);
    }
}

void gpu_deblock_set_full(bool full)
{
    g_full = full;
}

bool gpu_deblock_planes(uint8_t *planes[3], int pitch[3], void *tex[3])
{
    if (!g_mem)
        return false;
    if (g_last < 0)
        return false;
    int y = g_set[g_last], at[3] = { y, y + (g_planeU - g_plane), y + (g_planeV - g_plane) };
    for (int k = 0; k < 3; k++) {
        planes[k] = g_mem + at[k] * 4;
        pitch[k] = (k ? g_pitchC : g_pitchY) * 4;
        tex[k] = &g_setTex[g_last][k];
    }
    return true;
}

static bool g_early;
void gpu_deblock_slice(int ctx, int first, int mbs);
static int g_ranges[256][3], g_rangeMax[256];  /* the slices' intra jobs: first macroblock, macroblocks, jobs */
static volatile long g_nRanges;
static volatile long g_sliceBad;

/* This picture's planes and its reference. */
static void SelectPlanes(void)
{
    int du = g_planeU - g_plane;
    g_plane = g_set[g_cur];
    g_planeU = g_plane + du;
    g_planeV = g_planeU + g_planeC;
    g_ref = g_setTex[g_last < 0 ? g_cur : g_last];
}

static bool Sliced(void)
{
    return g_early && g_full && g_resMem && g_gpuEdges && !(gpu_deblock_test & 3);
}

/* The feeder thread (hardware thread 0, idle while the decoder thread waits for the slices): sends each parsed
 * slice's IDCT and MC to the GPU and builds its intra jobs, so the slice threads go on parsing. */
static struct { int tag, first, mbs; } g_feedQ[256];
static volatile long g_feedIn, g_feedOut, g_feedQuit;
static HANDLE g_feedSem, g_feedDone, g_feedThread;
static CRITICAL_SECTION g_feedLock;
static void FeedSlice(int tag, int first, int mbs);

static DWORD WINAPI Feeder(void *)
{
    for (;;) {
        WaitForSingleObject(g_feedSem, INFINITE);
        if (g_feedQuit)
            return 0;
        long k = g_feedOut & 255;
        FeedSlice(g_feedQ[k].tag, g_feedQ[k].first, g_feedQ[k].mbs);
        InterlockedIncrement(&g_feedOut);
        SetEvent(g_feedDone);
    }
}

void gpu_deblock_sync(void)
{
    while (g_feedThread && g_feedOut != g_feedIn)
        WaitForSingleObject(g_feedDone, 2);
}

void gpu_deblock_set_early(bool early)
{
    gpu_deblock_sync();
    ff_h264_gpujob_slice_hook = NULL;
    if (g_feedThread) {
        g_feedQuit = 1;
        ReleaseSemaphore(g_feedSem, 1, NULL);
        WaitForSingleObject(g_feedThread, INFINITE);
        CloseHandle(g_feedThread); CloseHandle(g_feedSem); CloseHandle(g_feedDone);
        g_feedThread = NULL;
    }
    g_early = early;
    gpu_idct_early = early;
    if (!early)
        return;
    static bool lockInit;
    if (!lockInit) { InitializeCriticalSection(&g_feedLock); lockInit = true; }
    g_feedIn = g_feedOut = g_feedQuit = 0;
    g_feedSem = CreateSemaphore(NULL, 0, 256, NULL);
    g_feedDone = CreateEvent(NULL, FALSE, FALSE, NULL);
    g_feedThread = CreateThread(NULL, 64 * 1024, Feeder, NULL, CREATE_SUSPENDED, NULL);
    if (g_feedThread) {
        XSetThreadProcessor(g_feedThread, 0);
        ResumeThread(g_feedThread);
    }
    ff_h264_gpujob_slice_hook = gpu_deblock_slice;
}

/* A slice is parsed (slice thread): its chunks are closed here, the rest goes to the feeder. */
void gpu_deblock_slice(int ctx, int first, int mbs)
{
    if (!g_mem || !Sliced() || mbs <= 0 || first < 0 || first + mbs > g_mbs)
        return;
    int tag = gpu_idct_slice_close(ctx);
    if (!g_feedThread || g_feedIn - g_feedOut >= 255) {
        FeedSlice(tag, first, mbs);
        return;
    }
    EnterCriticalSection(&g_feedLock);  /* several slice threads */
    long k = g_feedIn & 255;
    g_feedQ[k].tag = tag;
    g_feedQ[k].first = first;
    g_feedQ[k].mbs = mbs;
    InterlockedIncrement(&g_feedIn);
    LeaveCriticalSection(&g_feedLock);
    ReleaseSemaphore(g_feedSem, 1, NULL);
}

static void FeedSlice(int tag, int first, int mbs)
{
    FlushLines(g_mem + g_rec * 4 + first * 80, mbs * 80);
    int cnt[7], fst[7], bad = 0;
    McJobsRange(first, mbs, first * 4, cnt, fst, &bad);     /* flushes and syncs */
    if (bad)
        InterlockedExchangeAdd(&g_sliceBad, bad);
    D3DDevice *d = gfx_begin();
    gpu_idct_slice_draw(d, tag);
    DWORD colorWrite;
    BeginPasses(d, &colorWrite);
    Mc(d, false, first * 4, cnt, fst);
    d->InsertFence();                   /* hands the commands to the GPU now */
    EndPasses(d, colorWrite);
    gfx_end();
    int maxL, ibad = 0, jobs = IntraRange(first, mbs, &ibad, &maxL);    /* while the GPU runs the MC */
    if (ibad)
        InterlockedExchangeAdd(&g_sliceBad, ibad);
    long k = InterlockedIncrement(&g_nRanges) - 1;
    if (k < 256) {
        g_ranges[k][0] = first;
        g_ranges[k][1] = mbs;
        g_ranges[k][2] = jobs;
        g_rangeMax[k] = maxL;
    }
}

/* The slices' intra jobs sorted (they cover the picture), or the whole picture's. */
static int IntraSliced(int *bad)
{
    int count = (int)g_nRanges, mbs = 0, maxL = 0;
    if (count > 256)
        return IntraJobs(bad);
    for (int i = 1; i < count; i++)                 /* by first macroblock */
        for (int j = i; j > 0 && g_ranges[j - 1][0] > g_ranges[j][0]; j--) {
            int t[3] = { g_ranges[j][0], g_ranges[j][1], g_ranges[j][2] }, m = g_rangeMax[j];
            memcpy(g_ranges[j], g_ranges[j - 1], sizeof(t)); g_rangeMax[j] = g_rangeMax[j - 1];
            memcpy(g_ranges[j - 1], t, sizeof(t)); g_rangeMax[j - 1] = m;
        }
    for (int i = 0; i < count; i++) {
        if (g_ranges[i][0] != mbs)                  /* a gap or an overlap: not every slice reached the hook */
            return IntraJobs(bad);
        mbs += g_ranges[i][1];
        if (g_rangeMax[i] > maxL) maxL = g_rangeMax[i];
    }
    if (mbs != g_mbs)
        return IntraJobs(bad);
    return IntraSort(g_ranges, count, maxL);
}

void gpu_deblock_begin_picture(void)
{
    if (!g_mem)
        return;
    g_sliceBad = 0;
    g_nRanges = 0;
    SelectPlanes();
    g_bufSet ^= 1;
    if (g_setFence[g_bufSet])
        D3DDevice_BlockOnFence(g_setFence[g_bufSet]);  /* the GPU is done with this set's previous picture */
    g_setFence[g_bufSet] = 0;
    int d = g_recOff[g_bufSet];
    g_rec = g_rec0 + d;
    g_mcl = g_mcl0 + d;
    g_mcc = g_mcc0 + d;
    g_inj = g_inj0 + d;
    ff_h264_gpujob_mbs = g_mem + g_rec * 4;
}

void gpu_deblock_wait(void)
{
    if (g_mem && g_setFence[g_bufSet])
        D3DDevice_BlockOnFence(g_setFence[g_bufSet]);
}

void gpu_deblock_invalidate_planes(void)
{
    if (g_mem && g_last >= 0)
        Invalidate(g_mem + g_set[g_last] * 4, g_setSize * 4);
}

bool gpu_deblock_open(int width, int height, bool gpu_edges)
{
    gpu_deblock_close();
    QueryPerformanceFrequency(&g_freq);
    g_mbw = (width + 15) / 16;
    g_mbh = (height + 15) / 16;
    if (g_mbw > 120 || g_mbh > ROWS || g_mbh < 4)     /* 4 rows: room for the scratch macroblock */
        return false;
    g_gpuEdges = gpu_edges;
    g_mbs = g_mbw * g_mbh;
    g_w = g_mbw * 16;
    g_h = g_mbh * 16;
    int waves = g_mbw + g_mbh - 1, tiles = (waves + 1) * ROWS + 2, tile0 = ROWS + 1;
    g_steps = waves * 2;
    g_stepJobs = g_mbh * 4;
    /* Elements of 4 bytes: luma tiles, U and V tiles, luma jobs, chroma jobs, Y U V planes. One spare tile and
     * wave in front: the filters read (and write back unchanged) left of column 0 and above row 0. */
    g_lumaBase = tile0 * 64;
    g_cplane = tiles * 16;
    g_chromaBase = tiles * 64 + tile0 * 16;
    g_ljob = tiles * 64 + 2 * g_cplane;
    g_cjob = g_ljob + g_steps * g_stepJobs * 4;
    g_rec = g_cjob + g_steps * g_stepJobs * 4;
    /* Planes start on 4 KB with a 256-byte chroma pitch: they are also read as linear textures. */
    g_mcl = (g_rec + g_mbs * 20 + 7) & ~7;
    g_mcc = g_mcl + g_mbs * 16 * 4;
    g_pitchY = g_w / 4;
    g_pitchC = ((g_w / 2 + 255) & ~255) / 4;
    g_planeC = (g_pitchC * g_h / 2 + 1023) & ~1023;
    g_inj = g_mcc + g_mbs * 4 * 8;
    g_plane = (g_inj + g_mbs * 18 * 4 + 1023) & ~1023;
    g_planeU = g_plane + ((g_pitchY * g_h + 1023) & ~1023);
    g_planeV = g_planeU + g_planeC;
    g_setSize = g_planeV + g_planeC - g_plane;
    for (int k = 0; k < 3; k++)
        g_set[k] = g_plane + k * g_setSize;
    g_cur = 0;
    g_last = -1;
    g_planeIn = g_plane + 3 * g_setSize;
    g_planeInU = g_planeIn + (g_planeU - g_plane);
    g_planeInV = g_planeInU + g_planeC;
    g_rec0 = g_rec; g_mcl0 = g_mcl; g_mcc0 = g_mcc; g_inj0 = g_inj;
    int extra = ((g_planeInV + g_planeC + 1023) & ~1023) + (g_rec & 1023);   /* same alignment as set 0 */
    g_recOff[0] = 0;
    g_recOff[1] = extra - g_rec;
    g_bufSet = 0;
    g_setFence[0] = g_setFence[1] = 0;
    g_size = (DWORD)(extra + g_plane - g_rec) * 4 + 4096;
    g_mem = (BYTE *)XPhysicalAlloc(g_size, MAXULONG_PTR, 4096, PAGE_READWRITE);
    g_lj = (Job *)calloc(2 * g_mbs * 4, sizeof(Job));
    g_cj = (Job *)calloc(2 * g_mbs * 4, sizeof(Job));
    g_count = (int *)calloc(3 * g_steps, sizeof(int));
    g_touched = (BYTE *)calloc(g_mbs, 1);
    g_cell = (int *)malloc((g_mbs * 16 + g_mbs) * sizeof(int));
    g_inCount = (int *)malloc((g_mbs * 6 + 2) * IN_SHADERS * sizeof(int));
    g_inTmp = (InJob *)malloc(g_mbs * 18 * sizeof(InJob));
    if (!g_mem || !g_lj || !g_cj || !g_count || !g_touched || !g_cell || !g_inCount || !g_inTmp) {
        Release();
        return false;
    }
    memset(g_mem, 0, g_size);
    Flush(g_mem, g_size);
    XGSetVertexBufferHeader(g_size, 0, 0, 0, &g_vb);
    XGOffsetResourceAddress(&g_vb, g_mem);
    GPU_SET_MEMEXPORT_STREAM_CONSTANT(&g_sc, g_mem, g_size / 4 - 1, SURFACESWAP_LOW_RED, GPUSURFACENUMBER_UINTEGER,
                                      GPUCOLORFORMAT_8_8_8_8, GPUENDIAN128_8IN32);
    D3DVERTEXELEMENT9 el[25];
    int n = 0;
    for (int i = 0; i < 4; ++i) {
        D3DVERTEXELEMENT9 e = { 0, (WORD)(i * 4), D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, (BYTE)i };
        el[n++] = e;
    }
    for (int i = 0; i < 16; ++i) {
        D3DVERTEXELEMENT9 e = { 1, (WORD)(i * 4), D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, (BYTE)i };
        el[n++] = e;
    }
    for (int i = 0; i < 4; ++i) {
        D3DVERTEXELEMENT9 e = { 2, (WORD)(i * 4), D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, (BYTE)i };
        el[n++] = e;
    }
    D3DVERTEXELEMENT9 end = D3DDECL_END();
    el[n] = end;
    const DWORD *vs[16] = { g_vs_db_luma_v, g_vs_db_luma_h, g_vs_db_chroma_v, g_vs_db_chroma_h, g_vs_db_luma_vs, g_vs_db_luma_hs,
                            g_vs_gd_tile_luma, g_vs_gd_detile_luma, g_vs_gd_tile_chroma, g_vs_gd_detile_chroma,
                            g_vs_db_edges_v, g_vs_db_edges_h, g_vs_db_luma_vr, g_vs_db_luma_hm, g_vs_db_chroma_vr,
                            g_vs_db_chroma_hm };
    D3DDevice *d = gfx_begin();
    d->CreateVertexDeclaration(el, &g_decl);
    const char *src = "float4 main() : COLOR { return 0; }";
    ID3DXBuffer *code = NULL;
    if (SUCCEEDED(D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", "ps_3_0", 0, &code, NULL, NULL)) && code) {
        d->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &g_ps);
        code->Release();
    }
    bool ok = g_decl && g_ps;
    for (int i = 0; i < 16; i++)
        ok = SUCCEEDED(d->CreateVertexShader(vs[i], &g_vs[i])) && ok;
    const DWORD *mvs[7] = { g_vs_dec_mc_luma0, g_vs_dec_mc_luma1, g_vs_dec_mc_luma2, g_vs_dec_mc_luma3, g_vs_dec_mc_luma4,
                            g_vs_dec_mc_luma5, g_vs_dec_mc_chroma };
    for (int i = 0; i < 7; i++)
        ok = SUCCEEDED(d->CreateVertexShader(mvs[i], &g_mcVs[i])) && ok;
    D3DVERTEXELEMENT9 mel[5] = {
        { 0, 0, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 8, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 1 },
        { 0, 16, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 2 },
        { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0 },
        D3DDECL_END()
    };
    d->CreateVertexDeclaration(mel, &g_mcDecl);
    ok = g_mcDecl && ok;
    const DWORD *ivs[IN_SHADERS] = {
        g_vs_dec_i16_m0, g_vs_dec_i16_m1, g_vs_dec_i16_m2, g_vs_dec_i16_m3, g_vs_dec_i16_m4, g_vs_dec_i16_m5, g_vs_dec_i16_m6,
        g_vs_dec_i8_m0, g_vs_dec_i8_m1, g_vs_dec_i8_m2, g_vs_dec_i8_m3, g_vs_dec_i8_m4, g_vs_dec_i8_m5, g_vs_dec_i8_m6,
        g_vs_dec_i8_m7, g_vs_dec_i8_m8, g_vs_dec_i8_m9, g_vs_dec_i8_m10, g_vs_dec_i8_m11,
        g_vs_dec_c8_m0, g_vs_dec_c8_m1, g_vs_dec_c8_m2, g_vs_dec_c8_m3, g_vs_dec_c8_m4, g_vs_dec_c8_m5, g_vs_dec_c8_m6,
        g_vs_dec_i4_m0, g_vs_dec_i4_m1, g_vs_dec_i4_m2, g_vs_dec_i4_m3, g_vs_dec_i4_m4, g_vs_dec_i4_m5, g_vs_dec_i4_m6, g_vs_dec_i4_m7, g_vs_dec_i4_m8, g_vs_dec_i4_m9, g_vs_dec_i4_m10, g_vs_dec_i4_m11 };
    for (int i = 0; i < IN_SHADERS; i++)
        ok = SUCCEEDED(d->CreateVertexShader(ivs[i], &g_inVs[i])) && ok;
    D3DVERTEXELEMENT9 iel[4] = {
        { 0, 0, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0 },
        { 2, 0, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    d->CreateVertexDeclaration(iel, &g_inDecl);
    ok = g_inDecl && ok;
    gfx_end();
    for (int i = 0; i < 9; i++) {
        int set = i / 3, k = i % 3, at = g_set[set] + (k == 0 ? 0 : k == 1 ? g_planeU - g_plane : g_planeV - g_plane);
        IDirect3DTexture9 *t = &g_setTex[set][k];
        XGSetTextureHeader(k ? g_w / 2 : g_w, k ? g_h / 2 : g_h, 1, 0, D3DFMT_LIN_L8, 0, 0, XGHEADER_CONTIGUOUS_MIP_OFFSET, 0,
                           t, NULL, NULL);
        XGOffsetResourceAddress(t, g_mem + at * 4);
        XGTEXTURE_DESC desc;
        XGGetTextureDesc(t, 0, &desc);
        ok = desc.RowPitch == (UINT)(k ? g_pitchC : g_pitchY) * 4 && ok;
    }
    if (!ok) {
        Release();
        return false;
    }
    ff_h264_gpujob_tables(g_tables);
    ff_h264_gpujob_mbs = g_mem + g_rec * 4;
    g_done = ff_h264_deblock_frames;
    if (!g_gpuEdges)
        ff_h264_deblock_hook = Hook;
    return true;
}

void gpu_deblock_close(void)
{
    ff_h264_deblock_hook = NULL;
    if (g_mem) {
        D3DDevice *d = gfx_begin();
        d->SetVertexShader(NULL);       /* the device must not keep our shaders and buffers bound after Release */
        d->SetPixelShader(NULL);
        d->SetVertexDeclaration(NULL);
        for (int i = 0; i < 4; i++) { d->SetStreamSource(i, NULL, 0, 0); d->SetTexture(i, NULL); }
        DWORD fence = d->InsertFence();
        gfx_end();
        D3DDevice_BlockOnFence(fence);  /* nothing of ours may still run on the GPU */
    }
    Release();
}

void gpu_deblock_drop_last(void)
{
    if (g_last < 0)
        return;
    g_cur = g_last;
    g_last = g_prev;
    g_prev = -1;
}

void gpu_deblock_discard(void)
{
    if (!g_mem)
        return;
    memset(g_lj, 0, 2 * g_mbs * 4 * sizeof(Job));
    memset(g_cj, 0, 2 * g_mbs * 4 * sizeof(Job));
    memset(g_touched, 0, g_mbs);
    g_done = ff_h264_deblock_frames;
}

bool gpu_deblock_frame(struct gpu_deblock_times *t)
{
    memset(t, 0, sizeof(*t));
    if (!g_mem || g_done == ff_h264_deblock_frames)
        return false;
    g_done = ff_h264_deblock_frames;
    SelectPlanes();
    uint8_t *planes[3] = { ff_h264_deblock_plane[0], ff_h264_deblock_plane[1], ff_h264_deblock_plane[2] };
    int linesize[3] = { ff_h264_deblock_linesize[0], ff_h264_deblock_linesize[1], ff_h264_deblock_linesize[1] };
    LARGE_INTEGER t0 = Now();
    if (g_gpuEdges)
        FlushLines(g_mem + g_rec * 4, g_mbs * 80);  /* the records; CopyIn's Flush syncs */
    else
        BuildJobs(&t->luma_jobs, &t->chroma_jobs);
    LARGE_INTEGER t1 = Now();
    t->jobs_ms = Ms(t0, t1);
    if (!g_gpuEdges && !t->luma_jobs && !t->chroma_jobs)
        return true;
    bool full = g_full && g_resMem && g_gpuEdges;
    if (!full)
        CopyIn(planes, linesize);
    LARGE_INTEGER t2 = Now();
    D3DDevice *d = gfx_begin();
    DWORD colorWrite;
    BeginPasses(d, &colorWrite);
    if ((gpu_deblock_test & 2) && g_resMem)
        D3D__NoExtraVerticesInEndExport = FALSE;  /* test: the CPU reads the tiles after the copy and the MC */
    LARGE_INTEGER ts = t2;
    bool sliced = Sliced();                /* the slices ran their IDCT and MC (gpu_deblock_slice) */
    bool edgesInMc = g_gpuEdges && g_resMem && !(gpu_deblock_test & 3) && !sliced;
    if (g_gpuEdges && !edgesInMc)
        Edges(d);
    t->stage_ms[0] = Stage(d, &ts);
    if (!full)
        Copy(d, true);
    t->stage_ms[1] = Stage(d, &ts);
    if (g_resMem && g_gpuEdges) {
        bool test = (gpu_deblock_test & 2) && g_snap && !full;
        if (test) {
            WaitTiles(d);
            memcpy(g_snap, g_mem, g_cjob * 4);
            const Rec *rec = (const Rec *)(g_mem + g_rec * 4);
            (void)rec;
            for (int mb = 0; mb < g_mbs; mb++) {           /* poison: a block the GPU skips cannot pass */
                int tile = (mb % g_mbw + mb / g_mbw) * ROWS + mb / g_mbw;
                memset(g_mem + (g_lumaBase + tile * 64) * 4, 0xA5, 256);
                memset(g_mem + (g_chromaBase + tile * 16) * 4, 0xA5, 64);
                memset(g_mem + (g_chromaBase + g_cplane + tile * 16) * 4, 0xA5, 64);
            }
            Flush(g_mem, g_cjob * 4);
        }
        LARGE_INTEGER j0 = Now();
        t->mc_jobs = sliced ? 0 : McJobs(&t->in_bad);
        if (sliced)
            t->in_bad += g_sliceBad;
        t->mcjobs_ms = Ms(j0, Now());
        bool early = !(gpu_deblock_test & 3);   /* the GPU runs the MC while the CPU builds the intra jobs */
        if (early && !sliced) {
            Mc(d, edgesInMc);
            d->InsertFence();
        }
        t->in_jobs = sliced ? IntraSliced(&t->in_bad) : IntraJobs(&t->in_bad);
        t->in_levels = g_inLevels;
        LARGE_INTEGER m0 = Now();
        t->recjobs_ms = Ms(j0, m0);
        ts = m0;
        if (!early && !sliced)
            Mc(d, edgesInMc);
        if (!test) t->mc_ms = Stage(d, &ts);
        if (gpu_deblock_test & 3)              /* own passes for the tests and the stage profile (else in StepsFixed) */
            Intra(d);
        if (!test) t->in_ms = Stage(d, &ts);
        if (test) {
            WaitTiles(d);
            t->mc_ms = Ms(m0, Now());
            for (int mb = 0; mb < g_mbs; mb++) {
                int mx = mb % g_mbw, my = mb / g_mbw, tile = (mx + my) * ROWS + my;
                const BYTE *a[3] = { g_mem + (g_lumaBase + tile * 64) * 4, g_mem + (g_chromaBase + tile * 16) * 4,
                                     g_mem + (g_chromaBase + g_cplane + tile * 16) * 4 };
                int n[3] = { 256, 64, 64 }, bad = 0;
                for (int p = 0; p < 3; p++)
                    for (int i = 0; i < n[p]; i++)
                        bad += a[p][i] != g_snap[a[p] - g_mem + i];
                if (bad && !t->mc_wrong)
                    t->mc_first = mb;
                t->mc_wrong += bad;
            }
        }
        ts = Now();
    }
    t->steps = g_gpuEdges ? StepsFixed(d, g_resMem && !(gpu_deblock_test & 3)) : Steps(d);
    t->stage_ms[2] = Stage(d, &ts);
    D3D__NoExtraVerticesInEndExport = FALSE;      /* the CPU reads the planes: the export must be complete at the fence */
    Copy(d, false, g_gpuEdges ? g_mbh - 2 : 0);  /* StepsFixed copied the rows above */
    t->stage_ms[3] = Stage(d, &ts);
    EndPasses(d, colorWrite);
    DWORD fence = d->InsertFence();
    gfx_end();
    g_setFence[g_bufSet] = fence;
    if (!full || gpu_deblock_test)          /* full decoding: the display and the next passes follow on the GPU */
        D3DDevice_BlockOnFence(fence);
    LARGE_INTEGER t3 = Now();
    if (!full)
        CopyOut(planes, linesize);
    LARGE_INTEGER t4 = Now();
    t->jobs_ms = Ms(t0, t1);
    t->copy_in_ms = Ms(t1, t2);
    t->gpu_ms = Ms(t2, t3);
    t->copy_out_ms = Ms(t3, t4);
    g_prev = g_last;
    g_last = g_cur;
    g_cur = (g_cur + 1) % 3;
    return true;
}
