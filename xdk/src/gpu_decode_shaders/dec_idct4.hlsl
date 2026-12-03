float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float H( float v ) { return floor( v * 0.5 ); }
void main( int index : INDEX )
{
  float rc0 = W.x + index * 3, rc1 = rc0 + 1, rc2 = rc0 + 2;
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
  float b[16];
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
  b[0] += 32;
  { float z0 = b[0] + b[8], z1 = b[0] - b[8], z2 = H( b[4] ) - b[12], z3 = b[4] + H( b[12] );
    b[0] = z0 + z3; b[4] = z1 + z2; b[8] = z1 - z2; b[12] = z0 - z3; }
  { float z0 = b[1] + b[9], z1 = b[1] - b[9], z2 = H( b[5] ) - b[13], z3 = b[5] + H( b[13] );
    b[1] = z0 + z3; b[5] = z1 + z2; b[9] = z1 - z2; b[13] = z0 - z3; }
  { float z0 = b[2] + b[10], z1 = b[2] - b[10], z2 = H( b[6] ) - b[14], z3 = b[6] + H( b[14] );
    b[2] = z0 + z3; b[6] = z1 + z2; b[10] = z1 - z2; b[14] = z0 - z3; }
  { float z0 = b[3] + b[11], z1 = b[3] - b[11], z2 = H( b[7] ) - b[15], z3 = b[7] + H( b[15] );
    b[3] = z0 + z3; b[7] = z1 + z2; b[11] = z1 - z2; b[15] = z0 - z3; }
  float z0_0 = b[0] + b[2], z1_0 = b[0] - b[2], z2_0 = H( b[1] ) - b[3], z3_0 = b[1] + H( b[3] );
  float q0_0 = floor( ( z0_0 + z3_0 ) / 64 );
  float q0_1 = floor( ( z1_0 + z2_0 ) / 64 );
  float q0_2 = floor( ( z1_0 - z2_0 ) / 64 );
  float q0_3 = floor( ( z0_0 - z3_0 ) / 64 );
  float z0_1 = b[4] + b[6], z1_1 = b[4] - b[6], z2_1 = H( b[5] ) - b[7], z3_1 = b[5] + H( b[7] );
  float q1_0 = floor( ( z0_1 + z3_1 ) / 64 );
  float q1_1 = floor( ( z1_1 + z2_1 ) / 64 );
  float q1_2 = floor( ( z1_1 - z2_1 ) / 64 );
  float q1_3 = floor( ( z0_1 - z3_1 ) / 64 );
  float z0_2 = b[8] + b[10], z1_2 = b[8] - b[10], z2_2 = H( b[9] ) - b[11], z3_2 = b[9] + H( b[11] );
  float q2_0 = floor( ( z0_2 + z3_2 ) / 64 );
  float q2_1 = floor( ( z1_2 + z2_2 ) / 64 );
  float q2_2 = floor( ( z1_2 - z2_2 ) / 64 );
  float q2_3 = floor( ( z0_2 - z3_2 ) / 64 );
  float z0_3 = b[12] + b[14], z1_3 = b[12] - b[14], z2_3 = H( b[13] ) - b[15], z3_3 = b[13] + H( b[15] );
  float q3_0 = floor( ( z0_3 + z3_3 ) / 64 );
  float q3_1 = floor( ( z1_3 + z2_3 ) / 64 );
  float q3_2 = floor( ( z1_3 - z2_3 ) / 64 );
  float q3_3 = floor( ( z0_3 - z3_3 ) / 64 );
  float dst = W.y + hd.x * 384 + hd.y * 16;
  float e0_0 = dst + 0;
  asm { alloc export=2
 mad eA, e0_0, K01, ExportBase
 mov eM0, q0_0.xxxx
 mov eM1, q0_1.xxxx
 mov eM2, q0_2.xxxx
 mov eM3, q0_3.xxxx
 };
  float e0_4 = dst + 4;
  asm { alloc export=2
 mad eA, e0_4, K01, ExportBase
 mov eM0, q1_0.xxxx
 mov eM1, q1_1.xxxx
 mov eM2, q1_2.xxxx
 mov eM3, q1_3.xxxx
 };
  float e0_8 = dst + 8;
  asm { alloc export=2
 mad eA, e0_8, K01, ExportBase
 mov eM0, q2_0.xxxx
 mov eM1, q2_1.xxxx
 mov eM2, q2_2.xxxx
 mov eM3, q2_3.xxxx
 };
  float e0_12 = dst + 12;
  asm { alloc export=2
 mad eA, e0_12, K01, ExportBase
 mov eM0, q3_0.xxxx
 mov eM1, q3_1.xxxx
 mov eM2, q3_2.xxxx
 mov eM3, q3_3.xxxx
 };
}
