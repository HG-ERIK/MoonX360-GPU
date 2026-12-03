float4 ExportBase : register( c0 );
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
float4 C2x2( float X, float Y )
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
  float ri0 = rb + 0;
  float4 cv0;
  asm { vfetch cv0, ri0, normal0 };
  float ri1 = rb + 1;
  float4 cv1;
  asm { vfetch cv1, ri1, normal0 };
  float ri2 = rb + 2;
  float4 cv2;
  asm { vfetch cv2, ri2, normal0 };
  float ri3 = rb + 3;
  float4 cv3;
  asm { vfetch cv3, ri3, normal0 };
  px0 = clamp( px0 + float4( cv0.x, cv1.x, cv2.x, cv3.x ) * has, 0, 255 );
  px1 = clamp( px1 + float4( cv0.y, cv1.y, cv2.y, cv3.y ) * has, 0, 255 );
  px2 = clamp( px2 + float4( cv0.z, cv1.z, cv2.z, cv3.z ) * has, 0, 255 );
  px3 = clamp( px3 + float4( cv0.w, cv1.w, cv2.w, cv3.w ) * has, 0, 255 );
  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;
  float dest = W.z + ( ( mx + my ) * 68 + my ) * 16 + B( quad, 1 ) * 8 + floor( quad / 2 ) * 4;
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
}
