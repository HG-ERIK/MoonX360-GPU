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
  float b = jq.y, mask = jq.z, htl = B( jq.w, 1 ), htr = B( jq.w, 2 );
  float X0 = mx * 16 + B( b, 1 ) * 8, Y0 = my * 16 + floor( b / 2 ) * 8;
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
  float i_eTL = TileL( X0 - 1, Y0 - 1 );
  float4 eTL;
  asm { vfetch eTL, i_eTL, texcoord0 };
  float TL = eTL.x;
  float l0 = floor( ( ( htl > 0.5 ? TL : L0 ) + 2 * L0 + L1 + 2 ) / 4 );
  float l1 = floor( ( L0 + 2 * L1 + L2 + 2 ) / 4 );
  float l2 = floor( ( L1 + 2 * L2 + L3 + 2 ) / 4 );
  float l3 = floor( ( L2 + 2 * L3 + L4 + 2 ) / 4 );
  float l4 = floor( ( L3 + 2 * L4 + L5 + 2 ) / 4 );
  float l5 = floor( ( L4 + 2 * L5 + L6 + 2 ) / 4 );
  float l6 = floor( ( L5 + 2 * L6 + L7 + 2 ) / 4 );
  float l7 = floor( ( L6 + 3 * L7 + 2 ) / 4 );
  float t0 = floor( ( ( htl > 0.5 ? TL : T0 ) + 2 * T0 + T1 + 2 ) / 4 );
  float t1 = floor( ( T0 + 2 * T1 + T2 + 2 ) / 4 );
  float t2 = floor( ( T1 + 2 * T2 + T3 + 2 ) / 4 );
  float t3 = floor( ( T2 + 2 * T3 + T4 + 2 ) / 4 );
  float t4 = floor( ( T3 + 2 * T4 + T5 + 2 ) / 4 );
  float t5 = floor( ( T4 + 2 * T5 + T6 + 2 ) / 4 );
  float t6 = floor( ( T5 + 2 * T6 + T7 + 2 ) / 4 );
  float t7 = floor( ( ( htr > 0.5 ? T8 : T7 ) + 2 * T7 + T6 + 2 ) / 4 );
  float t8 = htr > 0.5 ? floor( ( T7 + 2 * T8 + T9 + 2 ) / 4 ) : T7;
  float t9 = htr > 0.5 ? floor( ( T8 + 2 * T9 + T10 + 2 ) / 4 ) : T7;
  float t10 = htr > 0.5 ? floor( ( T9 + 2 * T10 + T11 + 2 ) / 4 ) : T7;
  float t11 = htr > 0.5 ? floor( ( T10 + 2 * T11 + T12 + 2 ) / 4 ) : T7;
  float t12 = htr > 0.5 ? floor( ( T11 + 2 * T12 + T13 + 2 ) / 4 ) : T7;
  float t13 = htr > 0.5 ? floor( ( T12 + 2 * T13 + T14 + 2 ) / 4 ) : T7;
  float t14 = htr > 0.5 ? floor( ( T13 + 2 * T14 + T15 + 2 ) / 4 ) : T7;
  float t15 = htr > 0.5 ? floor( ( T14 + 3 * T15 + 2 ) / 4 ) : T7;
  float lt = floor( ( L0 + 2 * TL + T0 + 2 ) / 4 );
  {
    float4 px0 = float4( floor( ( t0 + 2*t1 + t2 + 2 ) / 4 ), floor( ( t1 + 2*t2 + t3 + 2 ) / 4 ), floor( ( t2 + 2*t3 + t4 + 2 ) / 4 ), floor( ( t3 + 2*t4 + t5 + 2 ) / 4 ) );
    float4 px1 = float4( floor( ( t1 + 2*t2 + t3 + 2 ) / 4 ), floor( ( t2 + 2*t3 + t4 + 2 ) / 4 ), floor( ( t3 + 2*t4 + t5 + 2 ) / 4 ), floor( ( t4 + 2*t5 + t6 + 2 ) / 4 ) );
    float4 px2 = float4( floor( ( t2 + 2*t3 + t4 + 2 ) / 4 ), floor( ( t3 + 2*t4 + t5 + 2 ) / 4 ), floor( ( t4 + 2*t5 + t6 + 2 ) / 4 ), floor( ( t5 + 2*t6 + t7 + 2 ) / 4 ) );
    float4 px3 = float4( floor( ( t3 + 2*t4 + t5 + 2 ) / 4 ), floor( ( t4 + 2*t5 + t6 + 2 ) / 4 ), floor( ( t5 + 2*t6 + t7 + 2 ) / 4 ), floor( ( t6 + 2*t7 + t8 + 2 ) / 4 ) );
    float rb = mb * 96 + ( 4 * b + 0 ) * 4;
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
    float dest = TileL( X0 + 0, Y0 + 0 );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
  {
    float4 px0 = float4( floor( ( t4 + 2*t5 + t6 + 2 ) / 4 ), floor( ( t5 + 2*t6 + t7 + 2 ) / 4 ), floor( ( t6 + 2*t7 + t8 + 2 ) / 4 ), floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ) );
    float4 px1 = float4( floor( ( t5 + 2*t6 + t7 + 2 ) / 4 ), floor( ( t6 + 2*t7 + t8 + 2 ) / 4 ), floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ), floor( ( t8 + 2*t9 + t10 + 2 ) / 4 ) );
    float4 px2 = float4( floor( ( t6 + 2*t7 + t8 + 2 ) / 4 ), floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ), floor( ( t8 + 2*t9 + t10 + 2 ) / 4 ), floor( ( t9 + 2*t10 + t11 + 2 ) / 4 ) );
    float4 px3 = float4( floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ), floor( ( t8 + 2*t9 + t10 + 2 ) / 4 ), floor( ( t9 + 2*t10 + t11 + 2 ) / 4 ), floor( ( t10 + 2*t11 + t12 + 2 ) / 4 ) );
    float rb = mb * 96 + ( 4 * b + 1 ) * 4;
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
    float dest = TileL( X0 + 4, Y0 + 0 );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
  {
    float4 px0 = float4( floor( ( t4 + 2*t5 + t6 + 2 ) / 4 ), floor( ( t5 + 2*t6 + t7 + 2 ) / 4 ), floor( ( t6 + 2*t7 + t8 + 2 ) / 4 ), floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ) );
    float4 px1 = float4( floor( ( t5 + 2*t6 + t7 + 2 ) / 4 ), floor( ( t6 + 2*t7 + t8 + 2 ) / 4 ), floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ), floor( ( t8 + 2*t9 + t10 + 2 ) / 4 ) );
    float4 px2 = float4( floor( ( t6 + 2*t7 + t8 + 2 ) / 4 ), floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ), floor( ( t8 + 2*t9 + t10 + 2 ) / 4 ), floor( ( t9 + 2*t10 + t11 + 2 ) / 4 ) );
    float4 px3 = float4( floor( ( t7 + 2*t8 + t9 + 2 ) / 4 ), floor( ( t8 + 2*t9 + t10 + 2 ) / 4 ), floor( ( t9 + 2*t10 + t11 + 2 ) / 4 ), floor( ( t10 + 2*t11 + t12 + 2 ) / 4 ) );
    float rb = mb * 96 + ( 4 * b + 2 ) * 4;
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
    float dest = TileL( X0 + 0, Y0 + 4 );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
  {
    float4 px0 = float4( floor( ( t8 + 2*t9 + t10 + 2 ) / 4 ), floor( ( t9 + 2*t10 + t11 + 2 ) / 4 ), floor( ( t10 + 2*t11 + t12 + 2 ) / 4 ), floor( ( t11 + 2*t12 + t13 + 2 ) / 4 ) );
    float4 px1 = float4( floor( ( t9 + 2*t10 + t11 + 2 ) / 4 ), floor( ( t10 + 2*t11 + t12 + 2 ) / 4 ), floor( ( t11 + 2*t12 + t13 + 2 ) / 4 ), floor( ( t12 + 2*t13 + t14 + 2 ) / 4 ) );
    float4 px2 = float4( floor( ( t10 + 2*t11 + t12 + 2 ) / 4 ), floor( ( t11 + 2*t12 + t13 + 2 ) / 4 ), floor( ( t12 + 2*t13 + t14 + 2 ) / 4 ), floor( ( t13 + 2*t14 + t15 + 2 ) / 4 ) );
    float4 px3 = float4( floor( ( t11 + 2*t12 + t13 + 2 ) / 4 ), floor( ( t12 + 2*t13 + t14 + 2 ) / 4 ), floor( ( t13 + 2*t14 + t15 + 2 ) / 4 ), floor( ( t14 + 3*t15 + 2 ) / 4 ) );
    float rb = mb * 96 + ( 4 * b + 3 ) * 4;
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
    float dest = TileL( X0 + 4, Y0 + 4 );
  asm { alloc export=2
 mad eA, dest, K01, ExportBase
 mov eM0, px0.wzyx
 mov eM1, px1.wzyx
 mov eM2, px2.wzyx
 mov eM3, px3.wzyx
 };
  }
}
