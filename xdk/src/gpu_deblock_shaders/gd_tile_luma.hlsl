float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 R : register( c3 );
void main( int index : INDEX )
{
  float ix = index + W.x, mb = floor( ix * 0.25 ), band = ix - 4 * mb;
  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;
  float tl = W.z + ( ( mx + my ) * 68 + my ) * 64 + band * 4;
  float pl0 = W.y + ( my * 16 + band * 4 + 0 ) * R.w + mx * 4;
  float pl1 = W.y + ( my * 16 + band * 4 + 1 ) * R.w + mx * 4;
  float pl2 = W.y + ( my * 16 + band * 4 + 2 ) * R.w + mx * 4;
  float pl3 = W.y + ( my * 16 + band * 4 + 3 ) * R.w + mx * 4;
  float tc0 = tl + 0;
  float tc1 = tl + 16;
  float tc2 = tl + 32;
  float tc3 = tl + 48;
  float4 rw0_0;
  asm { vfetch rw0_0, pl0, texcoord0 };
  float4 rw0_1;
  asm { vfetch rw0_1, pl0, texcoord1 };
  float4 rw0_2;
  asm { vfetch rw0_2, pl0, texcoord2 };
  float4 rw0_3;
  asm { vfetch rw0_3, pl0, texcoord3 };
  float4 rw1_0;
  asm { vfetch rw1_0, pl1, texcoord0 };
  float4 rw1_1;
  asm { vfetch rw1_1, pl1, texcoord1 };
  float4 rw1_2;
  asm { vfetch rw1_2, pl1, texcoord2 };
  float4 rw1_3;
  asm { vfetch rw1_3, pl1, texcoord3 };
  float4 rw2_0;
  asm { vfetch rw2_0, pl2, texcoord0 };
  float4 rw2_1;
  asm { vfetch rw2_1, pl2, texcoord1 };
  float4 rw2_2;
  asm { vfetch rw2_2, pl2, texcoord2 };
  float4 rw2_3;
  asm { vfetch rw2_3, pl2, texcoord3 };
  float4 rw3_0;
  asm { vfetch rw3_0, pl3, texcoord0 };
  float4 rw3_1;
  asm { vfetch rw3_1, pl3, texcoord1 };
  float4 rw3_2;
  asm { vfetch rw3_2, pl3, texcoord2 };
  float4 rw3_3;
  asm { vfetch rw3_3, pl3, texcoord3 };
  asm { alloc export=2
 mad eA, tc0, K01, ExportBase
 mov eM0, rw0_0
 mov eM1, rw1_0
 mov eM2, rw2_0
 mov eM3, rw3_0
 };
  asm { alloc export=2
 mad eA, tc1, K01, ExportBase
 mov eM0, rw0_1
 mov eM1, rw1_1
 mov eM2, rw2_1
 mov eM3, rw3_1
 };
  asm { alloc export=2
 mad eA, tc2, K01, ExportBase
 mov eM0, rw0_2
 mov eM1, rw1_2
 mov eM2, rw2_2
 mov eM3, rw3_2
 };
  asm { alloc export=2
 mad eA, tc3, K01, ExportBase
 mov eM0, rw0_3
 mov eM1, rw1_3
 mov eM2, rw2_3
 mov eM3, rw3_3
 };
}
