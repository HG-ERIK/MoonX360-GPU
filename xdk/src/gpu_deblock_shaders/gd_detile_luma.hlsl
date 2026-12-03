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
  float4 cl0_0;
  asm { vfetch cl0_0, tc0, texcoord0 };
  float4 cl0_1;
  asm { vfetch cl0_1, tc0, texcoord1 };
  float4 cl0_2;
  asm { vfetch cl0_2, tc0, texcoord2 };
  float4 cl0_3;
  asm { vfetch cl0_3, tc0, texcoord3 };
  float4 cl1_0;
  asm { vfetch cl1_0, tc1, texcoord0 };
  float4 cl1_1;
  asm { vfetch cl1_1, tc1, texcoord1 };
  float4 cl1_2;
  asm { vfetch cl1_2, tc1, texcoord2 };
  float4 cl1_3;
  asm { vfetch cl1_3, tc1, texcoord3 };
  float4 cl2_0;
  asm { vfetch cl2_0, tc2, texcoord0 };
  float4 cl2_1;
  asm { vfetch cl2_1, tc2, texcoord1 };
  float4 cl2_2;
  asm { vfetch cl2_2, tc2, texcoord2 };
  float4 cl2_3;
  asm { vfetch cl2_3, tc2, texcoord3 };
  float4 cl3_0;
  asm { vfetch cl3_0, tc3, texcoord0 };
  float4 cl3_1;
  asm { vfetch cl3_1, tc3, texcoord1 };
  float4 cl3_2;
  asm { vfetch cl3_2, tc3, texcoord2 };
  float4 cl3_3;
  asm { vfetch cl3_3, tc3, texcoord3 };
  asm { alloc export=2
 mad eA, pl0, K01, ExportBase
 mov eM0, cl0_0
 mov eM1, cl1_0
 mov eM2, cl2_0
 mov eM3, cl3_0
 };
  asm { alloc export=2
 mad eA, pl1, K01, ExportBase
 mov eM0, cl0_1
 mov eM1, cl1_1
 mov eM2, cl2_1
 mov eM3, cl3_1
 };
  asm { alloc export=2
 mad eA, pl2, K01, ExportBase
 mov eM0, cl0_2
 mov eM1, cl1_2
 mov eM2, cl2_2
 mov eM3, cl3_2
 };
  asm { alloc export=2
 mad eA, pl3, K01, ExportBase
 mov eM0, cl0_3
 mov eM1, cl1_3
 mov eM2, cl2_3
 mov eM3, cl3_3
 };
}
