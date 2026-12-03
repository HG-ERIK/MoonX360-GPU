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
float4 Row4( float x, float y ) { return float4( P( x, y ), P( x + 1, y ), P( x + 2, y ), P( x + 3, y ) ); }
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
  float jq4 = floor( index * 0.25 ), sub = index - 4 * jq4, jn = jq4 + W.x;
  float4 jq;
  asm { vfetch jq, jn, position0 };
  float qx = jq.x + B( sub, 1 ) * 16, qy = jq.y + B( sub, 2 ) * 16;
  float quad = B( jq.w, 1 ) + 2 * B( jq.w, 2 ), blk = 4 * quad + sub;
  float pw = sub < 1.5 ? ( sub < 0.5 ? 4 : 8 ) : ( sub < 2.5 ? 16 : 32 ), has = B( jq.w, pw );
  float xi = floor( qx / 4 ), yi = floor( qy / 4 ), fx = qx - 4 * xi, fy = qy - 4 * yi;
  float x = xi, y = yi, hx = fx == 3 ? 1 : 0, hy = fy == 3 ? 1 : 0;
  float4 px0, px1, px2, px3;
  float4 B0 = HSum( x, y - 2 ), B1 = HSum( x, y - 1 ), B2 = HSum( x, y ), B3 = HSum( x, y + 1 ), B4 = HSum( x, y + 2 );
  float4 B5 = HSum( x, y + 3 ), B6 = HSum( x, y + 4 ), B7 = HSum( x, y + 5 ), B8 = HSum( x, y + 6 );
  float4 R0 = Row4( x + hx, y - 2 ), R1 = Row4( x + hx, y - 1 ), R2 = Row4( x + hx, y ), R3 = Row4( x + hx, y + 1 ), R4 = Row4( x + hx, y + 2 );
  float4 R5 = Row4( x + hx, y + 3 ), R6 = Row4( x + hx, y + 4 ), R7 = Row4( x + hx, y + 5 ), R8 = Row4( x + hx, y + 6 );
  px0 = Avg4( Half( Tap6v( R0, R1, R2, R3, R4, R5 ) ), J( B0, B1, B2, B3, B4, B5 ) );
  px1 = Avg4( Half( Tap6v( R1, R2, R3, R4, R5, R6 ) ), J( B1, B2, B3, B4, B5, B6 ) );
  px2 = Avg4( Half( Tap6v( R2, R3, R4, R5, R6, R7 ) ), J( B2, B3, B4, B5, B6, B7 ) );
  px3 = Avg4( Half( Tap6v( R3, R4, R5, R6, R7, R8 ) ), J( B3, B4, B5, B6, B7, B8 ) );
  float mb = jq.z;
  float rb = W.y + mb * 96 + blk * 4;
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
  float bx = B( blk, 1 ) + 2 * B( blk, 4 ), by = B( blk, 2 ) + 2 * floor( blk / 8 );
  float dest = W.z + ( ( mx + my ) * 68 + my ) * 64 + bx * 16 + by * 4;
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
}
