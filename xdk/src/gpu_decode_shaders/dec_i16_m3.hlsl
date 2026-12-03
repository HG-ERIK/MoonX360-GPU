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
  float i_eL0 = TileL( X0 - 1, Y0 + 0 );
  float4 eL0;
  asm { vfetch eL0, i_eL0, texcoord0 };
  float L0 = eL0.x;
  float i_eL1 = TileL( X0 - 1, Y0 + 1 );
  float4 eL1;
  asm { vfetch eL1, i_eL1, texcoord0 };
  float L1 = eL1.x;
  float i_eL2 = TileL( X0 - 1, Y0 + 2 );
  float4 eL2;
  asm { vfetch eL2, i_eL2, texcoord0 };
  float L2 = eL2.x;
  float i_eL3 = TileL( X0 - 1, Y0 + 3 );
  float4 eL3;
  asm { vfetch eL3, i_eL3, texcoord0 };
  float L3 = eL3.x;
  float i_eL4 = TileL( X0 - 1, Y0 + 4 );
  float4 eL4;
  asm { vfetch eL4, i_eL4, texcoord0 };
  float L4 = eL4.x;
  float i_eL5 = TileL( X0 - 1, Y0 + 5 );
  float4 eL5;
  asm { vfetch eL5, i_eL5, texcoord0 };
  float L5 = eL5.x;
  float i_eL6 = TileL( X0 - 1, Y0 + 6 );
  float4 eL6;
  asm { vfetch eL6, i_eL6, texcoord0 };
  float L6 = eL6.x;
  float i_eL7 = TileL( X0 - 1, Y0 + 7 );
  float4 eL7;
  asm { vfetch eL7, i_eL7, texcoord0 };
  float L7 = eL7.x;
  float i_eL8 = TileL( X0 - 1, Y0 + 8 );
  float4 eL8;
  asm { vfetch eL8, i_eL8, texcoord0 };
  float L8 = eL8.x;
  float i_eL9 = TileL( X0 - 1, Y0 + 9 );
  float4 eL9;
  asm { vfetch eL9, i_eL9, texcoord0 };
  float L9 = eL9.x;
  float i_eL10 = TileL( X0 - 1, Y0 + 10 );
  float4 eL10;
  asm { vfetch eL10, i_eL10, texcoord0 };
  float L10 = eL10.x;
  float i_eL11 = TileL( X0 - 1, Y0 + 11 );
  float4 eL11;
  asm { vfetch eL11, i_eL11, texcoord0 };
  float L11 = eL11.x;
  float i_eL12 = TileL( X0 - 1, Y0 + 12 );
  float4 eL12;
  asm { vfetch eL12, i_eL12, texcoord0 };
  float L12 = eL12.x;
  float i_eL13 = TileL( X0 - 1, Y0 + 13 );
  float4 eL13;
  asm { vfetch eL13, i_eL13, texcoord0 };
  float L13 = eL13.x;
  float i_eL14 = TileL( X0 - 1, Y0 + 14 );
  float4 eL14;
  asm { vfetch eL14, i_eL14, texcoord0 };
  float L14 = eL14.x;
  float i_eL15 = TileL( X0 - 1, Y0 + 15 );
  float4 eL15;
  asm { vfetch eL15, i_eL15, texcoord0 };
  float L15 = eL15.x;
  float i_eTL = TileL( X0 - 1, Y0 - 1 );
  float4 eTL;
  asm { vfetch eTL, i_eTL, texcoord0 };
  float TL = eTL.x;
  float Hs = 1 * ( T8 - T6 ) + 2 * ( T9 - T5 ) + 3 * ( T10 - T4 ) + 4 * ( T11 - T3 ) + 5 * ( T12 - T2 ) + 6 * ( T13 - T1 ) + 7 * ( T14 - T0 ) + 8 * ( T15 - TL );
  float Vs = 1 * ( L8 - L6 ) + 2 * ( L9 - L5 ) + 3 * ( L10 - L4 ) + 4 * ( L11 - L3 ) + 5 * ( L12 - L2 ) + 6 * ( L13 - L1 ) + 7 * ( L14 - L0 ) + 8 * ( L15 - TL );
  Hs = floor( ( 5 * Hs + 32 ) / 64 ); Vs = floor( ( 5 * Vs + 32 ) / 64 );
  float a = 16 * ( L15 + T15 + 1 ) - 7 * ( Vs + Hs );
  {
    float4 px0 = float4( clamp( floor( ( a + Hs * ( bx * 4 + 0 ) + Vs * ( by * 4 + 0 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 1 ) + Vs * ( by * 4 + 0 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 2 ) + Vs * ( by * 4 + 0 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 3 ) + Vs * ( by * 4 + 0 ) ) / 32 ), 0, 255 ) );
    float4 px1 = float4( clamp( floor( ( a + Hs * ( bx * 4 + 0 ) + Vs * ( by * 4 + 1 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 1 ) + Vs * ( by * 4 + 1 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 2 ) + Vs * ( by * 4 + 1 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 3 ) + Vs * ( by * 4 + 1 ) ) / 32 ), 0, 255 ) );
    float4 px2 = float4( clamp( floor( ( a + Hs * ( bx * 4 + 0 ) + Vs * ( by * 4 + 2 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 1 ) + Vs * ( by * 4 + 2 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 2 ) + Vs * ( by * 4 + 2 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 3 ) + Vs * ( by * 4 + 2 ) ) / 32 ), 0, 255 ) );
    float4 px3 = float4( clamp( floor( ( a + Hs * ( bx * 4 + 0 ) + Vs * ( by * 4 + 3 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 1 ) + Vs * ( by * 4 + 3 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 2 ) + Vs * ( by * 4 + 3 ) ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * ( bx * 4 + 3 ) + Vs * ( by * 4 + 3 ) ) / 32 ), 0, 255 ) );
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
