#pragma once
// 埋め込みHLSL。読み込み時に D3DCompile で一度だけコンパイルする。
// 色の約束:
//   - 本体の画像は sRGB の値・乗算済みα
//   - 光はリニアで作り(作業用テクスチャ RGBA16F)、出力のときに sRGB の値へ戻す
//   - S0 では計算用の色空間は sRGB 原色のリニアのみ(色空間の切り替えは S1 以降)

namespace flare::shaders {

// レンズ要素:要素ごとの四角形をインスタンス描画して HDR の作業用テクスチャに加算する
inline constexpr const char kElementHlsl[] = R"HLSL(
cbuffer FrameCB : register(b0) {
	float2 view_size;
	float2 inv_view_size;
	float intensity;
	float time;
	float2 frame_pad;
};

struct Element {
	float2 pos;      // 中心(ピクセル、左上原点)
	float2 size;     // 外接矩形の大きさ(ピクセル)
	float4 color;    // リニアの色(rgb)と強さ(a)
	float type;      // 0=Glow 1=Ring 2=円盤(ゴースト) 3=Streak
	float param0;
	float rotation;  // ラジアン
	float param1;
};
StructuredBuffer<Element> g_elements : register(t0);

struct VSOut {
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;                     // -1〜1
	nointerpolation float4 color : COLOR0;
	nointerpolation float4 info : TEXCOORD1;   // type, param0, param1
};

VSOut vs_element(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
	Element e = g_elements[iid];
	float2 corner = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 1.0 : -1.0);
	float s, c;
	sincos(e.rotation, s, c);
	float2 local = corner * e.size * 0.5;
	float2 p = e.pos + float2(local.x * c - local.y * s, local.x * s + local.y * c);
	VSOut o;
	o.pos = float4(p.x * inv_view_size.x * 2.0 - 1.0, 1.0 - p.y * inv_view_size.y * 2.0, 0.0, 1.0);
	o.uv = corner;
	o.color = e.color;
	o.info = float4(e.type, e.param0, e.param1, 0.0);
	return o;
}

float4 ps_element(VSOut i) : SV_Target {
	float2 uv = i.uv;
	float r2 = dot(uv, uv);
	float r = sqrt(r2);
	// 外接矩形の端で値も傾きも 0 になる窓(段差を出さない)
	float edge = saturate(1.0 - r2);
	edge *= edge;
	uint type = (uint)(i.info.x + 0.5);
	float p0 = i.info.y;
	float p1 = i.info.z;
	float v = 0.0;
	if (type == 0) {            // Glow
		v = exp(-p0 * r2) * edge;
	} else if (type == 1) {     // Ring
		float d = (r - p0) / max(p1, 1e-3);
		v = exp(-d * d) * edge;
	} else if (type == 2) {     // 円盤(ゴースト)
		v = 1.0 - smoothstep(p0, 1.0, r);
	} else {                    // Streak(uv.x が長い方向)
		float ax = saturate(1.0 - abs(uv.x));
		v = exp(-uv.y * uv.y * p0) * ax * ax * ax * saturate(1.0 - uv.y * uv.y);
	}
	return float4(i.color.rgb * (v * i.color.a * intensity), 0.0);
}
)HLSL";

// 合成:HDR の光を出力先(本体の画像 or スワップチェーン)へ書き出す。
// CS 版(UAV に書く)と PS 版(RTV に書く)は同じ関数を使う
inline constexpr const char kCompositeHlsl[] = R"HLSL(
cbuffer CompositeCB : register(b0) {
	uint2 size;
	uint mode;          // 0=黒背景 1=透明 2=元画像に加算
	uint out_unorm8;    // 出力が 8bit なら 1(ディザをかける)
	float exposure;
	float dither;
	float2 comp_pad;
};
Texture2D<float4> g_light : register(t0);
Texture2D<float4> g_src : register(t1);

float3 srgb_to_linear(float3 c) {
	c = max(c, 0.0);
	float3 lo = c / 12.92;
	float3 hi = pow((c + 0.055) / 1.055, 2.4);
	return (c <= 0.04045) ? lo : hi;
}
float3 linear_to_srgb(float3 c) {
	c = max(c, 0.0);
	float3 lo = c * 12.92;
	float3 hi = 1.055 * pow(c, 1.0 / 2.4) - 0.055;
	return (c <= 0.0031308) ? lo : hi;
}
float max3(float3 v) { return max(v.x, max(v.y, v.z)); }
float hash12(uint2 p) {
	uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u;
	h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
	return (h & 0x00ffffffu) / 16777216.0;
}

float4 composite(uint2 p) {
	float3 light = g_light.Load(int3(p, 0)).rgb * exposure;
	float4 o;
	if (mode == 0) {
		o = float4(linear_to_srgb(light), 1.0);
	} else if (mode == 1) {
		float a = saturate(max3(light));
		float3 straight = a > 0.0 ? light / a : 0.0;
		o = float4(linear_to_srgb(straight) * a, a);
	} else {
		float4 s = g_src.Load(int3(p, 0));
		float sa = s.a;
		float3 lin = (sa > 0.0 ? srgb_to_linear(s.rgb / sa) : 0.0) * sa;
		float3 sum = lin + light;
		float la = saturate(max3(light));
		float oa = sa + la * (1.0 - sa);
		float3 straight = oa > 0.0 ? sum / oa : 0.0;
		o = float4(linear_to_srgb(straight) * oa, oa);
	}
	if (out_unorm8 != 0) {
		// 三角分布のディザ(±1LSB)で 8bit の段差を消す
		float n = hash12(p) + hash12(p + uint2(1973u, 9277u)) - 1.0;
		o.rgb += n * dither / 255.0;
		o = saturate(o);
		o.rgb = min(o.rgb, o.a); // 乗算済みαとして正しい範囲に収める
	} else {
		o = max(o, 0.0);
	}
	return o;
}

// UAV の宣言型は出力のフォーマットに合わせる(UNORM は unorm float4、FLOAT は float4)
#ifdef OUT_UNORM
RWTexture2D<unorm float4> g_dst : register(u0);
#else
RWTexture2D<float4> g_dst : register(u0);
#endif
[numthreads(8, 8, 1)]
void cs_composite(uint3 id : SV_DispatchThreadID) {
	if (id.x >= size.x || id.y >= size.y) return;
	g_dst[id.xy] = composite(id.xy);
}

float4 vs_fullscreen(uint vid : SV_VertexID) : SV_Position {
	float2 t = float2((vid << 1) & 2, vid & 2);
	return float4(t * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}
float4 ps_composite(float4 pos : SV_Position) : SV_Target {
	return composite(uint2(pos.xy));
}
)HLSL";

} // namespace flare::shaders
