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
[maxtempreg(64)]
void main( int index : INDEX )
{
  float jn = index + W.x;
  float4 jA, jB, jT, jP;
  float yy = floor( ( index + 0.5 ) * 0.25 ) + W.y;
  jP = float4( 0, index + W.y * 4 - yy * 4, yy, S.x - yy );
  float own = W.z + ( ( jP.w + jP.z ) * 68 + jP.z ) * 64 + jP.y * 4;
  float idx4 = own + 48;
  float idx3 = own + 32;
  float idx2 = own + 16;
  float idx1 = own + 0;
  float idx0 = own + -4304;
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
  float4 px3_0;
  asm { vfetch px3_0, idx3, texcoord0 };
  float4 px3_1;
  asm { vfetch px3_1, idx3, texcoord1 };
  float4 px3_2;
  asm { vfetch px3_2, idx3, texcoord2 };
  float4 px3_3;
  asm { vfetch px3_3, idx3, texcoord3 };
  float4 px4_0;
  asm { vfetch px4_0, idx4, texcoord0 };
  float4 px4_1;
  asm { vfetch px4_1, idx4, texcoord1 };
  float4 px4_2;
  asm { vfetch px4_2, idx4, texcoord2 };
  float4 px4_3;
  asm { vfetch px4_3, idx4, texcoord3 };
  asm { vfetch jA, jn, position0
 vfetch jB, jn, position1
 vfetch jT, jn, position2 };
  float4 col0 = float4( px0_0.w, px0_1.w, px0_2.w, px0_3.w );
  float4 col1 = float4( px0_0.z, px0_1.z, px0_2.z, px0_3.z );
  float4 col2 = float4( px0_0.y, px0_1.y, px0_2.y, px0_3.y );
  float4 col3 = float4( px0_0.x, px0_1.x, px0_2.x, px0_3.x );
  float4 col4 = float4( px1_0.w, px1_1.w, px1_2.w, px1_3.w );
  float4 col5 = float4( px1_0.z, px1_1.z, px1_2.z, px1_3.z );
  float4 col6 = float4( px1_0.y, px1_1.y, px1_2.y, px1_3.y );
  float4 col7 = float4( px1_0.x, px1_1.x, px1_2.x, px1_3.x );
  if ( jT.w > 254.5 ) {
    EdgeS( col0, col1, col2, col3, col4, col5, col6, col7, jA.w, jB.w );
  } else {
    EdgeN( col1, col2, col3, col4, col5, col6, jA.w, jB.w, jT.w );
  }
  float4 out0_0 = float4( col3.x, col2.x, col1.x, col0.x );
  float4 out0_1 = float4( col3.y, col2.y, col1.y, col0.y );
  float4 out0_2 = float4( col3.z, col2.z, col1.z, col0.z );
  float4 out0_3 = float4( col3.w, col2.w, col1.w, col0.w );
  asm { alloc export=2
 mad eA, idx0, K01, ExportBase
 mov eM0, out0_0
 mov eM1, out0_1
 mov eM2, out0_2
 mov eM3, out0_3
 };
  float4 col8 = float4( px2_0.w, px2_1.w, px2_2.w, px2_3.w );
  float4 col9 = float4( px2_0.z, px2_1.z, px2_2.z, px2_3.z );
  float4 col10 = float4( px2_0.y, px2_1.y, px2_2.y, px2_3.y );
  float4 col11 = float4( px2_0.x, px2_1.x, px2_2.x, px2_3.x );
  EdgeN( col5, col6, col7, col8, col9, col10, jA.z, jB.z, jT.z );
  float4 out1_0 = float4( col7.x, col6.x, col5.x, col4.x );
  float4 out1_1 = float4( col7.y, col6.y, col5.y, col4.y );
  float4 out1_2 = float4( col7.z, col6.z, col5.z, col4.z );
  float4 out1_3 = float4( col7.w, col6.w, col5.w, col4.w );
  asm { alloc export=2
 mad eA, idx1, K01, ExportBase
 mov eM0, out1_0
 mov eM1, out1_1
 mov eM2, out1_2
 mov eM3, out1_3
 };
  float4 col12 = float4( px3_0.w, px3_1.w, px3_2.w, px3_3.w );
  float4 col13 = float4( px3_0.z, px3_1.z, px3_2.z, px3_3.z );
  float4 col14 = float4( px3_0.y, px3_1.y, px3_2.y, px3_3.y );
  float4 col15 = float4( px3_0.x, px3_1.x, px3_2.x, px3_3.x );
  EdgeN( col9, col10, col11, col12, col13, col14, jA.y, jB.y, jT.y );
  float4 out2_0 = float4( col11.x, col10.x, col9.x, col8.x );
  float4 out2_1 = float4( col11.y, col10.y, col9.y, col8.y );
  float4 out2_2 = float4( col11.z, col10.z, col9.z, col8.z );
  float4 out2_3 = float4( col11.w, col10.w, col9.w, col8.w );
  asm { alloc export=2
 mad eA, idx2, K01, ExportBase
 mov eM0, out2_0
 mov eM1, out2_1
 mov eM2, out2_2
 mov eM3, out2_3
 };
  float4 col16 = float4( px4_0.w, px4_1.w, px4_2.w, px4_3.w );
  float4 col17 = float4( px4_0.z, px4_1.z, px4_2.z, px4_3.z );
  float4 col18 = float4( px4_0.y, px4_1.y, px4_2.y, px4_3.y );
  float4 col19 = float4( px4_0.x, px4_1.x, px4_2.x, px4_3.x );
  EdgeN( col13, col14, col15, col16, col17, col18, jA.x, jB.x, jT.x );
  float4 out3_0 = float4( col15.x, col14.x, col13.x, col12.x );
  float4 out3_1 = float4( col15.y, col14.y, col13.y, col12.y );
  float4 out3_2 = float4( col15.z, col14.z, col13.z, col12.z );
  float4 out3_3 = float4( col15.w, col14.w, col13.w, col12.w );
  asm { alloc export=2
 mad eA, idx3, K01, ExportBase
 mov eM0, out3_0
 mov eM1, out3_1
 mov eM2, out3_2
 mov eM3, out3_3
 };
  float4 out4_0 = float4( col19.x, col18.x, col17.x, col16.x );
  float4 out4_1 = float4( col19.y, col18.y, col17.y, col16.y );
  float4 out4_2 = float4( col19.z, col18.z, col17.z, col16.z );
  float4 out4_3 = float4( col19.w, col18.w, col17.w, col16.w );
  asm { alloc export=2
 mad eA, idx4, K01, ExportBase
 mov eM0, out4_0
 mov eM1, out4_1
 mov eM2, out4_2
 mov eM3, out4_3
 };
}
