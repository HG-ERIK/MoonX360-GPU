"""Writes the copy shaders of the GPU deblocking (xdk/src/gpu_deblock.cpp) and compiles them with the SDK's fxc
into xdk/src/gpu_deblock_shaders/<name>.h. The deblocking shaders db_*.h in that folder come from the MultiPlex
project's src/gpuown/ShaderGen.cpp (bit-exact there) and are not generated here.

    python xdk/scripts/gen_deblock_shaders.py

Tiles: luma element (tile, c, r) = tile * 64 + c * 16 + r holds pixels 4c..4c+3 of row r; chroma the same with
8x8 (tile * 16 + c * 8 + r). Macroblock (x, y) is tile (x + y) * 68 + y. Planes: row-major, 4 pixels per element.
Constants: c0 export stream, c1 W = (-, first plane element, first tile element, V plane - U plane),
c2 (0, 1, 0, 0), c3 R = (macroblocks per row, 1 / that, V tiles - U tiles, plane pitch in elements).
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "src", "gpu_deblock_shaders")
FXC = os.path.join(os.environ.get("XEDK", r"C:\Program Files (x86)\Microsoft Xbox 360 SDK"), "bin", "win32", "fxc.exe")

HEAD = """float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 R : register( c3 );
void main( int index : INDEX )
{
"""


def fetch(var, idx, count):
    return "".join("  float4 %s%d;\n  asm { vfetch %s%d, %s, texcoord%d };\n" % (var, i, var, i, idx, i) for i in range(count))


def export(idx, values):
    s = "  asm { alloc export=%d\n mad eA, %s, K01, ExportBase\n" % (2 if len(values) > 1 else 1, idx)
    return s + "".join(" mov eM%d, %s\n" % (k, v) for k, v in enumerate(values)) + " };\n"


def luma(to_tiles):
    s = HEAD + ("  float ix = index + W.x, mb = floor( ix * 0.25 ), band = ix - 4 * mb;\n"
                "  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;\n"
                "  float tl = W.z + ( ( mx + my ) * 68 + my ) * 64 + band * 4;\n")
    for r in range(4):
        s += "  float pl%d = W.y + ( my * 16 + band * 4 + %d ) * R.w + mx * 4;\n" % (r, r)
    for c in range(4):
        s += "  float tc%d = tl + %d;\n" % (c, c * 16)
    if to_tiles:     # rows of the plane -> columns of the tile
        for r in range(4):
            s += fetch("rw%d_" % r, "pl%d" % r, 4)
        for c in range(4):
            s += export("tc%d" % c, ["rw%d_%d" % (r, c) for r in range(4)])
    else:
        for c in range(4):
            s += fetch("cl%d_" % c, "tc%d" % c, 4)
        for r in range(4):
            s += export("pl%d" % r, ["cl%d_%d" % (c, r) for c in range(4)])
    return s + "}\n"


def chroma(to_tiles):
    s = HEAD + ("  float ix = index + W.x, mb = floor( ix * 0.25 ), part = ix - 4 * mb;\n"
                "  float plane = floor( part * 0.5 ), band = part - 2 * plane;\n"
                "  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;\n"
                "  float tl = W.z + plane * R.z + ( ( mx + my ) * 68 + my ) * 16 + band * 4;\n")
    for r in range(4):
        s += "  float pl%d = W.y + plane * W.w + ( my * 8 + band * 4 + %d ) * R.w + mx * 2;\n" % (r, r)
    for c in range(2):
        s += "  float tc%d = tl + %d;\n" % (c, c * 8)
    if to_tiles:
        for r in range(4):
            s += fetch("rw%d_" % r, "pl%d" % r, 2)
        for c in range(2):
            s += export("tc%d" % c, ["rw%d_%d" % (r, c) for r in range(4)])
    else:
        for c in range(2):
            s += fetch("cl%d_" % c, "tc%d" % c, 4)
        for r in range(4):
            s += export("pl%d" % r, ["cl%d_%d" % (c, r) for c in range(2)])
    return s + "}\n"



EDGE_HEAD = """float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 R : register( c3 );
float4 TA[52] : register( c16 );
float4 TB[52] : register( c68 );
float Bit( float v, float k ) { return floor( v * k ) - 2 * floor( v * k * 0.5 ); }
float Sg( float h ) { return h >= 128 ? h - 256 : h; }
float MvDiff( float4 a, float4 b )
{
  float dx = ( Sg( a.w ) - Sg( b.w ) ) * 256 + a.z - b.z, dy = ( Sg( a.y ) - Sg( b.y ) ) * 256 + a.x - b.x;
  return ( abs( dx ) >= 4 || abs( dy ) >= 4 ) ? 1 : 0;
}
float Tc( float4 t, float bs ) { return bs < 0.5 ? -1 : ( bs < 1.5 ? t.y : ( bs < 2.5 ? t.z : t.w ) ); }
float Ix( float v ) { return clamp( v - 52, 0, 51 ); }
void main( int index : INDEX )
{
"""


def edges(d):
    """Edge strengths of one direction from the GpuJobMb records (h264.h, 80 bytes = 20 elements), the port of
    ff_h264_gpujob_edges(): one work item per macroblock and pair of 4x4 rows (d 0) or columns (d 1). Writes the
    deblocking jobs straight into their step slots: luma (normal and strong edge 0 in one list) and chroma.
    Constants: W = (first record, luma, -, chroma job element), R = (macroblocks per row, 1 / that, elements per
    step, -), TA / TB the edge tables."""
    s = EDGE_HEAD + ("  float mb = floor( index * 0.5 ), s = index - 2 * mb;\n"
                     "  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;\n"
                     "  float rec = W.x + mb * 20;\n")
    s += "  float hasn = %s > 0.5 ? 1 : 0;\n" % ("mx" if d == 0 else "my")
    s += "  float nrec = rec - hasn * %s;\n" % ("20" if d == 0 else "20 * R.x")
    s += fetch("mh", "rec", 3) + fetch("nh", "nrec", 3)
    # motion vectors: v<r>_<e> of this macroblock, n<r> of the neighbour's block across edge 0
    if d == 0:
        s += "  float mvb = rec + 4 + 8 * s, nvb = nrec + 4 + 8 * s;\n"
        for r in range(2):
            for e in range(4):
                s += "  float4 v%d_%d;\n  asm { vfetch v%d_%d, mvb, texcoord%d };\n" % (r, e, r, e, 4 * r + e)
            s += "  float4 n%d;\n  asm { vfetch n%d, nvb, texcoord%d };\n" % (r, r, 4 * r + 3)
        s += "  float sc = s > 0.5 ? 1.0 / 256 : 1;\n"
    else:
        s += "  float mvb = rec + 4 + 2 * s, nvb = nrec + 4 + 2 * s;\n"
        for r in range(2):
            for e in range(4):
                s += "  float4 v%d_%d;\n  asm { vfetch v%d_%d, mvb, texcoord%d };\n" % (r, e, r, e, 4 * e + r)
            s += "  float4 n%d;\n  asm { vfetch n%d, nvb, texcoord%d };\n" % (r, r, 12 + r)
        s += "  float sc = s > 0.5 ? 0.25 : 1;\n"
    s += ("  float mnz = ( mh2.w * 256 + mh2.z ) * sc, nnz = ( nh2.w * 256 + nh2.z ) * sc;\n"
          "  float fon = mh1.z > 0.5 ? 1 : 0;\n"
          "  float on0 = hasn * fon * ( ( mh1.z > 1.5 && nh2.y * 256 + nh2.x != mh2.y * 256 + mh2.x ) ? 0 : 1 );\n"
          "  float in0 = max( mh0.w, nh0.w );\n")
    for r in range(2):
        for e in range(4):
            mbit = r * 4 + e if d == 0 else e * 4 + r
            if e:
                qbit, q, intra = (mbit - 1 if d == 0 else mbit - 4), "v%d_%d" % (r, e - 1), "mh0.w"
            else:
                qbit, q, intra = (r * 4 + 3 if d == 0 else 12 + r), "n%d" % r, "in0"
            qv = "mnz" if e else "nnz"
            s += ("  float bs%d_%d = %s > 0.5 ? %d : ( max( Bit( mnz, %.10g ), Bit( %s, %.10g ) ) > 0.5 ? 2 : "
                  "MvDiff( v%d_%d, %s ) );\n") % (r, e, intra, 3 if e else 4, 2.0 ** -mbit, qv, 2.0 ** -qbit, r, e, q)
    s += "  float eon1 = fon * ( 1 - mh0.z );\n"
    on = ["on0", "eon1", "fon", "eon1"]
    # luma: edge 0 with the averaged qp, edges 1-3 with this macroblock's
    s += ("  float q0 = floor( ( mh0.y + nh0.y + 1 ) * 0.5 );\n"
          "  float4 la0 = TA[Ix( q0 + mh1.y )], la1 = TA[Ix( mh0.y + mh1.y )];\n"
          "  float lb0 = TB[Ix( q0 + mh1.x )].x, lb1 = TB[Ix( mh0.y + mh1.x )].x;\n")
    for e in range(4):
        k = 0 if e == 0 else 1
        s += "  float ok%d = %s * ( la%d.x > 0 ? 1 : 0 ) * ( lb%d > 0 ? 1 : 0 );\n" % (e, on[e], k, k)
        for r in range(2):
            s += "  float t%d_%d = ok%d > 0.5 ? ( bs%d_%d > 3.5 ? 255 : Tc( la%d, bs%d_%d ) + 1 ) : 0;\n" % (
                r, e, e, r, e, k, r, e)
    s += ("  float step = ( ( mx + my ) * 2 + %d ) * R.z;\n"
          "  float4 real = float4( 0, 0, my, mx );\n") % d
    for r in range(2):
        a = ["t%d_%d > 0 ? %s : 0" % (r, e, "la0.x" if e == 0 else "la1.x") for e in range(4)]
        b = ["t%d_%d > 0 ? %s : 0" % (r, e, "lb0" if e == 0 else "lb1") for e in range(4)]
        s += "  float4 ja%d = float4( %s );\n" % (r, ", ".join(reversed(a)))
        s += "  float4 jb%d = float4( %s );\n" % (r, ", ".join(reversed(b)))
        s += "  float4 jt%d = float4( t%d_3, t%d_2, t%d_1, t%d_0 );\n" % (r, r, r, r, r)
        s += "  float part%d = 2 * s + %d, slot%d = step + ( my * 4 + part%d ) * 4;\n" % (r, r, r, r)
        s += "  float ln%d = W.y + slot%d;\n" % (r, r)
        s += "  float4 jpn%d = real + float4( 0, part%d, 0, 0 );\n" % (r, r)
        s += export("ln%d" % r, ["ja%d" % r, "jb%d" % r, "jt%d" % r, "jpn%d" % r])
    # chroma: luma edges 0 and 2; lanes 0, 1 from 4x4 segment 0 of the pair, lanes 2, 3 from segment 1
    for p, (qm, qn) in enumerate([("mh0.x", "nh0.x"), ("mh1.w", "nh1.w")]):
        s += "  float cq%d = floor( ( %s + %s + 1 ) * 0.5 );\n" % (p, qm, qn)
        s += "  float4 ca%d_0 = TA[Ix( cq%d + mh1.y )], ca%d_1 = TA[Ix( %s + mh1.y )];\n" % (p, p, p, qm)
        s += "  float cb%d_0 = TB[Ix( cq%d + mh1.x )].x, cb%d_1 = TB[Ix( %s + mh1.x )].x;\n" % (p, p, p, qm)
        for ce in range(2):
            e = 2 * ce
            s += "  float cok%d_%d = %s * ( ca%d_%d.x > 0 ? 1 : 0 ) * ( cb%d_%d > 0 ? 1 : 0 );\n" % (
                p, ce, on[e], p, ce, p, ce)
            for r in range(2):
                s += ("  float cv%d_%d_%d = cok%d_%d > 0.5 ? ( bs%d_%d > 3.5 ? 255 : max( Tc( ca%d_%d, bs%d_%d ) + 1, 0 ) )"
                      " : 0;\n") % (p, ce, r, p, ce, r, e, p, ce, r, e)
            s += "  float cany%d_%d = max( cv%d_%d_0, cv%d_%d_1 ) > 0 ? 1 : 0;\n" % (p, ce, p, ce, p, ce)
        s += ("  float4 cja%d = float4( cb%d_1 * cany%d_1, cb%d_0 * cany%d_0, ca%d_1.x * cany%d_1, ca%d_0.x * cany%d_0 );\n"
              % (p, p, p, p, p, p, p, p, p))
        for ce, nm in enumerate(["cjb", "cjt"]):
            s += "  float4 %s%d = float4( cv%d_%d_1, cv%d_%d_1, cv%d_%d_0, cv%d_%d_0 );\n" % (
                nm, p, p, ce, p, ce, p, ce, p, ce)
        s += "  float4 cjp%d = real + float4( 0, %d + s, 0, 0 );\n" % (p, 2 * p)
        s += "  float cl%d = W.w + step + ( my * 4 + %d + s ) * 4;\n" % (p, 2 * p)
        s += export("cl%d" % p, ["cja%d" % p, "cjb%d" % p, "cjt%d" % p, "cjp%d" % p])
    return s + "}\n"


def fixed(name, strong=None):
    """The deblocking shader <name>.hlsl for the fixed step slots of the edge pass: the job's position comes from
    the vertex index (slot = row * 4 + part from the step's first row W.y, wave S.x), so the pixel fetches do not
    wait for the job fetch. strong = (normal call, strong call): edge 0 takes the strong filter when its tc is
    255, so one list holds both kinds of luma job."""
    src = open(os.path.join(OUT, name + ".hlsl")).read()
    old = " vfetch jT, jn, position2\n vfetch jP, jn, position3 };\n"
    assert old in src
    src = src.replace(old, " vfetch jT, jn, position2 };\n"
                      "  float yy = floor( ( index + 0.5 ) * 0.25 ) + W.y;\n"
                      "  jP = float4( 0, index + W.y * 4 - yy * 4, yy, S.x - yy );\n")
    src = src.replace("float4 K01 : register( c2 );\n", "float4 K01 : register( c2 );\nfloat4 S : register( c4 );\n", 1)
    if strong:
        assert strong[0] in src
        src = src.replace(strong[0], "if ( jT.w > 254.5 ) {\n    %s\n  } else {\n    %s\n  }" % (strong[1], strong[0]))
    # All pixel fetches (and the addresses they use, own + constant) before the first filter, then the job fetch,
    # so they go out together instead of one group per edge with a wait in between.
    lines = src.split("\n")
    fetch, other, first, job = [], [], None, []
    i = 0
    while i < len(lines):
        ln = lines[i]
        if ln.startswith("  asm { vfetch jA"):
            job, i = lines[i:i + 3], i + 3
            continue
        if re.match(r"^  float4 (\w+);$", ln) and i + 1 < len(lines) and lines[i + 1].startswith("  asm { vfetch "):
            first = len(other) if first is None else first
            fetch += [ln, lines[i + 1]]
            i += 2
            continue
        if re.match(r"^  float (idx\d+|own\d+) = own \+ -?\d+;$", ln):
            fetch.insert(0, ln)
        else:
            other.append(ln)
        i += 1
    return "\n".join(other[:first] + fetch + job + other[first:])


def luma_v_rows():
    """Vertical luma edges, one work item per pixel row of a job (4 items per job slot): the filters run on scalars
    straight from the fetched row elements, so the 4x4 transposes of db_luma_vm (about 40 % of its instructions)
    go away. Same jobs, slots and constants as db_luma_vm; the filter functions are db_luma_v's on floats."""
    src = open(os.path.join(OUT, "db_luma_v.hlsl")).read()
    head = src[:src.index("[maxtempreg")]
    regs, funcs = head.split("#define", 1)
    s = regs + "float4 S : register( c4 );\n#define" + funcs.replace("float4", "float")
    s += """void main( int index : INDEX )
{
  float jq = floor( ( index + 0.5 ) * 0.25 ), r = index - 4 * jq, jn = jq + W.x;
  float yy = floor( ( jq + 0.5 ) * 0.25 ) + W.y;
  float part = jq + W.y * 4 - yy * 4, my = yy, mx = S.x - yy;
  float own = W.z + ( ( mx + my ) * 68 + my ) * 64 + part * 4 + r;
  float adL = own - 4304, adB = own + 16, adC = own + 32, adD = own + 48;
  float4 pxL, pxA, pxB, pxC, pxD, jA, jB, jT;
  asm { vfetch pxL, adL, texcoord0
 vfetch pxA, own, texcoord0
 vfetch pxB, adB, texcoord0
 vfetch pxC, adC, texcoord0
 vfetch pxD, adD, texcoord0
 vfetch jA, jn, position0
 vfetch jB, jn, position1
 vfetch jT, jn, position2 };
"""
    els = ["pxL", "pxA", "pxB", "pxC", "pxD"]
    for k in range(20):
        s += "  float col%d = %s.%s;\n" % (k, els[k // 4], "wzyx"[k % 4])
    s += ("  if ( jT.w > 254.5 ) {\n    EdgeS( col0, col1, col2, col3, col4, col5, col6, col7, jA.w, jB.w );\n  } else {\n"
          "    EdgeN( col1, col2, col3, col4, col5, col6, jA.w, jB.w, jT.w );\n  }\n"
          "  EdgeN( col5, col6, col7, col8, col9, col10, jA.z, jB.z, jT.z );\n"
          "  EdgeN( col9, col10, col11, col12, col13, col14, jA.y, jB.y, jT.y );\n"
          "  EdgeN( col13, col14, col15, col16, col17, col18, jA.x, jB.x, jT.x );\n")
    for k, idx in enumerate(["adL", "own", "adB", "adC", "adD"]):
        s += "  float4 wo%d = float4( col%d, col%d, col%d, col%d );\n" % (k, 4 * k + 3, 4 * k + 2, 4 * k + 1, 4 * k)
        s += "  asm { alloc export=1\n mad eA, %s, K01, ExportBase\n mov eM0, wo%d\n };\n" % (idx, k)
    return s + "}\n"


def chroma_v_rows():
    """Vertical chroma edges, one work item per pixel row of a job, scalar like luma_v_rows (no 4x4 transposes).
    Same jobs and constants as db_chroma_vm; the per-lane tc of the job is picked by the row."""
    src = open(os.path.join(OUT, "db_chroma_v.hlsl")).read()
    head = src[:src.index("void main")]
    regs, funcs = head.split("#define", 1)
    s = regs + "float4 S : register( c4 );\n#define" + funcs.replace("float4", "float")
    s += """void main( int index : INDEX )
{
  float jq = floor( ( index + 0.5 ) * 0.25 ), r = index - 4 * jq, jn = jq + W.x;
  float yy = floor( ( jq + 0.5 ) * 0.25 ) + W.y;
  float part = jq + W.y * 4 - yy * 4, my = yy, mx = S.x - yy;
  float plane = floor( part * 0.5 ), sub = part - 2 * plane;
  float mb = W.z + plane * W.w + ( ( mx + my ) * 68 + my ) * 16;
  float adB = mb + sub * 4 + r, adA = adB - 1080, adC = adB + 8;
  float4 pxA, pxB, pxC, jA, jB, jT;
  asm { vfetch pxA, adA, texcoord0
 vfetch pxB, adB, texcoord0
 vfetch pxC, adC, texcoord0
 vfetch jA, jn, position0
 vfetch jB, jn, position1
 vfetch jT, jn, position2 };
  float4 sel = float4( r < 0.5 ? 1 : 0, abs( r - 1 ) < 0.5 ? 1 : 0, abs( r - 2 ) < 0.5 ? 1 : 0, r > 2.5 ? 1 : 0 );
  float t0 = dot( jB.wzyx, sel ), t1 = dot( jT.wzyx, sel );
  float col2 = pxA.y, col3 = pxA.x, col4 = pxB.w, col5 = pxB.z, col6 = pxB.y, col7 = pxB.x, col8 = pxC.w, col9 = pxC.z;
  CEdge( col2, col3, col4, col5, jA.w, jA.y, t0 );
  CEdge( col6, col7, col8, col9, jA.z, jA.x, t1 );
  float4 woA = float4( col3, pxA.y, pxA.z, pxA.w ), woB = float4( col7, col6, col5, col4 ), woC = float4( pxC.x, pxC.y, col9, col8 );
  asm { alloc export=1
 mad eA, adA, K01, ExportBase
 mov eM0, woA
 };
  asm { alloc export=1
 mad eA, adB, K01, ExportBase
 mov eM0, woB
 };
  asm { alloc export=1
 mad eA, adC, K01, ExportBase
 mov eM0, woC
 };
}
"""
    return s



def main():
    derived = {"db_luma_vm": fixed("db_luma_v", ("EdgeN( col1, col2, col3, col4, col5, col6, jA.w, jB.w, jT.w );",
                                                         "EdgeS( col0, col1, col2, col3, col4, col5, col6, col7, jA.w, jB.w );")),
               "db_luma_hm": fixed("db_luma_h", ("EdgeN( tp1, tp2, tp3, rw0, rw1, rw2, jA.w, jB.w, jT.w );",
                                                         "EdgeS( tp0, tp1, tp2, tp3, rw0, rw1, rw2, rw3, jA.w, jB.w );")),
               "db_chroma_vm": fixed("db_chroma_v"), "db_chroma_hm": fixed("db_chroma_h")}
    shaders = {"gd_tile_luma": luma(True), "gd_detile_luma": luma(False),
               "gd_tile_chroma": chroma(True), "gd_detile_chroma": chroma(False),
               "db_edges_v": edges(0), "db_edges_h": edges(1), "db_luma_vr": luma_v_rows(), "db_chroma_vr": chroma_v_rows()}
    shaders.update(derived)
    for name, src in shaders.items():
        with open(os.path.join(OUT, name + ".hlsl"), "w", newline="\n") as f:
            f.write(src)
        r = subprocess.run([FXC, "/nologo", "/T", "vs_3_0", "/Vn", "g_vs_" + name, "/Fh", name + ".h", name + ".hlsl"],
                           cwd=OUT, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-2000:], r.stderr[-2000:])
            sys.exit("fxc failed: " + name)
        print("ok", name)


if __name__ == "__main__":
    main()
