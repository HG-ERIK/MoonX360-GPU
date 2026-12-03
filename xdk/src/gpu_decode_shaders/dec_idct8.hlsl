float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float H( float v ) { return floor( v * 0.5 ); }
void main( int index : INDEX )
{
  float rc0 = W.x + index * 9;
  float rc1 = rc0 + 1;
  float rc2 = rc0 + 2;
  float rc3 = rc0 + 3;
  float rc4 = rc0 + 4;
  float rc5 = rc0 + 5;
  float rc6 = rc0 + 6;
  float rc7 = rc0 + 7;
  float rc8 = rc0 + 8;
  float4 hd;
  asm { vfetch hd, rc0, position0 };
  float4 f0;
  asm { vfetch f0, rc1, texcoord0 };
  float4 f1;
  asm { vfetch f1, rc1, texcoord1 };
  float4 f2;
  asm { vfetch f2, rc2, texcoord0 };
  float4 f3;
  asm { vfetch f3, rc2, texcoord1 };
  float4 f4;
  asm { vfetch f4, rc3, texcoord0 };
  float4 f5;
  asm { vfetch f5, rc3, texcoord1 };
  float4 f6;
  asm { vfetch f6, rc4, texcoord0 };
  float4 f7;
  asm { vfetch f7, rc4, texcoord1 };
  float4 f8;
  asm { vfetch f8, rc5, texcoord0 };
  float4 f9;
  asm { vfetch f9, rc5, texcoord1 };
  float4 f10;
  asm { vfetch f10, rc6, texcoord0 };
  float4 f11;
  asm { vfetch f11, rc6, texcoord1 };
  float4 f12;
  asm { vfetch f12, rc7, texcoord0 };
  float4 f13;
  asm { vfetch f13, rc7, texcoord1 };
  float4 f14;
  asm { vfetch f14, rc8, texcoord0 };
  float4 f15;
  asm { vfetch f15, rc8, texcoord1 };
  float b[64];
  b[0] = f0.x;
  b[1] = f0.y;
  b[2] = f0.z;
  b[3] = f0.w;
  b[4] = f1.x;
  b[5] = f1.y;
  b[6] = f1.z;
  b[7] = f1.w;
  b[8] = f2.x;
  b[9] = f2.y;
  b[10] = f2.z;
  b[11] = f2.w;
  b[12] = f3.x;
  b[13] = f3.y;
  b[14] = f3.z;
  b[15] = f3.w;
  b[16] = f4.x;
  b[17] = f4.y;
  b[18] = f4.z;
  b[19] = f4.w;
  b[20] = f5.x;
  b[21] = f5.y;
  b[22] = f5.z;
  b[23] = f5.w;
  b[24] = f6.x;
  b[25] = f6.y;
  b[26] = f6.z;
  b[27] = f6.w;
  b[28] = f7.x;
  b[29] = f7.y;
  b[30] = f7.z;
  b[31] = f7.w;
  b[32] = f8.x;
  b[33] = f8.y;
  b[34] = f8.z;
  b[35] = f8.w;
  b[36] = f9.x;
  b[37] = f9.y;
  b[38] = f9.z;
  b[39] = f9.w;
  b[40] = f10.x;
  b[41] = f10.y;
  b[42] = f10.z;
  b[43] = f10.w;
  b[44] = f11.x;
  b[45] = f11.y;
  b[46] = f11.z;
  b[47] = f11.w;
  b[48] = f12.x;
  b[49] = f12.y;
  b[50] = f12.z;
  b[51] = f12.w;
  b[52] = f13.x;
  b[53] = f13.y;
  b[54] = f13.z;
  b[55] = f13.w;
  b[56] = f14.x;
  b[57] = f14.y;
  b[58] = f14.z;
  b[59] = f14.w;
  b[60] = f15.x;
  b[61] = f15.y;
  b[62] = f15.z;
  b[63] = f15.w;
  b[0] += 32;
  { float a0 = b[0] + b[32], a2 = b[0] - b[32], a4 = H( b[16] ) - b[48], a6 = H( b[48] ) + b[16];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[24] + b[40] - b[56] - H( b[56] ), a3 = b[8] + b[56] - b[24] - H( b[24] );
    float a5 = -b[8] + b[56] + b[40] + H( b[40] ), a7 = b[24] + b[40] + b[8] + H( b[8] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[0] = b0 + b7;
    b[8] = b2 + b5;
    b[16] = b4 + b3;
    b[24] = b6 + b1;
    b[32] = b6 - b1;
    b[40] = b4 - b3;
    b[48] = b2 - b5;
    b[56] = b0 - b7;
  }
  { float a0 = b[1] + b[33], a2 = b[1] - b[33], a4 = H( b[17] ) - b[49], a6 = H( b[49] ) + b[17];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[25] + b[41] - b[57] - H( b[57] ), a3 = b[9] + b[57] - b[25] - H( b[25] );
    float a5 = -b[9] + b[57] + b[41] + H( b[41] ), a7 = b[25] + b[41] + b[9] + H( b[9] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[1] = b0 + b7;
    b[9] = b2 + b5;
    b[17] = b4 + b3;
    b[25] = b6 + b1;
    b[33] = b6 - b1;
    b[41] = b4 - b3;
    b[49] = b2 - b5;
    b[57] = b0 - b7;
  }
  { float a0 = b[2] + b[34], a2 = b[2] - b[34], a4 = H( b[18] ) - b[50], a6 = H( b[50] ) + b[18];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[26] + b[42] - b[58] - H( b[58] ), a3 = b[10] + b[58] - b[26] - H( b[26] );
    float a5 = -b[10] + b[58] + b[42] + H( b[42] ), a7 = b[26] + b[42] + b[10] + H( b[10] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[2] = b0 + b7;
    b[10] = b2 + b5;
    b[18] = b4 + b3;
    b[26] = b6 + b1;
    b[34] = b6 - b1;
    b[42] = b4 - b3;
    b[50] = b2 - b5;
    b[58] = b0 - b7;
  }
  { float a0 = b[3] + b[35], a2 = b[3] - b[35], a4 = H( b[19] ) - b[51], a6 = H( b[51] ) + b[19];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[27] + b[43] - b[59] - H( b[59] ), a3 = b[11] + b[59] - b[27] - H( b[27] );
    float a5 = -b[11] + b[59] + b[43] + H( b[43] ), a7 = b[27] + b[43] + b[11] + H( b[11] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[3] = b0 + b7;
    b[11] = b2 + b5;
    b[19] = b4 + b3;
    b[27] = b6 + b1;
    b[35] = b6 - b1;
    b[43] = b4 - b3;
    b[51] = b2 - b5;
    b[59] = b0 - b7;
  }
  { float a0 = b[4] + b[36], a2 = b[4] - b[36], a4 = H( b[20] ) - b[52], a6 = H( b[52] ) + b[20];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[28] + b[44] - b[60] - H( b[60] ), a3 = b[12] + b[60] - b[28] - H( b[28] );
    float a5 = -b[12] + b[60] + b[44] + H( b[44] ), a7 = b[28] + b[44] + b[12] + H( b[12] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[4] = b0 + b7;
    b[12] = b2 + b5;
    b[20] = b4 + b3;
    b[28] = b6 + b1;
    b[36] = b6 - b1;
    b[44] = b4 - b3;
    b[52] = b2 - b5;
    b[60] = b0 - b7;
  }
  { float a0 = b[5] + b[37], a2 = b[5] - b[37], a4 = H( b[21] ) - b[53], a6 = H( b[53] ) + b[21];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[29] + b[45] - b[61] - H( b[61] ), a3 = b[13] + b[61] - b[29] - H( b[29] );
    float a5 = -b[13] + b[61] + b[45] + H( b[45] ), a7 = b[29] + b[45] + b[13] + H( b[13] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[5] = b0 + b7;
    b[13] = b2 + b5;
    b[21] = b4 + b3;
    b[29] = b6 + b1;
    b[37] = b6 - b1;
    b[45] = b4 - b3;
    b[53] = b2 - b5;
    b[61] = b0 - b7;
  }
  { float a0 = b[6] + b[38], a2 = b[6] - b[38], a4 = H( b[22] ) - b[54], a6 = H( b[54] ) + b[22];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[30] + b[46] - b[62] - H( b[62] ), a3 = b[14] + b[62] - b[30] - H( b[30] );
    float a5 = -b[14] + b[62] + b[46] + H( b[46] ), a7 = b[30] + b[46] + b[14] + H( b[14] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[6] = b0 + b7;
    b[14] = b2 + b5;
    b[22] = b4 + b3;
    b[30] = b6 + b1;
    b[38] = b6 - b1;
    b[46] = b4 - b3;
    b[54] = b2 - b5;
    b[62] = b0 - b7;
  }
  { float a0 = b[7] + b[39], a2 = b[7] - b[39], a4 = H( b[23] ) - b[55], a6 = H( b[55] ) + b[23];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[31] + b[47] - b[63] - H( b[63] ), a3 = b[15] + b[63] - b[31] - H( b[31] );
    float a5 = -b[15] + b[63] + b[47] + H( b[47] ), a7 = b[31] + b[47] + b[15] + H( b[15] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    b[7] = b0 + b7;
    b[15] = b2 + b5;
    b[23] = b4 + b3;
    b[31] = b6 + b1;
    b[39] = b6 - b1;
    b[47] = b4 - b3;
    b[55] = b2 - b5;
    b[63] = b0 - b7;
  }
  float dst = W.y + hd.x * 384 + hd.y * 64;
  { float a0 = b[0] + b[4], a2 = b[0] - b[4], a4 = H( b[2] ) - b[6], a6 = H( b[6] ) + b[2];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[3] + b[5] - b[7] - H( b[7] ), a3 = b[1] + b[7] - b[3] - H( b[3] );
    float a5 = -b[1] + b[7] + b[5] + H( b[5] ), a7 = b[3] + b[5] + b[1] + H( b[1] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e0_0 = dst + 0 + 0;
  asm { alloc export=2
 mad eA, e0_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e1_0 = dst + 32 + 0;
  asm { alloc export=2
 mad eA, e1_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
  { float a0 = b[8] + b[12], a2 = b[8] - b[12], a4 = H( b[10] ) - b[14], a6 = H( b[14] ) + b[10];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[11] + b[13] - b[15] - H( b[15] ), a3 = b[9] + b[15] - b[11] - H( b[11] );
    float a5 = -b[9] + b[15] + b[13] + H( b[13] ), a7 = b[11] + b[13] + b[9] + H( b[9] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e2_0 = dst + 4 + 0;
  asm { alloc export=2
 mad eA, e2_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e3_0 = dst + 36 + 0;
  asm { alloc export=2
 mad eA, e3_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
  { float a0 = b[16] + b[20], a2 = b[16] - b[20], a4 = H( b[18] ) - b[22], a6 = H( b[22] ) + b[18];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[19] + b[21] - b[23] - H( b[23] ), a3 = b[17] + b[23] - b[19] - H( b[19] );
    float a5 = -b[17] + b[23] + b[21] + H( b[21] ), a7 = b[19] + b[21] + b[17] + H( b[17] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e4_0 = dst + 8 + 0;
  asm { alloc export=2
 mad eA, e4_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e5_0 = dst + 40 + 0;
  asm { alloc export=2
 mad eA, e5_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
  { float a0 = b[24] + b[28], a2 = b[24] - b[28], a4 = H( b[26] ) - b[30], a6 = H( b[30] ) + b[26];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[27] + b[29] - b[31] - H( b[31] ), a3 = b[25] + b[31] - b[27] - H( b[27] );
    float a5 = -b[25] + b[31] + b[29] + H( b[29] ), a7 = b[27] + b[29] + b[25] + H( b[25] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e6_0 = dst + 12 + 0;
  asm { alloc export=2
 mad eA, e6_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e7_0 = dst + 44 + 0;
  asm { alloc export=2
 mad eA, e7_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
  { float a0 = b[32] + b[36], a2 = b[32] - b[36], a4 = H( b[34] ) - b[38], a6 = H( b[38] ) + b[34];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[35] + b[37] - b[39] - H( b[39] ), a3 = b[33] + b[39] - b[35] - H( b[35] );
    float a5 = -b[33] + b[39] + b[37] + H( b[37] ), a7 = b[35] + b[37] + b[33] + H( b[33] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e8_0 = dst + 16 + 0;
  asm { alloc export=2
 mad eA, e8_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e9_0 = dst + 48 + 0;
  asm { alloc export=2
 mad eA, e9_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
  { float a0 = b[40] + b[44], a2 = b[40] - b[44], a4 = H( b[42] ) - b[46], a6 = H( b[46] ) + b[42];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[43] + b[45] - b[47] - H( b[47] ), a3 = b[41] + b[47] - b[43] - H( b[43] );
    float a5 = -b[41] + b[47] + b[45] + H( b[45] ), a7 = b[43] + b[45] + b[41] + H( b[41] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e10_0 = dst + 20 + 0;
  asm { alloc export=2
 mad eA, e10_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e11_0 = dst + 52 + 0;
  asm { alloc export=2
 mad eA, e11_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
  { float a0 = b[48] + b[52], a2 = b[48] - b[52], a4 = H( b[50] ) - b[54], a6 = H( b[54] ) + b[50];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[51] + b[53] - b[55] - H( b[55] ), a3 = b[49] + b[55] - b[51] - H( b[51] );
    float a5 = -b[49] + b[55] + b[53] + H( b[53] ), a7 = b[51] + b[53] + b[49] + H( b[49] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e12_0 = dst + 24 + 0;
  asm { alloc export=2
 mad eA, e12_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e13_0 = dst + 56 + 0;
  asm { alloc export=2
 mad eA, e13_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
  { float a0 = b[56] + b[60], a2 = b[56] - b[60], a4 = H( b[58] ) - b[62], a6 = H( b[62] ) + b[58];
    float b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    float a1 = -b[59] + b[61] - b[63] - H( b[63] ), a3 = b[57] + b[63] - b[59] - H( b[59] );
    float a5 = -b[57] + b[63] + b[61] + H( b[61] ), a7 = b[59] + b[61] + b[57] + H( b[57] );
    float b1 = floor( a7 * 0.25 ) + a1, b3 = a3 + floor( a5 * 0.25 ), b5 = floor( a3 * 0.25 ) - a5, b7 = a7 - floor( a1 * 0.25 );
    float q0 = floor( ( b0 + b7 ) / 64 );
    float q1 = floor( ( b2 + b5 ) / 64 );
    float q2 = floor( ( b4 + b3 ) / 64 );
    float q3 = floor( ( b6 + b1 ) / 64 );
    float q4 = floor( ( b6 - b1 ) / 64 );
    float q5 = floor( ( b4 - b3 ) / 64 );
    float q6 = floor( ( b2 - b5 ) / 64 );
    float q7 = floor( ( b0 - b7 ) / 64 );
  float e14_0 = dst + 28 + 0;
  asm { alloc export=2
 mad eA, e14_0, K01, ExportBase
 mov eM0, q0.xxxx
 mov eM1, q1.xxxx
 mov eM2, q2.xxxx
 mov eM3, q3.xxxx
 };
  float e15_0 = dst + 60 + 0;
  asm { alloc export=2
 mad eA, e15_0, K01, ExportBase
 mov eM0, q4.xxxx
 mov eM1, q5.xxxx
 mov eM2, q6.xxxx
 mov eM3, q7.xxxx
 };
  }
}
