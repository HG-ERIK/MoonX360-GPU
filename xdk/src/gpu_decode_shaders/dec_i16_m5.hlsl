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
  float has = jq.y >= 32 ? 1 : 0, blk = jq.y - 32 * has;
  float bx = B( blk, 1 ) + 2 * B( blk, 4 ), by = B( blk, 2 ) + 2 * floor( blk / 8 );
  float X0 = mx * 16, Y0 = my * 16;
  float i_eT0 = TileL( X0 + 0, Y0 - 1 );
  float4 eT0;
  asm { vfetch eT0, i_eT0, texcoord0 };
  float T0 = eT0.w;
  float T1 = eT0.z;
  float T2 = eT0.y;
  float T3 = eT0.x;
  float i_eT1 = TileL( X0 + 4, Y0 - 1 );
  float4 eT1;
  asm { vfetch eT1, i_eT1, texcoord0 };
  float T4 = eT1.w;
  float T5 = eT1.z;
  float T6 = eT1.y;
  float T7 = eT1.x;
  float i_eT2 = TileL( X0 + 8, Y0 - 1 );
  float4 eT2;
  asm { vfetch eT2, i_eT2, texcoord0 };
  float T8 = eT2.w;
  float T9 = eT2.z;
  float T10 = eT2.y;
  float T11 = eT2.x;
  float i_eT3 = TileL( X0 + 12, Y0 - 1 );
  float4 eT3;
  asm { vfetch eT3, i_eT3, texcoord0 };
  float T12 = eT3.w;
  float T13 = eT3.z;
  float T14 = eT3.y;
  float T15 = eT3.x;
  float dc = floor( ( T0 + T1 + T2 + T3 + T4 + T5 + T6 + T7 + T8 + T9 + T10 + T11 + T12 + T13 + T14 + T15 + 8 ) / 16 );
  {
    float4 px0 = float4( dc, dc, dc, dc );
    float4 px1 = float4( dc, dc, dc, dc );
    float4 px2 = float4( dc, dc, dc, dc );
    float4 px3 = float4( dc, dc, dc, dc );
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
    float dest = TileL( X0 + bx * 4, Y0 + by * 4 );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
}
