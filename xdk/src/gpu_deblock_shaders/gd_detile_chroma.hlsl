float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 R : register( c3 );
void main( int index : INDEX )
{
  float ix = index + W.x, mb = floor( ix * 0.25 ), part = ix - 4 * mb;
  float plane = floor( part * 0.5 ), band = part - 2 * plane;
  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;
  float tl = W.z + plane * R.z + ( ( mx + my ) * 68 + my ) * 16 + band * 4;
  float pl0 = W.y + plane * W.w + ( my * 8 + band * 4 + 0 ) * R.w + mx * 2;
  float pl1 = W.y + plane * W.w + ( my * 8 + band * 4 + 1 ) * R.w + mx * 2;
  float pl2 = W.y + plane * W.w + ( my * 8 + band * 4 + 2 ) * R.w + mx * 2;
  float pl3 = W.y + plane * W.w + ( my * 8 + band * 4 + 3 ) * R.w + mx * 2;
  float tc0 = tl + 0;
  float tc1 = tl + 8;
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
  asm { alloc export=2
 mad eA, pl0, K01, ExportBase
 mov eM0, cl0_0
 mov eM1, cl1_0
 };
  asm { alloc export=2
 mad eA, pl1, K01, ExportBase
 mov eM0, cl0_1
 mov eM1, cl1_1
 };
  asm { alloc export=2
 mad eA, pl2, K01, ExportBase
 mov eM0, cl0_2
 mov eM1, cl1_2
 };
  asm { alloc export=2
 mad eA, pl3, K01, ExportBase
 mov eM0, cl0_3
 mov eM1, cl1_3
 };
}
