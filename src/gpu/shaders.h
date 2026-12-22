#pragma once
// 埋め込みHLSL。読み込み時に D3DCompile で一度だけコンパイルする。
// 色の約束:
//   - 本体の画像は sRGB などの「値」・乗算済みα
//   - 光は計算用の色空間のリニアで作り(RGBA16F)、書き出すときに入力の色空間の値へ戻す

namespace flare::shaders {

// レンズ要素:四角形をインスタンス描画して、HDR の作業用テクスチャに加算する
inline constexpr const char kElementHlsl[] = R"HLSL(
#define GAUSS_EXTENT 2.5

cbuffer ViewCB : register(b0) {
	float4 view;   // 1/幅, 1/高さ, -, -
};

struct VSIn {
	float4 a0 : INST0;   // 中心 xy, 向き cos sin
	float4 a1 : INST1;   // 四角形の範囲 min xy, max xy
	float4 a2 : INST2;   // 形, 色収差, 色の数, スクリーン
	float4 p0 : INST3;
	float4 p1 : INST4;
	float4 c0 : INST5;   // 色(rgb)と位置
	float4 c1 : INST6;
	float4 c2 : INST7;
	float4 c3 : INST8;
	uint vid : SV_VertexID;
};
struct VSOut {
	float4 pos : SV_Position;
	float2 l : TEXCOORD0;                    // 要素の座標(ピクセル)
	nointerpolation float4 a2 : TEXCOORD1;
	nointerpolation float4 p0 : TEXCOORD2;
	nointerpolation float4 p1 : TEXCOORD3;
	nointerpolation float4 c0 : TEXCOORD4;
	nointerpolation float4 c1 : TEXCOORD5;
	nointerpolation float4 c2 : TEXCOORD6;
	nointerpolation float4 c3 : TEXCOORD7;
};

VSOut vs_element(VSIn i) {
	float2 k = float2((i.vid & 1) != 0 ? 1.0 : 0.0, (i.vid & 2) != 0 ? 1.0 : 0.0);
	float2 l = lerp(i.a1.xy, i.a1.zw, k);
	float2 p = i.a0.xy + float2(l.x * i.a0.z - l.y * i.a0.w, l.x * i.a0.w + l.y * i.a0.z);
	VSOut o;
	o.pos = float4(p.x * view.x * 2.0 - 1.0, 1.0 - p.y * view.y * 2.0, 0.0, 1.0);
	o.l = l;
	o.a2 = i.a2;
	o.p0 = i.p0;
	o.p1 = i.p1;
	o.c0 = i.c0;
	o.c1 = i.c1;
	o.c2 = i.c2;
	o.c3 = i.c3;
	return o;
}

// GAUSS_EXTENT で値も傾きも 0 になるガウス。q = (距離 / 太さ)^2
float gauss(float q) {
	float w = saturate(1.0 - q / (GAUSS_EXTENT * GAUSS_EXTENT));
	return exp(-q) * w * w;
}

// +X からの角度(0〜π)の近似。誤差は 0.0003 ラジアン以下。中心でも値が決まる
float angle_abs(float2 v) {
	float2 a = abs(v);
	float t = min(a.x, a.y) / max(max(a.x, a.y), 1e-6);
	float s = t * t;
	float r = ((-0.0464964749 * s + 0.15931422) * s - 0.327622764) * s * t + t;
	r = a.y > a.x ? 1.57079633 - r : r;
	return v.x < 0.0 ? 3.14159265 - r : r;
}

// 形の明るさ(x)と、グラデーションの位置(y)
float2 shape(float2 l, VSOut i) {
	float2 o = float2(0.0, 0.0);
	if (i.a2.x < 0.5) {
		// Glow: p0 = 半径 xy, 芯, 減衰。端で値も傾きも 0
		float2 n = l / i.p0.xy;
		float r2 = dot(n, n);
		float w = saturate(1.0 - r2);
		o.x = pow(1.0 + r2 / (i.p0.z * i.p0.z), -i.p0.w) * w * w;
		o.y = sqrt(r2);
	} else if (i.a2.x < 1.5) {
		// 光の線: p0 = 長さ, 太さ, 先細り, 減衰 / p1 = 両側か, 太さの下限
		float x = i.p1.x > 0.5 ? abs(l.x) : max(l.x, 0.0);
		float back = i.p1.x > 0.5 ? 0.0 : min(l.x, 0.0);   // 根元の丸い端
		float a = saturate(x / i.p0.x);
		float s = i.p0.y * pow(max(1.0 - a, 1e-4), i.p0.z);
		float s1 = max(s, i.p1.y);
		float w = 1.0 - a * a;
		// 中心でとがらないように、減衰の始まりだけ丸める
		float soft = sqrt(a * a + 0.0004) - 0.02;
		o.x = gauss((l.y * l.y + back * back) / (s1 * s1)) * (s / s1) * exp(-i.p0.w * soft) * w * w;
		o.y = a;
	} else {
		// Ring: p0 = 半径 xy, 平らな部分の半分, 内側のぼかし / p1 = 外側のぼかし, 角度の半分, 角度のぼかし, 全周か
		float2 n = l / i.p0.xy;
		float r = length(n);
		float d = r - 1.0;
		float e = max(abs(d) - i.p0.z, 0.0) / (d < 0.0 ? i.p0.w : i.p1.x);
		o.x = gauss(e * e);
		if (i.p1.w < 0.5) {
			float ang = angle_abs(n);
			o.x *= 1.0 - smoothstep(i.p1.y - i.p1.z * 0.5, i.p1.y + i.p1.z * 0.5, ang);
		}
		float inner = i.p0.z + i.p0.w * GAUSS_EXTENT;
		float outer = i.p0.z + i.p1.x * GAUSS_EXTENT;
		o.y = saturate((d + inner) / (inner + outer));
	}
	return o;
}

float ease(float x, float a, float b) {
	float t = saturate((x - a) / max(b - a, 1e-4));
	return t * t * (3.0 - 2.0 * t);
}
float3 gradient(float x, VSOut i) {
	float3 c = i.c0.rgb;
	c = lerp(c, i.c1.rgb, ease(x, i.c0.w, i.c1.w));
	c = lerp(c, i.c2.rgb, ease(x, i.c1.w, i.c2.w));
	c = lerp(c, i.c3.rgb, ease(x, i.c2.w, i.c3.w));
	return c;
}

float4 ps_element(VSOut i) : SV_Target {
	float3 c;
	if (i.a2.y > 0.0) {
		// 色収差: 大きさを少しずつ変えて8回重ね、外を赤・内を青に寄せる(なめらかな虹になる)
		c = float3(0.0, 0.0, 0.0);
		float3 total = float3(0.0, 0.0, 0.0);
		for (int k = 0; k < 8; k++) {
			float t = (float(k) - 3.5) / 3.5;   // -1(内)〜 1(外)
			float3 w = max(1.0 - abs(t - float3(0.55, 0.0, -0.55)) / 0.7, 0.0);
			float2 g = shape(i.l / (1.0 + i.a2.y * t), i);
			c += gradient(g.y, i) * g.x * w;
			total += w;
		}
		c /= total;
	} else {
		float2 g = shape(i.l, i);
		c = gradient(g.y, i) * g.x;
	}
	// 計算の色空間によっては負の成分が出るが、足し合わせたあとで戻すのでそのまま残す
	if (i.a2.w > 0.5) c = saturate(c);
	return float4(c, 0.0);
}
)HLSL";

// 後処理:ブルーム(縮小 → 拡大しながら足す)と、合成(書き出し)
inline constexpr const char kPostHlsl[] = R"HLSL(
cbuffer PostCB : register(b0) {
	int4 size;       // 書く画像の幅・高さ / 読む画像の幅・高さ
	int4 opt;        // 合成: 出力 0=黒背景 1=透明 2=元画像に合成, トーンマッピング, 出力が8bitか, ブルームありか
	                 // 拡大: 小さい段を足すか
	float4 val;      // 合成: ブルームの強さ, ディザ, べきのガンマ(0 なら sRGB の曲線), - / 拡大: この段の重み
	float4 to0, to1, to2;        // 入力のリニア → 計算
	float4 from0, from1, from2;  // 計算 → 入力のリニア
	float4 luma;
};
Texture2D<float4> tex0 : register(t0);
Texture2D<float4> tex1 : register(t1);
Texture2D<float4> tex2 : register(t2);
SamplerState lin_border : register(s0);   // 線形補間、外は 0

float3 srgb_to_linear(float3 c) {
	float3 lo = c / 12.92;
	float3 hi = pow(max((c + 0.055) / 1.055, 0.0), 2.4);
	return c <= 0.04045 ? lo : hi;
}
float3 linear_to_srgb(float3 c) {
	float3 lo = c * 12.92;
	float3 hi = 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055;
	return c <= 0.0031308 ? lo : hi;
}
float3 decode_w(float3 c) {   // 入力の値 → 計算のリニア
	c = max(c, 0.0);
	c = val.z > 0.0 ? pow(c, max(val.z, 0.01)) : srgb_to_linear(c);
	return float3(dot(to0.xyz, c), dot(to1.xyz, c), dot(to2.xyz, c));
}
float3 encode_w(float3 c) {   // 計算のリニア → 入力の値
	c = max(float3(dot(from0.xyz, c), dot(from1.xyz, c), dot(from2.xyz, c)), 0.0);
	return val.z > 0.0 ? pow(c, 1.0 / max(val.z, 0.01)) : linear_to_srgb(c);
}
float max3(float3 c) { return max(c.r, max(c.g, c.b)); }
float hash12(float2 p) {
	float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return frac((p3.x + p3.y) * p3.z);
}

// トーンマッピング(LuminousGlow と同じ式)。1=ソフト 2=フィルミック 3=シネマ
float3 tonemap(float3 x) {
	x = max(x, 0.0);
	float3 o = x;
	if (opt.y == 1) {
		float3 s = 0.8 + 0.2 * (1.0 - exp(-(x - 0.8) / 0.2));
		o = x <= 0.8 ? x : s;
	} else if (opt.y == 2) {
		o = saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
	} else if (opt.y == 3) {
		float l = max(dot(x, luma.xyz), 1e-6);
		float lt = l <= 0.6 ? l : 0.6 + 0.4 * (1.0 - exp(-(l - 0.6) / 0.4));
		o = lerp(x * (lt / l), float3(lt, lt, lt), saturate((l - 0.8) / 2.0));
	}
	return o;
}

// 小さい段の画素 k は、大きい段の画素 2k, 2k+1 にちょうど対応する(大きさが奇数でもずれない)
float3 tap(Texture2D<float4> t, float2 p, float2 inv) { return t.SampleLevel(lin_border, p * inv, 0.0).rgb; }

// 13タップの縮小
float3 down13(float2 p, float2 inv) {
	float3 c = tap(tex0, p, inv) * 0.125;
	c += (tap(tex0, p + float2(-1.0, -1.0), inv) + tap(tex0, p + float2(1.0, -1.0), inv)
		+ tap(tex0, p + float2(-1.0, 1.0), inv) + tap(tex0, p + float2(1.0, 1.0), inv)) * 0.125;
	c += (tap(tex0, p + float2(0.0, -2.0), inv) + tap(tex0, p + float2(-2.0, 0.0), inv)
		+ tap(tex0, p + float2(2.0, 0.0), inv) + tap(tex0, p + float2(0.0, 2.0), inv)) * 0.0625;
	c += (tap(tex0, p + float2(-2.0, -2.0), inv) + tap(tex0, p + float2(2.0, -2.0), inv)
		+ tap(tex0, p + float2(-2.0, 2.0), inv) + tap(tex0, p + float2(2.0, 2.0), inv)) * 0.03125;
	return c;
}

// 3次Bスプラインの拡大(線形補間4回)。p は読む画像のピクセル座標
float3 bspline(Texture2D<float4> t, float2 p, float2 inv) {
	float2 b = floor(p - 0.5) + 0.5;
	float2 f = p - b;
	float2 f2 = f * f;
	float2 f3 = f2 * f;
	float2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
	float2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
	float2 w3 = f3 / 6.0;
	float2 w2 = 1.0 - w0 - w1 - w3;
	float2 g0 = w0 + w1;
	float2 g1 = w2 + w3;
	float2 h0 = b - 1.0 + w1 / g0;
	float2 h1 = b + 1.0 + w3 / g1;
	return (tap(t, h0, inv) * g0.x + tap(t, float2(h1.x, h0.y), inv) * g1.x) * g0.y
		+ (tap(t, float2(h0.x, h1.y), inv) * g0.x + tap(t, h1, inv) * g1.x) * g1.y;
}

// 光(計算のリニア)と元画像(乗算済みの値)から、書き出す値を作る
float4 composite(int2 id) {
	float3 light = tex0.Load(int3(id, 0)).rgb;
	if (opt.w != 0) light += bspline(tex2, (float2(id) + 0.5) * 0.5, 1.0 / float2(size.zw)) * val.x;

	float4 b = float4(0.0, 0.0, 0.0, 0.0);
	float3 e;
	if (opt.x == 2) {
		// 元画像は「黒の上に重ねた見た目」としてリニアにし、光で増えた分だけを足す。
		// 光の無い所は元画像とまったく同じになる(LuminousGlow と同じ考え方)
		b = tex1.Load(int3(id, 0));
		float3 s = decode_w(b.rgb);
		e = b.rgb + (encode_w(tonemap(s + light)) - encode_w(tonemap(s)));
	} else {
		e = encode_w(tonemap(light));
	}
	e = max(e, 0.0);
	if (opt.z != 0) {
		// ディザ: 光で増えた所だけに三角分布のノイズ(8bit の縞を防ぐ)
		float inc = saturate((max3(e) - max3(b.rgb)) * 255.0);
		e += (hash12(float2(id)) - hash12(float2(id) + 37.7)) * (inc * val.y / 255.0);
		e = max(e, 0.0);
	}
	// 光の明るさから不透明度を作る(透明な所でも光が見える)
	float a = opt.x == 0 ? 1.0 : max(b.a, saturate(max3(e)));
	return float4(e, a);
}

float4 vs_fullscreen(uint vid : SV_VertexID) : SV_Position {
	return float4(vid == 1 ? 3.0 : -1.0, vid == 2 ? -3.0 : 1.0, 0.0, 1.0);
}
float4 ps_composite(float4 pos : SV_Position) : SV_Target { return composite(int2(pos.xy)); }

// UAV の宣言は書き込み先のフォーマットに合わせる(unorm float4 か float4)
#ifndef OUT_TYPE
#define OUT_TYPE float4
#endif
RWTexture2D<OUT_TYPE> out0 : register(u0);

[numthreads(8, 8, 1)]
void cs_down(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	out0[id.xy] = float4(down13(float2(id.xy) * 2.0 + 1.0, 1.0 / float2(size.zw)), 0.0);
}

// この段 × 重み + 1つ小さい段(拡大)
[numthreads(8, 8, 1)]
void cs_up(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	float3 c = tex0.Load(int3(id.xy, 0)).rgb * val.x;
	if (opt.x != 0) c += bspline(tex1, (float2(id.xy) + 0.5) * 0.5, 1.0 / float2(size.zw));
	out0[id.xy] = float4(c, 0.0);
}

[numthreads(8, 8, 1)]
void cs_composite(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	out0[id.xy] = composite(int2(id.xy));
}
)HLSL";

} // namespace flare::shaders
