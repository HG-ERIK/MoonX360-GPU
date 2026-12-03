float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 S : register( c4 );
#define NORMAL \
    float tc0 = tcb - 1; \
    on = tcb > 0 ? on : 0; \
    float4 tc = tc0 + ap + aq; \
    float4 dl = clamp( floor( d * 0.5 + ( p1 - q1 ) * 0.125 + 0.5 ), -tc, tc ) * on; \
    float4 avg = floor( ( p0 + q0 ) * 0.5 + 0.5 ); \
    p1 += clamp( floor( ( p2 + avg ) * 0.5 ) - p1, -tc0, tc0 ) * ( ap * on ); \
    q1 += clamp( floor( ( q2 + avg ) * 0.5 ) - q1, -tc0, tc0 ) * ( aq * on ); \
    p0 = clamp( p0 + dl, 0, 255 ); q0 = clamp( q0 - dl, 0, 255 );
#define TESTS \
  float4 d = q0 - p0; \
  float4 m = min( min( alpha - abs( d ), beta - abs( p1 - p0 ) ), beta - abs( q1 - q0 ) ); \
  float4 on = m > 0 ? 1 : 0; \
  float4 ap = ( beta - abs( p2 - p0 ) ) > 0 ? 1 : 0, aq = ( beta - abs( q2 - q0 ) ) > 0 ? 1 : 0;
void EdgeN( inout float4 p2, inout float4 p1, inout float4 p0, inout float4 q0, inout float4 q1, inout float4 q2,
            float alpha, float beta, float tcb )
{
  TESTS
  NORMAL
}
void EdgeS( float4 p3, inout float4 p2, inout float4 p1, inout float4 p0, inout float4 q0, inout float4 q1,
            inout float4 q2, float4 q3, float alpha, float beta )
{
  TESTS
  float4 sm = ( floor( alpha * 0.25 ) + 2 - abs( d ) ) > 0 ? on : 0;
  float4 sp = sm * ap, sq = sm * aq;
  float4 t = p1 + p0 + q0, u = q1 + q0 + p0;
  float4 wp0 = floor( ( 2 * p1 + p0 + q1 ) * 0.25 + 0.5 ), wq0 = floor( ( 2 * q1 + q0 + p1 ) * 0.25 + 0.5 );
  float4 sp0 = floor( ( p2 + 2 * t + q1 ) * 0.125 + 0.5 ), sq0 = floor( ( q2 + 2 * u + p1 ) * 0.125 + 0.5 );
  float4 sp1 = floor( ( p2 + t ) * 0.25 + 0.5 ), sq1 = floor( ( q2 + u ) * 0.25 + 0.5 );
  float4 sp2 = floor( ( 2 * p3 + 3 * p2 + t ) * 0.125 + 0.5 ), sq2 = floor( ( 2 * q3 + 3 * q2 + u ) * 0.125 + 0.5 );
  p0 += on * ( wp0 - p0 ) + sp * ( sp0 - wp0 ); q0 += on * ( wq0 - q0 ) + sq * ( sq0 - wq0 );
  p1 += sp * ( sp1 - p1 ); q1 += sq * ( sq1 - q1 );
  p2 += sp * ( sp2 - p2 ); q2 += sq * ( sq2 - q2 );
}
void CEdge( float4 p1, inout float4 p0, inout float4 q0, float4 q1, float alpha, float beta, float4 tcl )
{
  float4 d = q0 - p0;
  float4 m = min( min( alpha - abs( d ), beta - abs( p1 - p0 ) ), beta - abs( q1 - q0 ) );
  float4 on = m > 0 ? ( tcl > 0 ? 1 : 0 ) : 0;
  float4 dl = clamp( floor( d * 0.5 + ( p1 - q1 ) * 0.125 + 0.5 ), -tcl, tcl );
  float4 np = clamp( p0 + dl, 0, 255 ), nq = clamp( q0 - dl, 0, 255 );
  float4 sp = floor( ( 2 * p1 + p0 + q1 ) * 0.25 + 0.5 ), sq = floor( ( 2 * q1 + q0 + p1 ) * 0.25 + 0.5 );
  p0 += on * ( ( tcl > 200 ? sp : np ) - p0 ); q0 += on * ( ( tcl > 200 ? sq : nq ) - q0 );
}
void main( int index : INDEX )
{
  float jn = index + W.x;
  float4 jA, jB, jT, jP;
  float yy = floor( ( index + 0.5 ) * 0.25 ) + W.y;
  jP = float4( 0, index + W.y * 4 - yy * 4, yy, S.x - yy );
  float plane = floor( jP.y * 0.5 ), sub = jP.y - 2 * plane;
  float mb = W.z + plane * W.w + ( ( jP.w + jP.z ) * 68 + jP.z ) * 16;
  float idx1 = mb + sub * 4, idx0 = idx1 - 1080, idx2 = idx1 + 8;
  float4 px0_0;
  asm { vfetch px0_0, idx0, texcoord0 };
  float4 px0_1;
  asm { vfetch px0_1, idx0, texcoord1 };
  float4 px0_2;
  asm { vfetch px0_2, idx0, texcoord2 };
  float4 px0_3;
  asm { vfetch px0_3, idx0, texcoord3 };
  float4 px1_0;
  asm { vfetch px1_0, idx1, texcoord0 };
  float4 px1_1;
  asm { vfetch px1_1, idx1, texcoord1 };
  float4 px1_2;
  asm { vfetch px1_2, idx1, texcoord2 };
  float4 px1_3;
  asm { vfetch px1_3, idx1, texcoord3 };
  float4 px2_0;
  asm { vfetch px2_0, idx2, texcoord0 };
  float4 px2_1;
  asm { vfetch px2_1, idx2, texcoord1 };
  float4 px2_2;
  asm { vfetch px2_2, idx2, texcoord2 };
  float4 px2_3;
  asm { vfetch px2_3, idx2, texcoord3 };
  asm { vfetch jA, jn, position0
 vfetch jB, jn, position1
 vfetch jT, jn, position2 };
  float4 col2 = float4( px0_0.y, px0_1.y, px0_2.y, px0_3.y );
  float4 col3 = float4( px0_0.x, px0_1.x, px0_2.x, px0_3.x );
  float4 col4 = float4( px1_0.w, px1_1.w, px1_2.w, px1_3.w );
  float4 col5 = float4( px1_0.z, px1_1.z, px1_2.z, px1_3.z );
  CEdge( col2, col3, col4, col5, jA.w, jA.y, jB.wzyx );
  px0_0.x = col3.x; px1_0.w = col4.x;
  px0_1.x = col3.y; px1_1.w = col4.y;
  px0_2.x = col3.z; px1_2.w = col4.z;
  px0_3.x = col3.w; px1_3.w = col4.w;
  asm { alloc export=2
 mad eA, idx0, K01, ExportBase
 mov eM0, px0_0
 mov eM1, px0_1
 mov eM2, px0_2
 mov eM3, px0_3
 };
  float4 col6 = float4( px1_0.y, px1_1.y, px1_2.y, px1_3.y );
  float4 col7 = float4( px1_0.x, px1_1.x, px1_2.x, px1_3.x );
  float4 col8 = float4( px2_0.w, px2_1.w, px2_2.w, px2_3.w );
  float4 col9 = float4( px2_0.z, px2_1.z, px2_2.z, px2_3.z );
  CEdge( col6, col7, col8, col9, jA.z, jA.x, jT.wzyx );
  px1_0.x = col7.x; px2_0.w = col8.x;
  px1_1.x = col7.y; px2_1.w = col8.y;
  px1_2.x = col7.z; px2_2.w = col8.z;
  px1_3.x = col7.w; px2_3.w = col8.w;
  asm { alloc export=2
 mad eA, idx1, K01, ExportBase
 mov eM0, px1_0
 mov eM1, px1_1
 mov eM2, px1_2
 mov eM3, px1_3
 };
  asm { alloc export=2
 mad eA, idx2, K01, ExportBase
 mov eM0, px2_0
 mov eM1, px2_1
 mov eM2, px2_2
 mov eM3, px2_3
 };
}
