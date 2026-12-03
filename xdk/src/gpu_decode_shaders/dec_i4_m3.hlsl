float4 ExportBase : register( c0 );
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
  float has = jq.y >= 32 ? 1 : 0, blk = jq.y - 32 * has, htr = jq.w;
  float bx = B( blk, 1 ) + 2 * B( blk, 4 ), by = B( blk, 2 ) + 2 * floor( blk / 8 );
  float X0 = mx * 16 + bx * 4, Y0 = my * 16 + by * 4;
  float i_eL0 = TileL( X0 - 1, Y0 + 0 );
  float4 eL0;
  asm { vfetch eL0, i_eL0, texcoord0 };
  float l0 = eL0.x;
  float i_eL1 = TileL( X0 - 1, Y0 + 1 );
  float4 eL1;
  asm { vfetch eL1, i_eL1, texcoord0 };
  float l1 = eL1.x;
  float i_eL2 = TileL( X0 - 1, Y0 + 2 );
  float4 eL2;
  asm { vfetch eL2, i_eL2, texcoord0 };
  float l2 = eL2.x;
  float i_eL3 = TileL( X0 - 1, Y0 + 3 );
  float4 eL3;
  asm { vfetch eL3, i_eL3, texcoord0 };
  float l3 = eL3.x;
  float i_eT0 = TileL( X0, Y0 - 1 );
  float4 eT0;
  asm { vfetch eT0, i_eT0, texcoord0 };
  float t0 = eT0.w;
  float t1 = eT0.z;
  float t2 = eT0.y;
  float t3 = eT0.x;
  float i_eT1 = TileL( X0 + 4, Y0 - 1 );
  float4 eT1;
  asm { vfetch eT1, i_eT1, texcoord0 };
  float t4 = htr > 0.5 ? eT1.w : t3;
  float t5 = htr > 0.5 ? eT1.z : t3;
  float t6 = htr > 0.5 ? eT1.y : t3;
  float t7 = htr > 0.5 ? eT1.x : t3;
  {
    float4 px0 = float4( floor( ( t0 + t2 + 2*t1 + 2 ) / 4 ), floor( ( t1 + t3 + 2*t2 + 2 ) / 4 ), floor( ( t2 + t4 + 2*t3 + 2 ) / 4 ), floor( ( t3 + t5 + 2*t4 + 2 ) / 4 ) );
    float4 px1 = float4( floor( ( t1 + t3 + 2*t2 + 2 ) / 4 ), floor( ( t2 + t4 + 2*t3 + 2 ) / 4 ), floor( ( t3 + t5 + 2*t4 + 2 ) / 4 ), floor( ( t4 + t6 + 2*t5 + 2 ) / 4 ) );
    float4 px2 = float4( floor( ( t2 + t4 + 2*t3 + 2 ) / 4 ), floor( ( t3 + t5 + 2*t4 + 2 ) / 4 ), floor( ( t4 + t6 + 2*t5 + 2 ) / 4 ), floor( ( t5 + t7 + 2*t6 + 2 ) / 4 ) );
    float4 px3 = float4( floor( ( t3 + t5 + 2*t4 + 2 ) / 4 ), floor( ( t4 + t6 + 2*t5 + 2 ) / 4 ), floor( ( t5 + t7 + 2*t6 + 2 ) / 4 ), floor( ( t6 + 3*t7 + 2 ) / 4 ) );
    float rb = mb * 96 + ( blk ) * 4;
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
    float dest = TileL( X0, Y0 );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
}
