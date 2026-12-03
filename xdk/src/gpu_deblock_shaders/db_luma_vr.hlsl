float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 S : register( c4 );
#define NORMAL \
    float tc0 = tcb - 1; \
    on = tcb > 0 ? on : 0; \
    float tc = tc0 + ap + aq; \
    float dl = clamp( floor( d * 0.5 + ( p1 - q1 ) * 0.125 + 0.5 ), -tc, tc ) * on; \
    float avg = floor( ( p0 + q0 ) * 0.5 + 0.5 ); \
    p1 += clamp( floor( ( p2 + avg ) * 0.5 ) - p1, -tc0, tc0 ) * ( ap * on ); \
    q1 += clamp( floor( ( q2 + avg ) * 0.5 ) - q1, -tc0, tc0 ) * ( aq * on ); \
    p0 = clamp( p0 + dl, 0, 255 ); q0 = clamp( q0 - dl, 0, 255 );
#define TESTS \
  float d = q0 - p0; \
  float m = min( min( alpha - abs( d ), beta - abs( p1 - p0 ) ), beta - abs( q1 - q0 ) ); \
  float on = m > 0 ? 1 : 0; \
  float ap = ( beta - abs( p2 - p0 ) ) > 0 ? 1 : 0, aq = ( beta - abs( q2 - q0 ) ) > 0 ? 1 : 0;
void EdgeN( inout float p2, inout float p1, inout float p0, inout float q0, inout float q1, inout float q2,
            float alpha, float beta, float tcb )
{
  TESTS
  NORMAL
}
void EdgeS( float p3, inout float p2, inout float p1, inout float p0, inout float q0, inout float q1,
            inout float q2, float q3, float alpha, float beta )
{
  TESTS
  float sm = ( floor( alpha * 0.25 ) + 2 - abs( d ) ) > 0 ? on : 0;
  float sp = sm * ap, sq = sm * aq;
  float t = p1 + p0 + q0, u = q1 + q0 + p0;
  float wp0 = floor( ( 2 * p1 + p0 + q1 ) * 0.25 + 0.5 ), wq0 = floor( ( 2 * q1 + q0 + p1 ) * 0.25 + 0.5 );
  float sp0 = floor( ( p2 + 2 * t + q1 ) * 0.125 + 0.5 ), sq0 = floor( ( q2 + 2 * u + p1 ) * 0.125 + 0.5 );
  float sp1 = floor( ( p2 + t ) * 0.25 + 0.5 ), sq1 = floor( ( q2 + u ) * 0.25 + 0.5 );
  float sp2 = floor( ( 2 * p3 + 3 * p2 + t ) * 0.125 + 0.5 ), sq2 = floor( ( 2 * q3 + 3 * q2 + u ) * 0.125 + 0.5 );
  p0 += on * ( wp0 - p0 ) + sp * ( sp0 - wp0 ); q0 += on * ( wq0 - q0 ) + sq * ( sq0 - wq0 );
  p1 += sp * ( sp1 - p1 ); q1 += sq * ( sq1 - q1 );
  p2 += sp * ( sp2 - p2 ); q2 += sq * ( sq2 - q2 );
}
void CEdge( float p1, inout float p0, inout float q0, float q1, float alpha, float beta, float tcl )
{
  float d = q0 - p0;
  float m = min( min( alpha - abs( d ), beta - abs( p1 - p0 ) ), beta - abs( q1 - q0 ) );
  float on = m > 0 ? ( tcl > 0 ? 1 : 0 ) : 0;
  float dl = clamp( floor( d * 0.5 + ( p1 - q1 ) * 0.125 + 0.5 ), -tcl, tcl );
  float np = clamp( p0 + dl, 0, 255 ), nq = clamp( q0 - dl, 0, 255 );
  float sp = floor( ( 2 * p1 + p0 + q1 ) * 0.25 + 0.5 ), sq = floor( ( 2 * q1 + q0 + p1 ) * 0.25 + 0.5 );
  p0 += on * ( ( tcl > 200 ? sp : np ) - p0 ); q0 += on * ( ( tcl > 200 ? sq : nq ) - q0 );
}
void main( int index : INDEX )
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
  float col0 = pxL.w;
  float col1 = pxL.z;
  float col2 = pxL.y;
  float col3 = pxL.x;
  float col4 = pxA.w;
  float col5 = pxA.z;
  float col6 = pxA.y;
  float col7 = pxA.x;
  float col8 = pxB.w;
  float col9 = pxB.z;
  float col10 = pxB.y;
  float col11 = pxB.x;
  float col12 = pxC.w;
  float col13 = pxC.z;
  float col14 = pxC.y;
  float col15 = pxC.x;
  float col16 = pxD.w;
  float col17 = pxD.z;
  float col18 = pxD.y;
  float col19 = pxD.x;
  if ( jT.w > 254.5 ) {
    EdgeS( col0, col1, col2, col3, col4, col5, col6, col7, jA.w, jB.w );
  } else {
    EdgeN( col1, col2, col3, col4, col5, col6, jA.w, jB.w, jT.w );
  }
  EdgeN( col5, col6, col7, col8, col9, col10, jA.z, jB.z, jT.z );
  EdgeN( col9, col10, col11, col12, col13, col14, jA.y, jB.y, jT.y );
  EdgeN( col13, col14, col15, col16, col17, col18, jA.x, jB.x, jT.x );
  float4 wo0 = float4( col3, col2, col1, col0 );
  asm { alloc export=1
 mad eA, adL, K01, ExportBase
 mov eM0, wo0
 };
  float4 wo1 = float4( col7, col6, col5, col4 );
  asm { alloc export=1
 mad eA, own, K01, ExportBase
 mov eM0, wo1
 };
  float4 wo2 = float4( col11, col10, col9, col8 );
  asm { alloc export=1
 mad eA, adB, K01, ExportBase
 mov eM0, wo2
 };
  float4 wo3 = float4( col15, col14, col13, col12 );
  asm { alloc export=1
 mad eA, adC, K01, ExportBase
 mov eM0, wo3
 };
  float4 wo4 = float4( col19, col18, col17, col16 );
  asm { alloc export=1
 mad eA, adD, K01, ExportBase
 mov eM0, wo4
 };
}
