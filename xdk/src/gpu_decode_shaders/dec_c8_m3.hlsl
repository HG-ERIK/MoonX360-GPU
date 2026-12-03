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
  float plane = jq.y, mask = jq.z;
  float X0 = mx * 8, Y0 = my * 8;
  float i_eL0 = TileC( X0 - 1, Y0 + 0, plane );
  float4 eL0;
  asm { vfetch eL0, i_eL0, texcoord0 };
  float L0 = eL0.x;
  float i_eL1 = TileC( X0 - 1, Y0 + 1, plane );
  float4 eL1;
  asm { vfetch eL1, i_eL1, texcoord0 };
  float L1 = eL1.x;
  float i_eL2 = TileC( X0 - 1, Y0 + 2, plane );
  float4 eL2;
  asm { vfetch eL2, i_eL2, texcoord0 };
  float L2 = eL2.x;
  float i_eL3 = TileC( X0 - 1, Y0 + 3, plane );
  float4 eL3;
  asm { vfetch eL3, i_eL3, texcoord0 };
  float L3 = eL3.x;
  float i_eL4 = TileC( X0 - 1, Y0 + 4, plane );
  float4 eL4;
  asm { vfetch eL4, i_eL4, texcoord0 };
  float L4 = eL4.x;
  float i_eL5 = TileC( X0 - 1, Y0 + 5, plane );
  float4 eL5;
  asm { vfetch eL5, i_eL5, texcoord0 };
  float L5 = eL5.x;
  float i_eL6 = TileC( X0 - 1, Y0 + 6, plane );
  float4 eL6;
  asm { vfetch eL6, i_eL6, texcoord0 };
  float L6 = eL6.x;
  float i_eL7 = TileC( X0 - 1, Y0 + 7, plane );
  float4 eL7;
  asm { vfetch eL7, i_eL7, texcoord0 };
  float L7 = eL7.x;
  float i_eT0 = TileC( X0 + 0, Y0 - 1, plane );
  float4 eT0;
  asm { vfetch eT0, i_eT0, texcoord0 };
  float T0 = eT0.w;
  float T1 = eT0.z;
  float T2 = eT0.y;
  float T3 = eT0.x;
  float i_eT1 = TileC( X0 + 4, Y0 - 1, plane );
  float4 eT1;
  asm { vfetch eT1, i_eT1, texcoord0 };
  float T4 = eT1.w;
  float T5 = eT1.z;
  float T6 = eT1.y;
  float T7 = eT1.x;
  float i_eTL = TileC( X0 - 1, Y0 - 1, plane );
  float4 eTL;
  asm { vfetch eTL, i_eTL, texcoord0 };
  float TL = eTL.x;
  float Hs = 1 * ( T4 - T2 ) + 2 * ( T5 - T1 ) + 3 * ( T6 - T0 ) + 4 * ( T7 - TL );
  float Vs = 1 * ( L4 - L2 ) + 2 * ( L5 - L1 ) + 3 * ( L6 - L0 ) + 4 * ( L7 - TL );
  Hs = floor( ( 17 * Hs + 16 ) / 32 ); Vs = floor( ( 17 * Vs + 16 ) / 32 );
  float a = 16 * ( L7 + T7 + 1 ) - 3 * ( Vs + Hs );
  {
    float4 px0 = float4( clamp( floor( ( a + Hs * 0 + Vs * 0 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 0 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 0 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 0 ) / 32 ), 0, 255 ) );
    float4 px1 = float4( clamp( floor( ( a + Hs * 0 + Vs * 1 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 1 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 1 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 1 ) / 32 ), 0, 255 ) );
    float4 px2 = float4( clamp( floor( ( a + Hs * 0 + Vs * 2 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 2 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 2 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 2 ) / 32 ), 0, 255 ) );
    float4 px3 = float4( clamp( floor( ( a + Hs * 0 + Vs * 3 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 3 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 3 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 3 ) / 32 ), 0, 255 ) );
    float rb = mb * 96 + ( 16 + plane * 4 + 0 ) * 4;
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
  px0 = clamp( px0 + float4( cv0.x, cv1.x, cv2.x, cv3.x ) * B( mask, 1 ), 0, 255 );
  px1 = clamp( px1 + float4( cv0.y, cv1.y, cv2.y, cv3.y ) * B( mask, 1 ), 0, 255 );
  px2 = clamp( px2 + float4( cv0.z, cv1.z, cv2.z, cv3.z ) * B( mask, 1 ), 0, 255 );
  px3 = clamp( px3 + float4( cv0.w, cv1.w, cv2.w, cv3.w ) * B( mask, 1 ), 0, 255 );
    float dest = TileC( X0 + 0, Y0 + 0, plane );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
  {
    float4 px0 = float4( clamp( floor( ( a + Hs * 4 + Vs * 0 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 0 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 0 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 0 ) / 32 ), 0, 255 ) );
    float4 px1 = float4( clamp( floor( ( a + Hs * 4 + Vs * 1 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 1 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 1 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 1 ) / 32 ), 0, 255 ) );
    float4 px2 = float4( clamp( floor( ( a + Hs * 4 + Vs * 2 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 2 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 2 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 2 ) / 32 ), 0, 255 ) );
    float4 px3 = float4( clamp( floor( ( a + Hs * 4 + Vs * 3 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 3 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 3 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 3 ) / 32 ), 0, 255 ) );
    float rb = mb * 96 + ( 16 + plane * 4 + 1 ) * 4;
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
  px0 = clamp( px0 + float4( cv0.x, cv1.x, cv2.x, cv3.x ) * B( mask, 2 ), 0, 255 );
  px1 = clamp( px1 + float4( cv0.y, cv1.y, cv2.y, cv3.y ) * B( mask, 2 ), 0, 255 );
  px2 = clamp( px2 + float4( cv0.z, cv1.z, cv2.z, cv3.z ) * B( mask, 2 ), 0, 255 );
  px3 = clamp( px3 + float4( cv0.w, cv1.w, cv2.w, cv3.w ) * B( mask, 2 ), 0, 255 );
    float dest = TileC( X0 + 4, Y0 + 0, plane );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
  {
    float4 px0 = float4( clamp( floor( ( a + Hs * 0 + Vs * 4 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 4 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 4 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 4 ) / 32 ), 0, 255 ) );
    float4 px1 = float4( clamp( floor( ( a + Hs * 0 + Vs * 5 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 5 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 5 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 5 ) / 32 ), 0, 255 ) );
    float4 px2 = float4( clamp( floor( ( a + Hs * 0 + Vs * 6 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 6 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 6 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 6 ) / 32 ), 0, 255 ) );
    float4 px3 = float4( clamp( floor( ( a + Hs * 0 + Vs * 7 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 1 + Vs * 7 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 2 + Vs * 7 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 3 + Vs * 7 ) / 32 ), 0, 255 ) );
    float rb = mb * 96 + ( 16 + plane * 4 + 2 ) * 4;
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
  px0 = clamp( px0 + float4( cv0.x, cv1.x, cv2.x, cv3.x ) * B( mask, 4 ), 0, 255 );
  px1 = clamp( px1 + float4( cv0.y, cv1.y, cv2.y, cv3.y ) * B( mask, 4 ), 0, 255 );
  px2 = clamp( px2 + float4( cv0.z, cv1.z, cv2.z, cv3.z ) * B( mask, 4 ), 0, 255 );
  px3 = clamp( px3 + float4( cv0.w, cv1.w, cv2.w, cv3.w ) * B( mask, 4 ), 0, 255 );
    float dest = TileC( X0 + 0, Y0 + 4, plane );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
  {
    float4 px0 = float4( clamp( floor( ( a + Hs * 4 + Vs * 4 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 4 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 4 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 4 ) / 32 ), 0, 255 ) );
    float4 px1 = float4( clamp( floor( ( a + Hs * 4 + Vs * 5 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 5 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 5 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 5 ) / 32 ), 0, 255 ) );
    float4 px2 = float4( clamp( floor( ( a + Hs * 4 + Vs * 6 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 6 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 6 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 6 ) / 32 ), 0, 255 ) );
    float4 px3 = float4( clamp( floor( ( a + Hs * 4 + Vs * 7 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 5 + Vs * 7 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 6 + Vs * 7 ) / 32 ), 0, 255 ), clamp( floor( ( a + Hs * 7 + Vs * 7 ) / 32 ), 0, 255 ) );
    float rb = mb * 96 + ( 16 + plane * 4 + 3 ) * 4;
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
  px0 = clamp( px0 + float4( cv0.x, cv1.x, cv2.x, cv3.x ) * B( mask, 8 ), 0, 255 );
  px1 = clamp( px1 + float4( cv0.y, cv1.y, cv2.y, cv3.y ) * B( mask, 8 ), 0, 255 );
  px2 = clamp( px2 + float4( cv0.z, cv1.z, cv2.z, cv3.z ) * B( mask, 8 ), 0, 255 );
  px3 = clamp( px3 + float4( cv0.w, cv1.w, cv2.w, cv3.w ) * B( mask, 8 ), 0, 255 );
    float dest = TileC( X0 + 4, Y0 + 4, plane );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
}
