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
  float4 rw0_0;
  asm { vfetch rw0_0, pl0, texcoord0 };
  float4 rw0_1;
  asm { vfetch rw0_1, pl0, texcoord1 };
  float4 rw1_0;
  asm { vfetch rw1_0, pl1, texcoord0 };
  float4 rw1_1;
  asm { vfetch rw1_1, pl1, texcoord1 };
  float4 rw2_0;
  asm { vfetch rw2_0, pl2, texcoord0 };
  float4 rw2_1;
  asm { vfetch rw2_1, pl2, texcoord1 };
  float4 rw3_0;
  asm { vfetch rw3_0, pl3, texcoord0 };
  float4 rw3_1;
  asm { vfetch rw3_1, pl3, texcoord1 };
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
}
