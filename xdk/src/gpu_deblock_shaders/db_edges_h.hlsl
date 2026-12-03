float4 ExportBase : register( c0 );
float4 W : register( c1 );
float4 K01 : register( c2 );
float4 R : register( c3 );
float4 TA[52] : register( c16 );
float4 TB[52] : register( c68 );
float Bit( float v, float k ) { return floor( v * k ) - 2 * floor( v * k * 0.5 ); }
float Sg( float h ) { return h >= 128 ? h - 256 : h; }
float MvDiff( float4 a, float4 b )
{
  float dx = ( Sg( a.w ) - Sg( b.w ) ) * 256 + a.z - b.z, dy = ( Sg( a.y ) - Sg( b.y ) ) * 256 + a.x - b.x;
  return ( abs( dx ) >= 4 || abs( dy ) >= 4 ) ? 1 : 0;
}
float Tc( float4 t, float bs ) { return bs < 0.5 ? -1 : ( bs < 1.5 ? t.y : ( bs < 2.5 ? t.z : t.w ) ); }
float Ix( float v ) { return clamp( v - 52, 0, 51 ); }
void main( int index : INDEX )
{
  float mb = floor( index * 0.5 ), s = index - 2 * mb;
  float my = floor( ( mb + 0.5 ) * R.y ), mx = mb - R.x * my;
  float rec = W.x + mb * 20;
  float hasn = my > 0.5 ? 1 : 0;
  float nrec = rec - hasn * 20 * R.x;
  float4 mh0;
  asm { vfetch mh0, rec, texcoord0 };
  float4 mh1;
  asm { vfetch mh1, rec, texcoord1 };
  float4 mh2;
  asm { vfetch mh2, rec, texcoord2 };
  float4 nh0;
  asm { vfetch nh0, nrec, texcoord0 };
  float4 nh1;
  asm { vfetch nh1, nrec, texcoord1 };
  float4 nh2;
  asm { vfetch nh2, nrec, texcoord2 };
  float mvb = rec + 4 + 2 * s, nvb = nrec + 4 + 2 * s;
  float4 v0_0;
  asm { vfetch v0_0, mvb, texcoord0 };
  float4 v0_1;
  asm { vfetch v0_1, mvb, texcoord4 };
  float4 v0_2;
  asm { vfetch v0_2, mvb, texcoord8 };
  float4 v0_3;
  asm { vfetch v0_3, mvb, texcoord12 };
  float4 n0;
  asm { vfetch n0, nvb, texcoord12 };
  float4 v1_0;
  asm { vfetch v1_0, mvb, texcoord1 };
  float4 v1_1;
  asm { vfetch v1_1, mvb, texcoord5 };
  float4 v1_2;
  asm { vfetch v1_2, mvb, texcoord9 };
  float4 v1_3;
  asm { vfetch v1_3, mvb, texcoord13 };
  float4 n1;
  asm { vfetch n1, nvb, texcoord13 };
  float sc = s > 0.5 ? 0.25 : 1;
  float mnz = ( mh2.w * 256 + mh2.z ) * sc, nnz = ( nh2.w * 256 + nh2.z ) * sc;
  float fon = mh1.z > 0.5 ? 1 : 0;
  float on0 = hasn * fon * ( ( mh1.z > 1.5 && nh2.y * 256 + nh2.x != mh2.y * 256 + mh2.x ) ? 0 : 1 );
  float in0 = max( mh0.w, nh0.w );
  float bs0_0 = in0 > 0.5 ? 4 : ( max( Bit( mnz, 1 ), Bit( nnz, 0.000244140625 ) ) > 0.5 ? 2 : MvDiff( v0_0, n0 ) );
  float bs0_1 = mh0.w > 0.5 ? 3 : ( max( Bit( mnz, 0.0625 ), Bit( mnz, 1 ) ) > 0.5 ? 2 : MvDiff( v0_1, v0_0 ) );
  float bs0_2 = mh0.w > 0.5 ? 3 : ( max( Bit( mnz, 0.00390625 ), Bit( mnz, 0.0625 ) ) > 0.5 ? 2 : MvDiff( v0_2, v0_1 ) );
  float bs0_3 = mh0.w > 0.5 ? 3 : ( max( Bit( mnz, 0.000244140625 ), Bit( mnz, 0.00390625 ) ) > 0.5 ? 2 : MvDiff( v0_3, v0_2 ) );
  float bs1_0 = in0 > 0.5 ? 4 : ( max( Bit( mnz, 0.5 ), Bit( nnz, 0.0001220703125 ) ) > 0.5 ? 2 : MvDiff( v1_0, n1 ) );
  float bs1_1 = mh0.w > 0.5 ? 3 : ( max( Bit( mnz, 0.03125 ), Bit( mnz, 0.5 ) ) > 0.5 ? 2 : MvDiff( v1_1, v1_0 ) );
  float bs1_2 = mh0.w > 0.5 ? 3 : ( max( Bit( mnz, 0.001953125 ), Bit( mnz, 0.03125 ) ) > 0.5 ? 2 : MvDiff( v1_2, v1_1 ) );
  float bs1_3 = mh0.w > 0.5 ? 3 : ( max( Bit( mnz, 0.0001220703125 ), Bit( mnz, 0.001953125 ) ) > 0.5 ? 2 : MvDiff( v1_3, v1_2 ) );
  float eon1 = fon * ( 1 - mh0.z );
  float q0 = floor( ( mh0.y + nh0.y + 1 ) * 0.5 );
  float4 la0 = TA[Ix( q0 + mh1.y )], la1 = TA[Ix( mh0.y + mh1.y )];
  float lb0 = TB[Ix( q0 + mh1.x )].x, lb1 = TB[Ix( mh0.y + mh1.x )].x;
  float ok0 = on0 * ( la0.x > 0 ? 1 : 0 ) * ( lb0 > 0 ? 1 : 0 );
  float t0_0 = ok0 > 0.5 ? ( bs0_0 > 3.5 ? 255 : Tc( la0, bs0_0 ) + 1 ) : 0;
  float t1_0 = ok0 > 0.5 ? ( bs1_0 > 3.5 ? 255 : Tc( la0, bs1_0 ) + 1 ) : 0;
  float ok1 = eon1 * ( la1.x > 0 ? 1 : 0 ) * ( lb1 > 0 ? 1 : 0 );
  float t0_1 = ok1 > 0.5 ? ( bs0_1 > 3.5 ? 255 : Tc( la1, bs0_1 ) + 1 ) : 0;
  float t1_1 = ok1 > 0.5 ? ( bs1_1 > 3.5 ? 255 : Tc( la1, bs1_1 ) + 1 ) : 0;
  float ok2 = fon * ( la1.x > 0 ? 1 : 0 ) * ( lb1 > 0 ? 1 : 0 );
  float t0_2 = ok2 > 0.5 ? ( bs0_2 > 3.5 ? 255 : Tc( la1, bs0_2 ) + 1 ) : 0;
  float t1_2 = ok2 > 0.5 ? ( bs1_2 > 3.5 ? 255 : Tc( la1, bs1_2 ) + 1 ) : 0;
  float ok3 = eon1 * ( la1.x > 0 ? 1 : 0 ) * ( lb1 > 0 ? 1 : 0 );
  float t0_3 = ok3 > 0.5 ? ( bs0_3 > 3.5 ? 255 : Tc( la1, bs0_3 ) + 1 ) : 0;
  float t1_3 = ok3 > 0.5 ? ( bs1_3 > 3.5 ? 255 : Tc( la1, bs1_3 ) + 1 ) : 0;
  float step = ( ( mx + my ) * 2 + 1 ) * R.z;
  float4 real = float4( 0, 0, my, mx );
  float4 ja0 = float4( t0_3 > 0 ? la1.x : 0, t0_2 > 0 ? la1.x : 0, t0_1 > 0 ? la1.x : 0, t0_0 > 0 ? la0.x : 0 );
  float4 jb0 = float4( t0_3 > 0 ? lb1 : 0, t0_2 > 0 ? lb1 : 0, t0_1 > 0 ? lb1 : 0, t0_0 > 0 ? lb0 : 0 );
  float4 jt0 = float4( t0_3, t0_2, t0_1, t0_0 );
  float part0 = 2 * s + 0, slot0 = step + ( my * 4 + part0 ) * 4;
  float ln0 = W.y + slot0;
  float4 jpn0 = real + float4( 0, part0, 0, 0 );
  asm { alloc export=2
 mad eA, ln0, K01, ExportBase
 mov eM0, ja0
 mov eM1, jb0
 mov eM2, jt0
 mov eM3, jpn0
 };
  float4 ja1 = float4( t1_3 > 0 ? la1.x : 0, t1_2 > 0 ? la1.x : 0, t1_1 > 0 ? la1.x : 0, t1_0 > 0 ? la0.x : 0 );
  float4 jb1 = float4( t1_3 > 0 ? lb1 : 0, t1_2 > 0 ? lb1 : 0, t1_1 > 0 ? lb1 : 0, t1_0 > 0 ? lb0 : 0 );
  float4 jt1 = float4( t1_3, t1_2, t1_1, t1_0 );
  float part1 = 2 * s + 1, slot1 = step + ( my * 4 + part1 ) * 4;
  float ln1 = W.y + slot1;
  float4 jpn1 = real + float4( 0, part1, 0, 0 );
  asm { alloc export=2
 mad eA, ln1, K01, ExportBase
 mov eM0, ja1
 mov eM1, jb1
 mov eM2, jt1
 mov eM3, jpn1
 };
  float cq0 = floor( ( mh0.x + nh0.x + 1 ) * 0.5 );
  float4 ca0_0 = TA[Ix( cq0 + mh1.y )], ca0_1 = TA[Ix( mh0.x + mh1.y )];
  float cb0_0 = TB[Ix( cq0 + mh1.x )].x, cb0_1 = TB[Ix( mh0.x + mh1.x )].x;
  float cok0_0 = on0 * ( ca0_0.x > 0 ? 1 : 0 ) * ( cb0_0 > 0 ? 1 : 0 );
  float cv0_0_0 = cok0_0 > 0.5 ? ( bs0_0 > 3.5 ? 255 : max( Tc( ca0_0, bs0_0 ) + 1, 0 ) ) : 0;
  float cv0_0_1 = cok0_0 > 0.5 ? ( bs1_0 > 3.5 ? 255 : max( Tc( ca0_0, bs1_0 ) + 1, 0 ) ) : 0;
  float cany0_0 = max( cv0_0_0, cv0_0_1 ) > 0 ? 1 : 0;
  float cok0_1 = fon * ( ca0_1.x > 0 ? 1 : 0 ) * ( cb0_1 > 0 ? 1 : 0 );
  float cv0_1_0 = cok0_1 > 0.5 ? ( bs0_2 > 3.5 ? 255 : max( Tc( ca0_1, bs0_2 ) + 1, 0 ) ) : 0;
  float cv0_1_1 = cok0_1 > 0.5 ? ( bs1_2 > 3.5 ? 255 : max( Tc( ca0_1, bs1_2 ) + 1, 0 ) ) : 0;
  float cany0_1 = max( cv0_1_0, cv0_1_1 ) > 0 ? 1 : 0;
  float4 cja0 = float4( cb0_1 * cany0_1, cb0_0 * cany0_0, ca0_1.x * cany0_1, ca0_0.x * cany0_0 );
  float4 cjb0 = float4( cv0_0_1, cv0_0_1, cv0_0_0, cv0_0_0 );
  float4 cjt0 = float4( cv0_1_1, cv0_1_1, cv0_1_0, cv0_1_0 );
  float4 cjp0 = real + float4( 0, 0 + s, 0, 0 );
  float cl0 = W.w + step + ( my * 4 + 0 + s ) * 4;
  asm { alloc export=2
 mad eA, cl0, K01, ExportBase
 mov eM0, cja0
 mov eM1, cjb0
 mov eM2, cjt0
 mov eM3, cjp0
 };
  float cq1 = floor( ( mh1.w + nh1.w + 1 ) * 0.5 );
  float4 ca1_0 = TA[Ix( cq1 + mh1.y )], ca1_1 = TA[Ix( mh1.w + mh1.y )];
  float cb1_0 = TB[Ix( cq1 + mh1.x )].x, cb1_1 = TB[Ix( mh1.w + mh1.x )].x;
  float cok1_0 = on0 * ( ca1_0.x > 0 ? 1 : 0 ) * ( cb1_0 > 0 ? 1 : 0 );
  float cv1_0_0 = cok1_0 > 0.5 ? ( bs0_0 > 3.5 ? 255 : max( Tc( ca1_0, bs0_0 ) + 1, 0 ) ) : 0;
  float cv1_0_1 = cok1_0 > 0.5 ? ( bs1_0 > 3.5 ? 255 : max( Tc( ca1_0, bs1_0 ) + 1, 0 ) ) : 0;
  float cany1_0 = max( cv1_0_0, cv1_0_1 ) > 0 ? 1 : 0;
  float cok1_1 = fon * ( ca1_1.x > 0 ? 1 : 0 ) * ( cb1_1 > 0 ? 1 : 0 );
  float cv1_1_0 = cok1_1 > 0.5 ? ( bs0_2 > 3.5 ? 255 : max( Tc( ca1_1, bs0_2 ) + 1, 0 ) ) : 0;
  float cv1_1_1 = cok1_1 > 0.5 ? ( bs1_2 > 3.5 ? 255 : max( Tc( ca1_1, bs1_2 ) + 1, 0 ) ) : 0;
  float cany1_1 = max( cv1_1_0, cv1_1_1 ) > 0 ? 1 : 0;
  float4 cja1 = float4( cb1_1 * cany1_1, cb1_0 * cany1_0, ca1_1.x * cany1_1, ca1_0.x * cany1_0 );
  float4 cjb1 = float4( cv1_0_1, cv1_0_1, cv1_0_0, cv1_0_0 );
  float4 cjt1 = float4( cv1_1_1, cv1_1_1, cv1_1_0, cv1_1_0 );
  float4 cjp1 = real + float4( 0, 2 + s, 0, 0 );
  float cl1 = W.w + step + ( my * 4 + 2 + s ) * 4;
  asm { alloc export=2
 mad eA, cl1, K01, ExportBase
 mov eM0, cja1
 mov eM1, cjb1
 mov eM2, cjt1
 mov eM3, cjp1
 };
}
