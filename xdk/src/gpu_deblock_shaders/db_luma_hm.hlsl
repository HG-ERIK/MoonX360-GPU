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
  float own = W.z + ( ( jP.w + jP.z ) * 68 + jP.z ) * 64 + jP.y * 16, top = own - 4404, top1 = top + 1;
  float own12 = own + 12;
  float own8 = own + 8;
  float own4 = own + 4;
  float own0 = own + 0;
  float4 tp0;
  asm { vfetch tp0, top, normal0 };
  float4 tp1;
  asm { vfetch tp1, top, normal1 };
  float4 tp2;
  asm { vfetch tp2, top, normal2 };
  float4 tp3;
  asm { vfetch tp3, top, normal3 };
  float4 rw0;
  asm { vfetch rw0, own0, texcoord0 };
  float4 rw1;
  asm { vfetch rw1, own0, texcoord1 };
  float4 rw2;
  asm { vfetch rw2, own0, texcoord2 };
  float4 rw3;
  asm { vfetch rw3, own0, texcoord3 };
  float4 rw4;
  asm { vfetch rw4, own4, texcoord0 };
  float4 rw5;
  asm { vfetch rw5, own4, texcoord1 };
  float4 rw6;
  asm { vfetch rw6, own4, texcoord2 };
  float4 rw7;
  asm { vfetch rw7, own4, texcoord3 };
  float4 rw8;
  asm { vfetch rw8, own8, texcoord0 };
  float4 rw9;
  asm { vfetch rw9, own8, texcoord1 };
  float4 rw10;
  asm { vfetch rw10, own8, texcoord2 };
  float4 rw11;
  asm { vfetch rw11, own8, texcoord3 };
  float4 rw12;
  asm { vfetch rw12, own12, texcoord0 };
  float4 rw13;
  asm { vfetch rw13, own12, texcoord1 };
  float4 rw14;
  asm { vfetch rw14, own12, texcoord2 };
  float4 rw15;
  asm { vfetch rw15, own12, texcoord3 };
  asm { vfetch jA, jn, position0
 vfetch jB, jn, position1
 vfetch jT, jn, position2 };
  if ( jT.w > 254.5 ) {
    EdgeS( tp0, tp1, tp2, tp3, rw0, rw1, rw2, rw3, jA.w, jB.w );
  } else {
    EdgeN( tp1, tp2, tp3, rw0, rw1, rw2, jA.w, jB.w, jT.w );
  }
  asm { alloc export=2
 mad eA, top1, K01, ExportBase
 mov eM0, tp1
 mov eM1, tp2
 mov eM2, tp3
 };
  EdgeN( rw1, rw2, rw3, rw4, rw5, rw6, jA.z, jB.z, jT.z );
  asm { alloc export=2
 mad eA, own0, K01, ExportBase
 mov eM0, rw0
 mov eM1, rw1
 mov eM2, rw2
 mov eM3, rw3
 };
  EdgeN( rw5, rw6, rw7, rw8, rw9, rw10, jA.y, jB.y, jT.y );
  asm { alloc export=2
 mad eA, own4, K01, ExportBase
 mov eM0, rw4
 mov eM1, rw5
 mov eM2, rw6
 mov eM3, rw7
 };
  EdgeN( rw9, rw10, rw11, rw12, rw13, rw14, jA.x, jB.x, jT.x );
  asm { alloc export=2
 mad eA, own8, K01, ExportBase
 mov eM0, rw8
 mov eM1, rw9
 mov eM2, rw10
 mov eM3, rw11
 };
  asm { alloc export=2
 mad eA, own12, K01, ExportBase
 mov eM0, rw12
 mov eM1, rw13
 mov eM2, rw14
 };
}
