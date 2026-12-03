"""Writes the shaders of the GPU decoder passes (docs/GPU_DECODER_PLAN.md section 5) and compiles them with the
SDK's fxc into xdk/src/gpu_decode_shaders/<name>.h.

    python xdk/scripts/gen_decode_shaders.py

IDCT: one work item per coded block, from the coefficient lists FFmpeg fills (GpuCoefLists, h264.h). Records are
read as SHORT4 (memory order = x..w): a 4x4 record is 3 elements of 16 bytes (header, 16 coefficients), an 8x8
record 9. The residual goes out through a 32-bit float stream (one float per element): macroblock m, block b
(FFmpeg's luma order 0-15, Cb 16-19, Cr 20-23), pixel (x, y) at W.y + m * 384 + b * 16 + x * 4 + y. It is
FFmpeg's (idct + 32) >> 6 before the add and clip. Integer math in floats: >> k is floor(v / 2^k), exact below 2^24.
Constants: c0 export stream, c1 W = (first record element, residual base, -, -), c2 (0, 1, 0, 0).
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "src", "gpu_decode_shaders")
FXC = os.path.join(os.environ.get("XEDK", r"C:\Program Files (x86)\Microsoft Xbox 360 SDK"), "bin", "win32", "fxc.exe")

HEAD = """float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float H( float v ) { return floor( v * 0.5 ); }
void main( int index : INDEX )
{
"""
XYZW = "xyzw"


def fetch_coefs(n, first):
    """n SHORT4 fetches from record elements first + k / 2 (two per 16-byte element); c<i> = coefficient i."""
    s = ""
    for k in range(n):
        s += "  float4 f%d;\n  asm { vfetch f%d, %s, texcoord%d };\n" % (k, k, "rc%d" % (first + k // 2), k & 1)
    return s, ["f%d.%s" % (i // 4, XYZW[i % 4]) for i in range(n * 4)]


def store(dst, vals, tag=0):
    """vals: residual floats in element order from dst (one export per 4)."""
    s = ""
    for k in range(0, len(vals), 4):
        s += "  float e%d_%d = %s + %d;\n" % (tag, k, dst, k)
        s += "  asm { alloc export=2\n mad eA, e%d_%d, K01, ExportBase\n" % (tag, k)
        s += "".join(" mov eM%d, %s.xxxx\n" % (i, v) for i, v in enumerate(vals[k:k + 4])) + " };\n"
    return s


def idct4():
    s = HEAD + "  float rc0 = W.x + index * 3, rc1 = rc0 + 1, rc2 = rc0 + 2;\n"
    s += "  float4 hd;\n  asm { vfetch hd, rc0, position0 };\n"
    f, c = fetch_coefs(4, 1)
    s += f
    s += "  float b[16];\n" + "".join("  b[%d] = %s;\n" % (i, c[i]) for i in range(16))
    s += "  b[0] += 32;\n"
    for i in range(4):          # first pass, block[i + 4 * k]
        s += ("  { float z0 = b[%d] + b[%d], z1 = b[%d] - b[%d], z2 = H( b[%d] ) - b[%d], z3 = b[%d] + H( b[%d] );\n"
              "    b[%d] = z0 + z3; b[%d] = z1 + z2; b[%d] = z1 - z2; b[%d] = z0 - z3; }\n") % (
            i, i + 8, i, i + 8, i + 4, i + 12, i + 4, i + 12, i, i + 4, i + 8, i + 12)
    vals = [None] * 16
    for i in range(4):          # second pass: row i of block -> picture column x = i
        s += ("  float z0_%d = b[%d] + b[%d], z1_%d = b[%d] - b[%d], z2_%d = H( b[%d] ) - b[%d], z3_%d = b[%d] + H( b[%d] );\n"
              % (i, 4 * i, 4 * i + 2, i, 4 * i, 4 * i + 2, i, 4 * i + 1, 4 * i + 3, i, 4 * i + 1, 4 * i + 3))
        for k, expr in enumerate(["z0_%d + z3_%d", "z1_%d + z2_%d", "z1_%d - z2_%d", "z0_%d - z3_%d"]):
            s += "  float q%d_%d = floor( ( %s ) / 64 );\n" % (i, k, expr % (i, i))
            vals[i * 4 + k] = "q%d_%d" % (i, k)
    s += "  float dst = W.y + hd.x * 384 + hd.y * 16;\n"
    return s + store("dst", vals) + "}\n"


def idct8():
    s = HEAD + "  float rc0 = W.x + index * 9;\n" + "".join("  float rc%d = rc0 + %d;\n" % (k, k) for k in range(1, 9))
    s += "  float4 hd;\n  asm { vfetch hd, rc0, position0 };\n"
    f, c = fetch_coefs(16, 1)
    s += f
    s += "  float b[64];\n" + "".join("  b[%d] = %s;\n" % (i, c[i]) for i in range(64))
    s += "  b[0] += 32;\n"

    def butterfly(at, out):
        """at(k): index of input k; out(k, expr): code storing output k."""
        t = ("  { float a0 = b[{0}] + b[{4}], a2 = b[{0}] - b[{4}], a4 = H( b[{2}] ) - b[{6}], a6 = H( b[{6}] ) + b[{2}];\n"
             "    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;\n"
             "    float a1 = -b[{3}] + b[{5}] - b[{7}] - H( b[{7}] ), a3 = b[{1}] + b[{7}] - b[{3}] - H( b[{3}] );\n"
             "    float a5 = -b[{1}] + b[{7}] + b[{5}] + H( b[{5}] ), a7 = b[{3}] + b[{5}] + b[{1}] + H( b[{1}] );\n"
             "    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );\n")
        for k in range(8):
            t = t.replace("{%d}" % k, str(at(k)))
        res = ["b0 + b7", "b2 + b5", "b4 + b3", "b6 + b1", "b6 - b1", "b4 - b3", "b2 - b5", "b0 - b7"]
        return t + "".join(out(k, res[k]) for k in range(8)) + "  }\n"

    for i in range(8):          # first pass in place, block[i + 8 * k]
        s += butterfly(lambda k, i=i: i + 8 * k, lambda k, e, i=i: "    b[%d] = %s;\n" % (i + 8 * k, e))
    s += "  float dst = W.y + hd.x * 384 + hd.y * 64;\n"
    for i in range(8):          # second pass: row i -> picture column x = i, output k -> row y = k; stored at once
        top = "dst + %d" % ((i >> 2) * 16 + (i & 3) * 4)
        bottom = "dst + %d" % ((i >> 2) * 16 + 32 + (i & 3) * 4)
        t = butterfly(lambda k, i=i: k + 8 * i, lambda k, e: "    float q%d = floor( ( %s ) / 64 );\n" % (k, e))
        s += t[:-4] + store(top, ["q0", "q1", "q2", "q3"], i * 2) + store(bottom, ["q4", "q5", "q6", "q7"], i * 2 + 1) + "  }\n"
    return s + "}\n"


# Motion compensation of P pictures (one reference), ported from the MultiPlex own-decoder experiment H3d (bit-exact
# there). The reference planes are L8 textures (vertex texture fetch, coordinates clamped = FFmpeg's edge emulation).
# Prediction + residual, clipped, goes straight into the deblocking's wave tiles (8_8_8_8 integer stream, an element
# holds 4 pixels of a row in reverse order).
# Constants: c0 export stream (tiles), c1 W = (first job element, residual base element, tile base, -), c2 (0, 1, 0, 0),
# c3 R = (macroblocks per row, 1 / that, last x, last y of the plane), c4 D = (1 / texture width, 1 / height, plane, -).
# Residual stream: FLOAT4 (normal0), element mb * 96 + block * 4 + x holds rows 0-3 of column x (gpu_idct).
MC_HEAD = """float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 R : register( c3 );
float4 D : register( c4 );
sampler2D Ref : register( s0 );
float P( float x, float y )
{
  x = clamp( x, 0, R.z ); y = clamp( y, 0, R.w );
  return floor( tex2Dlod( Ref, float4( ( x + 0.5 ) * D.x, ( y + 0.5 ) * D.y, 0, 0 ) ).r * 255 + 0.5 );
}
float B( float v, float k ) { return floor( v / k ) - 2 * floor( v / ( 2 * k ) ); }
"""

LUMA_HEAD = """float4 Row4( float x, float y ) { return float4( P( x, y ), P( x + 1, y ), P( x + 2, y ), P( x + 3, y ) ); }
float4 Tap6v( float4 a, float4 b, float4 c, float4 d, float4 e, float4 f ) { return a - 5 * b + 20 * c + 20 * d - 5 * e + f; }
float4 Avg4( float4 a, float4 b ) { return floor( ( a + b + 1 ) / 2 ); }
float4 Half( float4 t ) { return clamp( floor( ( t + 16 ) / 32 ), 0, 255 ); }
float4 J( float4 a, float4 b, float4 c, float4 d, float4 e, float4 f ) { return clamp( floor( ( Tap6v( a, b, c, d, e, f ) + 512 ) / 1024 ), 0, 255 ); }
float4 HSum( float x, float y )
{
  float p0 = P( x - 2, y ), p1 = P( x - 1, y ), p2 = P( x, y ), p3 = P( x + 1, y ), p4 = P( x + 2, y );
  float p5 = P( x + 3, y ), p6 = P( x + 4, y ), p7 = P( x + 5, y ), p8 = P( x + 6, y );
  return Tap6v( float4( p0, p1, p2, p3 ), float4( p1, p2, p3, p4 ), float4( p2, p3, p4, p5 ), float4( p3, p4, p5, p6 ),
                float4( p4, p5, p6, p7 ), float4( p5, p6, p7, p8 ) );
}
[maxtempreg(64)]
void main( int index : INDEX )
{
"""

# Per fraction class (fx, fy = quarter-pel fraction): 0 full, 1 fy = 0, 2 fx = 0, 3 fx = 2, 4 fy = 2 and fx odd,
# 5 both odd.
LUMA_BODY = [
    "  px0 = Row4( x, y ); px1 = Row4( x, y + 1 ); px2 = Row4( x, y + 2 ); px3 = Row4( x, y + 3 );\n",
    "  px0 = Half( HSum( x, y ) ); px1 = Half( HSum( x, y + 1 ) ); px2 = Half( HSum( x, y + 2 ) ); px3 = Half( HSum( x, y + 3 ) );\n"
    "  if( fx != 2 )\n  {\n"
    "    px0 = Avg4( Row4( x + hx, y ), px0 ); px1 = Avg4( Row4( x + hx, y + 1 ), px1 );\n"
    "    px2 = Avg4( Row4( x + hx, y + 2 ), px2 ); px3 = Avg4( Row4( x + hx, y + 3 ), px3 );\n  }\n",
    "  float4 R0 = Row4( x, y - 2 ), R1 = Row4( x, y - 1 ), R2 = Row4( x, y ), R3 = Row4( x, y + 1 ), R4 = Row4( x, y + 2 );\n"
    "  float4 R5 = Row4( x, y + 3 ), R6 = Row4( x, y + 4 ), R7 = Row4( x, y + 5 ), R8 = Row4( x, y + 6 );\n"
    "  px0 = Half( Tap6v( R0, R1, R2, R3, R4, R5 ) ); px1 = Half( Tap6v( R1, R2, R3, R4, R5, R6 ) );\n"
    "  px2 = Half( Tap6v( R2, R3, R4, R5, R6, R7 ) ); px3 = Half( Tap6v( R3, R4, R5, R6, R7, R8 ) );\n"
    "  if( fy == 1 ) { px0 = Avg4( R2, px0 ); px1 = Avg4( R3, px1 ); px2 = Avg4( R4, px2 ); px3 = Avg4( R5, px3 ); }\n"
    "  if( fy == 3 ) { px0 = Avg4( R3, px0 ); px1 = Avg4( R4, px1 ); px2 = Avg4( R5, px2 ); px3 = Avg4( R6, px3 ); }\n",
    "  float4 B0 = HSum( x, y - 2 ), B1 = HSum( x, y - 1 ), B2 = HSum( x, y ), B3 = HSum( x, y + 1 ), B4 = HSum( x, y + 2 );\n"
    "  float4 B5 = HSum( x, y + 3 ), B6 = HSum( x, y + 4 ), B7 = HSum( x, y + 5 ), B8 = HSum( x, y + 6 );\n"
    "  px0 = J( B0, B1, B2, B3, B4, B5 ); px1 = J( B1, B2, B3, B4, B5, B6 ); px2 = J( B2, B3, B4, B5, B6, B7 ); px3 = J( B3, B4, B5, B6, B7, B8 );\n"
    "  if( fy == 1 ) { px0 = Avg4( Half( B2 ), px0 ); px1 = Avg4( Half( B3 ), px1 ); px2 = Avg4( Half( B4 ), px2 ); px3 = Avg4( Half( B5 ), px3 ); }\n"
    "  if( fy == 3 ) { px0 = Avg4( Half( B3 ), px0 ); px1 = Avg4( Half( B4 ), px1 ); px2 = Avg4( Half( B5 ), px2 ); px3 = Avg4( Half( B6 ), px3 ); }\n",
    "  float4 B0 = HSum( x, y - 2 ), B1 = HSum( x, y - 1 ), B2 = HSum( x, y ), B3 = HSum( x, y + 1 ), B4 = HSum( x, y + 2 );\n"
    "  float4 B5 = HSum( x, y + 3 ), B6 = HSum( x, y + 4 ), B7 = HSum( x, y + 5 ), B8 = HSum( x, y + 6 );\n"
    "  float4 R0 = Row4( x + hx, y - 2 ), R1 = Row4( x + hx, y - 1 ), R2 = Row4( x + hx, y ), R3 = Row4( x + hx, y + 1 ), R4 = Row4( x + hx, y + 2 );\n"
    "  float4 R5 = Row4( x + hx, y + 3 ), R6 = Row4( x + hx, y + 4 ), R7 = Row4( x + hx, y + 5 ), R8 = Row4( x + hx, y + 6 );\n"
    "  px0 = Avg4( Half( Tap6v( R0, R1, R2, R3, R4, R5 ) ), J( B0, B1, B2, B3, B4, B5 ) );\n"
    "  px1 = Avg4( Half( Tap6v( R1, R2, R3, R4, R5, R6 ) ), J( B1, B2, B3, B4, B5, B6 ) );\n"
    "  px2 = Avg4( Half( Tap6v( R2, R3, R4, R5, R6, R7 ) ), J( B2, B3, B4, B5, B6, B7 ) );\n"
    "  px3 = Avg4( Half( Tap6v( R3, R4, R5, R6, R7, R8 ) ), J( B3, B4, B5, B6, B7, B8 ) );\n",
    "  float4 R0 = Row4( x + hx, y - 2 ), R1 = Row4( x + hx, y - 1 ), R2 = Row4( x + hx, y ), R3 = Row4( x + hx, y + 1 ), R4 = Row4( x + hx, y + 2 );\n"
    "  float4 R5 = Row4( x + hx, y + 3 ), R6 = Row4( x + hx, y + 4 ), R7 = Row4( x + hx, y + 5 ), R8 = Row4( x + hx, y + 6 );\n"
    "  px0 = Avg4( Half( HSum( x, y + hy ) ), Half( Tap6v( R0, R1, R2, R3, R4, R5 ) ) );\n"
    "  px1 = Avg4( Half( HSum( x, y + 1 + hy ) ), Half( Tap6v( R1, R2, R3, R4, R5, R6 ) ) );\n"
    "  px2 = Avg4( Half( HSum( x, y + 2 + hy ) ), Half( Tap6v( R2, R3, R4, R5, R6, R7 ) ) );\n"
    "  px3 = Avg4( Half( HSum( x, y + 3 + hy ) ), Half( Tap6v( R3, R4, R5, R6, R7, R8 ) ) );\n",
]


def add_residual(base, has):
    """px0..px3 (rows) += residual columns cv0..c3 at element `base`, masked by `has`; clipped."""
    s = "".join("  float ri%d = %s + %d;\n  float4 cv%d;\n  asm { vfetch cv%d, ri%d, normal0 };\n" % (k, base, k, k, k, k)
                for k in range(4))
    for r in range(4):
        q = XYZW[r]
        s += "  px%d = clamp( px%d + float4( cv0.%s, cv1.%s, cv2.%s, cv3.%s ) * %s, 0, 255 );\n" % (r, r, q, q, q, q, has)
    return s


def export_rows(dst):
    return ("  asm { alloc export=2\n mad eA, %s, K01, ExportBase\n mov eM0, px0.wzyx\n mov eM1, px1.wzyx\n"
            " mov eM2, px2.wzyx\n mov eM3, px3.wzyx\n };\n" % dst)


def mc_luma(c):
    """4x4 luma block, four items per quadrant job. Job (8 bytes, SHORT4 position0): quarter-pel position x, y in
    the reference of the 8x8 quadrant (one vector), macroblock, quadrant + 4 x coded mask of its four 4x4 blocks
    + 64 x Cb coded + 128 x Cr coded (the chroma shader reads the same jobs)."""
    s = MC_HEAD + LUMA_HEAD
    s += ("  float jq4 = floor( index * 0.25 ), sub = index - 4 * jq4, jn = jq4 + W.x;\n  float4 jq;\n"
          "  asm { vfetch jq, jn, position0 };\n"
          "  float qx = jq.x + B( sub, 1 ) * 16, qy = jq.y + B( sub, 2 ) * 16;\n"
          "  float quad = B( jq.w, 1 ) + 2 * B( jq.w, 2 ), blk = 4 * quad + sub;\n"
          "  float pw = sub < 1.5 ? ( sub < 0.5 ? 4 : 8 ) : ( sub < 2.5 ? 16 : 32 ), has = B( jq.w, pw );\n")
    s += ("  float xi = floor( qx / 4 ), yi = floor( qy / 4 ), fx = qx - 4 * xi, fy = qy - 4 * yi;\n"
          "  float x = xi, y = yi, hx = fx == 3 ? 1 : 0, hy = fy == 3 ? 1 : 0;\n"
          "  float4 px0, px1, px2, px3;\n")
    s += LUMA_BODY[c]
    s += ("  float mb = jq.z;\n"
          "  float rb = W.y + mb * 96 + blk * 4;\n")
    s += add_residual("rb", "has")
    s += ("  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;\n"
          "  float bx = B( blk, 1 ) + 2 * B( blk, 4 ), by = B( blk, 2 ) + 2 * floor( blk / 8 );\n"
          "  float dest = W.z + ( ( mx + my ) * 68 + my ) * 64 + bx * 16 + by * 4;\n")
    return s + export_rows("dest") + "}\n"


def mc_chroma():
    """4x4 chroma pixels of one plane (one draw per plane) for an 8x8 luma quadrant, bilinear per 2x2. Same job as
    the luma: a chroma position in eighth pels equals the luma one in quarter pels."""
    s = MC_HEAD + """float4 C2x2( float X, float Y )
{
  float xi = floor( X / 8 ), yi = floor( Y / 8 ), fx = X - 8 * xi, fy = Y - 8 * yi;
  float pa = P( xi, yi ), pb = P( xi + 1, yi ), pc = P( xi + 2, yi );
  float pd = P( xi, yi + 1 ), pe = P( xi + 1, yi + 1 ), pf = P( xi + 2, yi + 1 );
  float pg = P( xi, yi + 2 ), ph = P( xi + 1, yi + 2 ), pk = P( xi + 2, yi + 2 );
  float wA = ( 8 - fx ) * ( 8 - fy ), wB = fx * ( 8 - fy ), wC = ( 8 - fx ) * fy, wD = fx * fy;
  return floor( ( wA * float4( pa, pb, pd, pe ) + wB * float4( pb, pc, pe, pf ) + wC * float4( pd, pe, pg, ph ) + wD * float4( pe, pf, ph, pk ) + 32 ) / 64 );
}
[maxtempreg(64)]
void main( int index : INDEX )
{
  float jn = index + W.x;
  float4 jc;
  asm { vfetch jc, jn, position0 };
  float4 b0 = C2x2( jc.x, jc.y ), b1 = C2x2( jc.x + 16, jc.y ), b2 = C2x2( jc.x, jc.y + 16 ), b3 = C2x2( jc.x + 16, jc.y + 16 );
  float4 px0 = float4( b0.x, b0.y, b1.x, b1.y ), px1 = float4( b0.z, b0.w, b1.z, b1.w );
  float4 px2 = float4( b2.x, b2.y, b3.x, b3.y ), px3 = float4( b2.z, b2.w, b3.z, b3.w );
  float mb = jc.z, quad = B( jc.w, 1 ) + 2 * B( jc.w, 2 ), has = D.z < 0.5 ? B( jc.w, 64 ) : B( jc.w, 128 );
  float rb = W.y + mb * 96 + ( 16 + D.z * 4 + quad ) * 4;
"""
    s += add_residual("rb", "has")
    s += ("  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;\n"
          "  float dest = W.z + ( ( mx + my ) * 68 + my ) * 16 + B( quad, 1 ) * 8 + floor( quad / 2 ) * 4;\n")
    return s + export_rows("dest") + "}\n"


# Intra prediction (dependent levels: the CPU sorts the blocks by level, one export step per level). Neighbours come
# from the wave tiles (stream 2, UBYTE4, an element = pixels 3, 2, 1, 0 of 4 in .x .y .z .w), the residual as in MC.
# Job (16 bytes, SHORT4 position0). Constants: c1 W = (first job, -, luma tile base, chroma tile base), c3 R =
# (macroblocks per row, 1 / that, chroma plane offset in the tiles, -). Modes are FFmpeg's (after its corrections
# for missing neighbours), so a missing neighbour is never read except where the FFmpeg code itself selects.
FFSRC = os.path.join(ROOT, "deps", "XBMC-360", "libraries", "ffmpeg", "libavcodec", "h264pred_template.c")
IN_HEAD = """float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 R : register( c3 );
float B( float v, float k ) { return floor( v / k ) - 2 * floor( v / ( 2 * k ) ); }
float TileL( float X, float Y )
{
  X = max( X, 0 ); Y = max( Y, 0 );
  float mx = floor( X / 16 ), my = floor( Y / 16 );
  return W.z + ( ( mx + my ) * 68 + my ) * 64 + floor( ( X - 16 * mx ) / 4 ) * 16 + ( Y - 16 * my );
}
float TileC( float X, float Y, float plane )
{
  X = max( X, 0 ); Y = max( Y, 0 );
  float mx = floor( X / 8 ), my = floor( Y / 8 );
  return W.w + plane * R.z + ( ( mx + my ) * 68 + my ) * 16 + floor( ( X - 8 * mx ) / 4 ) * 8 + ( Y - 8 * my );
}
[maxtempreg(64)]
void main( int index : INDEX )
{
  float jn = index + W.x;
  float4 jq;
  asm { vfetch jq, jn, position0 };
  float mb = jq.x, my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;
"""
PIX = "wzyx"                    # pixel k of a fetched element


def tfetch(var, idx):
    return "  float i_%s = %s;\n  float4 %s;\n  asm { vfetch %s, i_%s, texcoord0 };\n" % (var, idx, var, var, var)


def sh(expr, k):
    """FFmpeg's (expr) >> k."""
    return "floor( ( %s ) / %d )" % (expr, 1 << k)


def rows_out(pred, ox, oy, blk, has, dest, tag):
    """4x4 block at (ox, oy) of a prediction pred(x, y) -> expression, residual of FFmpeg block `blk`, export."""
    s = "  {\n"
    for r in range(4):
        s += "    float4 px%d = float4( %s );\n" % (r, ", ".join(pred(ox + i, oy + r) for i in range(4)))
    s += "    float rb = mb * 96 + ( %s ) * 4;\n" % blk
    s += add_residual("rb", has)
    s += "    float dest = %s;\n" % dest
    return s + export_rows("dest") + "  }\n"


def pred8x8l_tables():
    """Per directional mode of FFmpeg's pred8x8l: (x, y) -> expression over l0-l7, t0-t15, lt (read from its C)."""
    src = open(FFSRC, encoding="latin-1").read()
    names = {3: "down_left", 4: "down_right", 5: "vertical_right", 6: "horizontal_down", 7: "vertical_left",
             8: "horizontal_up"}
    tables = {}
    for mode, n in names.items():
        i = src.index("FUNCC(pred8x8l_%s)" % n)
        body = src[src.index("{", i):src.index("\n}", i)]
        px = {}
        for targets, expr in re.findall(r"((?:SRC\(\d,\d\)\s*=\s*)+)([^;=]+);", body):
            expr = expr.strip()
            m = re.match(r"^\((.*)\)\s*>>\s*(\d)$", expr)
            if m:
                expr = sh(m.group(1), int(m.group(2)))
            for x, y in re.findall(r"SRC\((\d),(\d)\)", targets):
                px[(int(x), int(y))] = expr
        assert len(px) == 64, (n, len(px))
        tables[mode] = px
    return tables


def intra8(mode, p8):
    """Luma 8x8 block (I8x8). Job: macroblock, block 0-3, coded mask of its four 4x4 blocks, has top-left + 2 x has
    top-right."""
    s = IN_HEAD + ("  float b = jq.y, mask = jq.z, htl = B( jq.w, 1 ), htr = B( jq.w, 2 );\n"
                   "  float X0 = mx * 16 + B( b, 1 ) * 8, Y0 = my * 16 + floor( b / 2 ) * 8;\n")
    for r in range(8):
        s += tfetch("eL%d" % r, "TileL( X0 - 1, Y0 + %d )" % r) + "  float L%d = eL%d.x;\n" % (r, r)
    for g in range(4):
        s += tfetch("eT%d" % g, "TileL( X0 + %d, Y0 - 1 )" % (4 * g))
        s += "".join("  float T%d = eT%d.%s;\n" % (4 * g + k, g, PIX[k]) for k in range(4))
    s += tfetch("eTL", "TileL( X0 - 1, Y0 - 1 )") + "  float TL = eTL.x;\n"
    # FFmpeg's PREDICT_8x8_LOAD_LEFT / TOP / TOPRIGHT / TOPLEFT
    s += "  float l0 = %s;\n" % sh("( htl > 0.5 ? TL : L0 ) + 2 * L0 + L1 + 2", 2)
    s += "".join("  float l%d = %s;\n" % (y, sh("L%d + 2 * L%d + L%d + 2" % (y - 1, y, y + 1), 2)) for y in range(1, 7))
    s += "  float l7 = %s;\n" % sh("L6 + 3 * L7 + 2", 2)
    s += "  float t0 = %s;\n" % sh("( htl > 0.5 ? TL : T0 ) + 2 * T0 + T1 + 2", 2)
    s += "".join("  float t%d = %s;\n" % (x, sh("T%d + 2 * T%d + T%d + 2" % (x - 1, x, x + 1), 2)) for x in range(1, 7))
    s += "  float t7 = %s;\n" % sh("( htr > 0.5 ? T8 : T7 ) + 2 * T7 + T6 + 2", 2)
    s += "".join("  float t%d = htr > 0.5 ? %s : T7;\n" % (x, sh("T%d + 2 * T%d + T%d + 2" % (x - 1, x, x + 1), 2))
                 for x in range(8, 15))
    s += "  float t15 = htr > 0.5 ? %s : T7;\n" % sh("T14 + 3 * T15 + 2", 2)
    s += "  float lt = %s;\n" % sh("L0 + 2 * TL + T0 + 2", 2)
    sl, st = " + ".join("l%d" % i for i in range(8)), " + ".join("t%d" % i for i in range(8))
    dc = {2: sh(sl + " + " + st + " + 8", 4), 9: sh(sl + " + 4", 3), 10: sh(st + " + 4", 3), 11: "128"}
    if mode in dc:
        s += "  float dc = %s;\n" % dc[mode]
        pred = lambda x, y: "dc"
    elif mode == 0:
        pred = lambda x, y: "t%d" % x
    elif mode == 1:
        pred = lambda x, y: "l%d" % y
    else:
        pred = lambda x, y: p8[mode][(x, y)]
    for j in range(4):
        sx, sy = j & 1, j >> 1
        s += rows_out(pred, 4 * sx, 4 * sy, "4 * b + %d" % j, "B( mask, %d )" % (1 << j),
                      "TileL( X0 + %d, Y0 + %d )" % (4 * sx, 4 * sy), j)
    return s + "}\n"


def intra16(mode):
    """One 4x4 block of an I16x16 macroblock (each block computes its part of the prediction). Job: macroblock,
    block in FFmpeg's order + 32 when it has a residual."""
    s = IN_HEAD + ("  float has = jq.y >= 32 ? 1 : 0, blk = jq.y - 32 * has;\n"
                   "  float bx = B( blk, 1 ) + 2 * B( blk, 4 ), by = B( blk, 2 ) + 2 * floor( blk / 8 );\n"
                   "  float X0 = mx * 16, Y0 = my * 16;\n")
    if mode == 2:               # vertical: the element above this block
        s += tfetch("eV", "TileL( X0 + bx * 4, Y0 - 1 )")
        pred = lambda x, y: "eV.%s" % PIX[x]
    elif mode == 1:             # horizontal
        for r in range(4):
            s += tfetch("eH%d" % r, "TileL( X0 - 1, Y0 + by * 4 + %d )" % r)
        pred = lambda x, y: "eH%d.x" % y
    elif mode == 6:
        pred = lambda x, y: "128"
    else:
        top = mode in (0, 3, 5)
        left = mode in (0, 3, 4)
        if top:
            for g in range(4):
                s += tfetch("eT%d" % g, "TileL( X0 + %d, Y0 - 1 )" % (4 * g))
                s += "".join("  float T%d = eT%d.%s;\n" % (4 * g + k, g, PIX[k]) for k in range(4))
        if left:
            for r in range(16):
                s += tfetch("eL%d" % r, "TileL( X0 - 1, Y0 + %d )" % r) + "  float L%d = eL%d.x;\n" % (r, r)
        st, sl = " + ".join("T%d" % i for i in range(16)), " + ".join("L%d" % i for i in range(16))
        if mode == 0:
            s += "  float dc = %s;\n" % sh(sl + " + " + st + " + 16", 5)
        elif mode == 4:
            s += "  float dc = %s;\n" % sh(sl + " + 8", 4)
        elif mode == 5:
            s += "  float dc = %s;\n" % sh(st + " + 8", 4)
        if mode != 3:
            pred = lambda x, y: "dc"
        else:                   # FFmpeg's pred16x16_plane_compat (H.264)
            s += tfetch("eTL", "TileL( X0 - 1, Y0 - 1 )") + "  float TL = eTL.x;\n"
            tt = lambda k: "TL" if k < 0 else "T%d" % k
            ll = lambda k: "TL" if k < 0 else "L%d" % k
            s += "  float Hs = %s;\n" % " + ".join("%d * ( %s - %s )" % (k, tt(7 + k), tt(7 - k)) for k in range(1, 9))
            s += "  float Vs = %s;\n" % " + ".join("%d * ( %s - %s )" % (k, ll(7 + k), ll(7 - k)) for k in range(1, 9))
            s += "  Hs = %s; Vs = %s;\n" % (sh("5 * Hs + 32", 6), sh("5 * Vs + 32", 6))
            s += "  float a = 16 * ( L15 + T15 + 1 ) - 7 * ( Vs + Hs );\n"
            pred = lambda x, y: "clamp( %s, 0, 255 )" % sh("a + Hs * ( bx * 4 + %d ) + Vs * ( by * 4 + %d )" % (x, y), 5)
    s += rows_out(pred, 0, 0, "blk", "has", "TileL( X0 + bx * 4, Y0 + by * 4 )", 0)
    return s + "}\n"


def pred4x4_tables():
    """Per directional mode of FFmpeg's pred4x4: (x, y) -> expression over l0-l3, t0-t7, lt (read from its C)."""
    src = open(FFSRC, encoding="latin-1").read()
    names = {3: "down_left", 4: "down_right", 5: "vertical_right", 6: "horizontal_down", 7: "vertical_left",
             8: "horizontal_up"}
    tables = {}
    for mode, n in names.items():
        i = src.index("FUNCC(pred4x4_%s)" % n)
        body = src[src.index("{", i):src.index("\n}", i)]
        px = {}
        for targets, expr in re.findall(r"((?:src\[\d\+\d\*stride\]\s*=\s*)+)([^;=]+);", body):
            expr = expr.strip()
            m = re.match(r"^\((.*)\)\s*>>\s*(\d)$", expr)
            if m:
                expr = sh(m.group(1), int(m.group(2)))
            for x, y in re.findall(r"src\[(\d)\+(\d)\*stride\]", targets):
                px[(int(x), int(y))] = expr
        assert len(px) == 16, (n, len(px))
        tables[mode] = px
    return tables


def intra4(mode, p4):
    """One 4x4 block of an I4x4 macroblock. Job: macroblock, block in FFmpeg's order + 32 when it has a residual,
    -, has top-right (FFmpeg repeats t3 when not)."""
    s = IN_HEAD + ("  float has = jq.y >= 32 ? 1 : 0, blk = jq.y - 32 * has, htr = jq.w;\n"
                   "  float bx = B( blk, 1 ) + 2 * B( blk, 4 ), by = B( blk, 2 ) + 2 * floor( blk / 8 );\n"
                   "  float X0 = mx * 16 + bx * 4, Y0 = my * 16 + by * 4;\n")
    for r in range(4):
        s += tfetch("eL%d" % r, "TileL( X0 - 1, Y0 + %d )" % r) + "  float l%d = eL%d.x;\n" % (r, r)
    s += tfetch("eT0", "TileL( X0, Y0 - 1 )")
    s += "".join("  float t%d = eT0.%s;\n" % (k, PIX[k]) for k in range(4))
    if mode in (3, 7):
        s += tfetch("eT1", "TileL( X0 + 4, Y0 - 1 )")
        s += "".join("  float t%d = htr > 0.5 ? eT1.%s : t3;\n" % (4 + k, PIX[k]) for k in range(4))
    if mode in (4, 5, 6):
        s += tfetch("eTL", "TileL( X0 - 1, Y0 - 1 )") + "  float lt = eTL.x;\n"
    dc = {2: sh("t0 + t1 + t2 + t3 + l0 + l1 + l2 + l3 + 4", 3), 9: sh("l0 + l1 + l2 + l3 + 2", 2),
          10: sh("t0 + t1 + t2 + t3 + 2", 2), 11: "128"}
    if mode in dc:
        s += "  float dc = %s;\n" % dc[mode]
        pred = lambda x, y: "dc"
    elif mode == 0:
        pred = lambda x, y: "t%d" % x
    elif mode == 1:
        pred = lambda x, y: "l%d" % y
    else:
        pred = lambda x, y: p4[mode][(x, y)]
    s += rows_out(pred, 0, 0, "blk", "has", "TileL( X0, Y0 )", 0)
    return s + "}\n"


def intra_chroma(mode):
    """8x8 chroma block of one plane. Job: macroblock, plane, coded mask of its four 4x4 blocks."""
    s = IN_HEAD + ("  float plane = jq.y, mask = jq.z;\n"
                   "  float X0 = mx * 8, Y0 = my * 8;\n")
    for r in range(8):
        s += tfetch("eL%d" % r, "TileC( X0 - 1, Y0 + %d, plane )" % r) + "  float L%d = eL%d.x;\n" % (r, r)
    for g in range(2):
        s += tfetch("eT%d" % g, "TileC( X0 + %d, Y0 - 1, plane )" % (4 * g))
        s += "".join("  float T%d = eT%d.%s;\n" % (4 * g + k, g, PIX[k]) for k in range(4))
    s += tfetch("eTL", "TileC( X0 - 1, Y0 - 1, plane )") + "  float TL = eTL.x;\n"
    q = lambda v, a, b: " + ".join("%s%d" % (v, i) for i in range(a, b))
    if mode == 0:               # pred8x8_dc
        s += "  float d0 = %s, d1 = %s, d2 = %s, d3 = %s;\n" % (
            sh(q("L", 0, 4) + " + " + q("T", 0, 4) + " + 4", 3), sh(q("T", 4, 8) + " + 2", 2),
            sh(q("L", 4, 8) + " + 2", 2), sh(q("T", 4, 8) + " + " + q("L", 4, 8) + " + 4", 3))
        pred = lambda x, y: "d%d" % ((x >> 2) + 2 * (y >> 2))
    elif mode == 4:             # pred8x8_left_dc
        s += "  float d0 = %s, d2 = %s;\n" % (sh(q("L", 0, 4) + " + 2", 2), sh(q("L", 4, 8) + " + 2", 2))
        pred = lambda x, y: "d%d" % (2 * (y >> 2))
    elif mode == 5:             # pred8x8_top_dc
        s += "  float d0 = %s, d1 = %s;\n" % (sh(q("T", 0, 4) + " + 2", 2), sh(q("T", 4, 8) + " + 2", 2))
        pred = lambda x, y: "d%d" % (x >> 2)
    elif mode == 6:
        pred = lambda x, y: "128"
    elif mode == 1:
        pred = lambda x, y: "L%d" % y
    elif mode == 2:
        pred = lambda x, y: "T%d" % x
    else:                       # pred8x8_plane
        tt = lambda k: "TL" if k < 0 else "T%d" % k
        ll = lambda k: "TL" if k < 0 else "L%d" % k
        s += "  float Hs = %s;\n" % " + ".join("%d * ( %s - %s )" % (k, tt(3 + k), tt(3 - k)) for k in range(1, 5))
        s += "  float Vs = %s;\n" % " + ".join("%d * ( %s - %s )" % (k, ll(3 + k), ll(3 - k)) for k in range(1, 5))
        s += "  Hs = %s; Vs = %s;\n" % (sh("17 * Hs + 16", 5), sh("17 * Vs + 16", 5))
        s += "  float a = 16 * ( L7 + T7 + 1 ) - 3 * ( Vs + Hs );\n"
        pred = lambda x, y: "clamp( %s, 0, 255 )" % sh("a + Hs * %d + Vs * %d" % (x, y), 5)
    for j in range(4):
        sx, sy = j & 1, j >> 1
        s += rows_out(pred, 4 * sx, 4 * sy, "16 + plane * 4 + %d" % j, "B( mask, %d )" % (1 << j),
                      "TileC( X0 + %d, Y0 + %d, plane )" % (4 * sx, 4 * sy), j)
    return s + "}\n"


def main():
    os.makedirs(OUT, exist_ok=True)
    shaders = {"dec_idct4": idct4(), "dec_idct8": idct8()}
    for c in range(6):
        shaders["dec_mc_luma%d" % c] = mc_luma(c)
    shaders["dec_mc_chroma"] = mc_chroma()
    p8 = pred8x8l_tables()
    for m in range(7):
        shaders["dec_i16_m%d" % m] = intra16(m)
        shaders["dec_c8_m%d" % m] = intra_chroma(m)
    p4 = pred4x4_tables()
    for m in range(12):
        shaders["dec_i8_m%d" % m] = intra8(m, p8)
        shaders["dec_i4_m%d" % m] = intra4(m, p4)
    for name, src in shaders.items():
        fetches = src.count("vfetch")
        if fetches > 30:
            sys.exit("%s: %d fetches (limit 30)" % (name, fetches))
        with open(os.path.join(OUT, name + ".hlsl"), "w", newline="\n") as f:
            f.write(src)
        r = subprocess.run([FXC, "/nologo", "/T", "vs_3_0", "/Vn", "g_vs_" + name, "/Fh", name + ".h", name + ".hlsl"],
                           cwd=OUT, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-2000:], r.stderr[-2000:])
            sys.exit("fxc failed: " + name)
        print("ok", name, fetches, "fetches")


if __name__ == "__main__":
    main()
