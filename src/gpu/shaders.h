#pragma once
// 埋め込みHLSL。読み込み時に D3DCompile で一度だけコンパイルする。
// 色の約束:
//   - 本体の画像は sRGB などの「値」・乗算済みα
//   - 光は計算用の色空間のリニアで作り(RGBA16F)、書き出すときに入力の色空間の値へ戻す

namespace flare::shaders {

// レンズ要素:四角形をインスタンス描画して、HDR の作業用テクスチャに加算する。
// FAMILY ごとに別のピクセルシェーダーになる(番号は flare/layout.h の Family と同じ)。
// 0=単純な形 1=模様 2=画像 3=レンズの汚れ 4=レンズの汚れ(焼いておいた模様を読む)
inline constexpr const char kElementHlsl[] = R"HLSL(
#define GAUSS_EXTENT 2.5
#define PI 3.14159265
#ifndef FAMILY
#define FAMILY 0
#endif

cbuffer ViewCB : register(b0) {
	float4 view;   // 1/幅, 1/高さ, 画面の外に足した幅, 高さ
	float4 to0, to1, to2;   // 画像の色: sRGB のリニア → 計算
};

struct VSIn {
	float4 a0 : INST0;   // 中心 xy, 向き cos sin
	float4 a1 : INST1;   // 四角形の範囲 min xy, max xy
	float4 a2 : INST2;   // 形, 色収差, 1ピクセルを分ける数(負のとき), スクリーン(重ねる数の逆数)
	float4 a3 : INST3;   // 円の範囲の半分(負なら全周), ぼかし, 向き, 虹色の量
	float4 p0 : INST4;
	float4 p1 : INST5;
	float4 p2 : INST6;
	float4 q : INST7;
	float4 c0 : INST8;   // 色(rgb)と位置
	float4 c1 : INST9;
	float4 c2 : INST10;
	float4 c3 : INST11;
	float4 motion : INST12;   // シャッターが開いている間の動き: 平行移動 xy, 回転, 大きさの伸び
	uint vid : SV_VertexID;
};
struct VSOut {
	float4 pos : SV_Position;
	float2 l : TEXCOORD0;                    // 要素の座標(ピクセル)
	nointerpolation float4 a2 : TEXCOORD1;
	nointerpolation float4 a3 : TEXCOORD2;
	nointerpolation float4 p0 : TEXCOORD3;
	nointerpolation float4 p1 : TEXCOORD4;
	nointerpolation float4 p2 : TEXCOORD5;
	nointerpolation float4 c0 : TEXCOORD6;
	nointerpolation float4 c1 : TEXCOORD7;
	nointerpolation float4 c2 : TEXCOORD8;
	nointerpolation float4 c3 : TEXCOORD9;
	nointerpolation float4 q : TEXCOORD10;
	nointerpolation float4 motion : TEXCOORD11;
};

VSOut vs_element(VSIn i) {
	float2 k = float2((i.vid & 1) != 0 ? 1.0 : 0.0, (i.vid & 2) != 0 ? 1.0 : 0.0);
	float2 l = lerp(i.a1.xy, i.a1.zw, k);
	float2 p = i.a0.xy + float2(l.x * i.a0.z - l.y * i.a0.w, l.x * i.a0.w + l.y * i.a0.z) + view.zw;
	VSOut o;
	o.pos = float4(p.x * view.x * 2.0 - 1.0, 1.0 - p.y * view.y * 2.0, 0.0, 1.0);
	o.l = l;
	o.a2 = i.a2;
	o.a3 = i.a3;
	o.p0 = i.p0;
	o.p1 = i.p1;
	o.p2 = i.p2;
	o.c0 = i.c0;
	o.c1 = i.c1;
	o.c2 = i.c2;
	o.c3 = i.c3;
	o.q = i.q;
	o.motion = i.motion;
	return o;
}

// GAUSS_EXTENT で値も傾きも 0 になるガウス。q = (距離 / 太さ)^2
float gauss(float q) {
	float w = saturate(1.0 - q / (GAUSS_EXTENT * GAUSS_EXTENT));
	return exp(-q) * w * w;
}
// gauss(x * x) を 0 から x(0 以上)まで足し合わせたもの
float gauss_sum(float x) {
	x = min(x, GAUSS_EXTENT);
	float d = 1.0 + x * (0.278393 + x * (0.230389 + x * (0.000972 + x * 0.078108)));
	d *= d;
	return 0.761446 * (1.0 - 1.0 / (d * d)) + exp(-x * x) * x * (0.1408 - 0.0128 * x * x);
}
// gauss(x * x) の、a から b までの平均
float gauss_mean(float a, float b) {
	if (abs(b - a) < 0.5) {
		float m = (a + b) * 0.5;
		return (gauss(a * a) + 4.0 * gauss(m * m) + gauss(b * b)) / 6.0;
	}
	return (sign(b) * gauss_sum(abs(b)) - sign(a) * gauss_sum(abs(a))) / (b - a);
}

// +X からの角度(0〜π)の近似。誤差は 0.0003 ラジアン以下。中心でも値が決まる
float angle_abs(float2 v) {
	float2 a = abs(v);
	float t = min(a.x, a.y) / max(max(a.x, a.y), 1e-6);
	float s = t * t;
	float r = ((-0.0464964749 * s + 0.15931422) * s - 0.327622764) * s * t + t;
	r = a.y > a.x ? 1.57079633 - r : r;
	return v.x < 0.0 ? PI - r : r;
}
float angle_of(float2 v) { return v.y < 0.0 ? -angle_abs(v) : angle_abs(v); }

// 円の範囲(Circular Completion)
float arc_mask(float2 n, float4 a3) {
	if (a3.x < 0.0) return 1.0;
	float c = cos(a3.z), s = sin(a3.z);
	float ang = angle_abs(float2(n.x * c + n.y * s, n.y * c - n.x * s));
	return 1.0 - smoothstep(a3.x - a3.y * 0.5, a3.x + a3.y * 0.5, ang);
}

float hash2(float2 p) {
	float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return frac((p3.x + p3.y) * p3.z);
}
float2 hash22(float2 p) { return float2(hash2(p), hash2(p + 57.31)); }
float noise2(float2 p) {
	float2 b = floor(p);
	float2 f = p - b;
	f = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(hash2(b), hash2(b + float2(1.0, 0.0)), f.x), lerp(hash2(b + float2(0.0, 1.0)), hash2(b + float2(1.0, 1.0)), f.x), f.y);
}
// 円周に沿った継ぎ目の無いノイズ。turn = 角度 / 2π、cells = 1周の山の数
float ring_raw(float turn, float cells, float evo, float seed) {
	float x = frac(turn) * cells;
	float b = floor(x);
	float f = x - b;
	f = f * f * (3.0 - 2.0 * f);
	float b1 = b + 1.0 >= cells ? 0.0 : b + 1.0;
	float e = floor(evo);
	float g = evo - e;
	g = g * g * (3.0 - 2.0 * g);
	float2 k0 = float2(b, e * 13.0 + seed);
	float2 k1 = float2(b1, e * 13.0 + seed);
	float n0 = lerp(hash2(k0), hash2(k1), f);
	float n1 = lerp(hash2(k0 + float2(0.0, 13.0)), hash2(k1 + float2(0.0, 13.0)), f);
	return lerp(n0, n1, g);
}
// width = 1ピクセルが角度で何周分か。山がそれより細かくなる中心では平均の 0.5 に近づける
float ring_soft(float raw, float cells, float width) { return lerp(0.5, raw, saturate(1.5 - 1.5 * cells * width)); }
float ring_noise(float turn, float cells, float evo, float seed, float width) { return ring_soft(ring_raw(turn, cells, evo, seed), cells, width); }

// 色収差では、大きさだけを変えた形を何枚も重ねる。中心から見た角度で決まるものは同じなので、先に1回だけ求める
struct Fixed {
	float arc;       // 円の範囲
	float edge;      // 絞りの形: 中心から辺までの近さ / 火線: 片側への集まり
	float4 n0;       // 円周に沿ったノイズ
	float2 n1;
	float3 cloud;    // 絞りの形のむら: 大きさのずれ t での値を t の2次式で表したもの
	float t;         // 今重ねている1枚の、大きさのずれ(-1〜1)
	bool empty;      // どの大きさでも何も描かない
	float2 sweep;    // 動いている形: 前後にこれだけ動く間の平均を求める(要素の座標)。0 なら止まっている
	float2 ends;     // sweep の始まりと終わりでの edge
	float2 gx, gy;   // 隣のピクセルとの差
};
Fixed no_fixed() {
	Fixed k;
	k.arc = 1.0;
	k.edge = 1.0;
	k.n0 = float4(0.0, 0.0, 0.0, 0.0);
	k.n1 = float2(0.0, 0.0);
	k.cloud = float3(0.0, 0.0, 0.0);
	k.t = 0.0;
	k.empty = false;
	k.sweep = float2(0.0, 0.0);
	k.ends = float2(1.0, 1.0);
	k.gx = float2(1.0, 0.0);
	k.gy = float2(0.0, 1.0);
	return k;
}

#if FAMILY == 0
// 絞りの形のむらのうち、コーティングの濃淡
float cloud_at(float2 n, float seed) { return noise2(n * 2.7 + seed) * 0.65 + noise2(n * 7.1 + seed) * 0.35; }
// 色収差が小さければ、むらは3か所だけ求めて間を補う(8か所で求めるのと見分けがつかない)
bool few_clouds(VSOut i) { return i.p2.z > 0.0 && i.a2.y > 0.0 && i.a2.y <= 0.1; }

// 絞りの形: 向き n での、中心から辺までの近さ
float iris_edge(float2 n, VSOut i) {
	float seg = 2.0 * PI / i.p0.z;
	float a = angle_abs(n);
	// 絶対値の角度で折り返せるように、頂点を +X に置く
	a = abs(a - seg * floor(a / seg + 0.5));
	return lerp(cos(a) + sin(a) * i.p0.w, 1.0, i.p1.x);
}
// 絞りの形: 中心 0、ふち 1
float iris_at(float2 n, float edge, VSOut i) {
	float f = length(n) * edge;
	// レンズの縁の影: q = 中心 xy, 半径(0 なら無し)。重なった所だけが残る
	return i.q.z > 0.0 ? max(f, 1.0 + length(n - i.q.xy) - i.q.z) : f;
}
// ふちのぼかし。f が a から b まで変わる間の平均
float iris_rim(float f, float soft) { return 1.0 - smoothstep(1.0 - soft, 1.0 + soft, f); }
float iris_rim_sum(float f, float soft) {
	float x = saturate((f - 1.0 + soft) / (2.0 * soft));
	return f - 2.0 * soft * x * x * x * (1.0 - 0.5 * x) - max(f - 1.0 - soft, 0.0);
}
float iris_rim_mean(float a, float b, float soft) {
	if (abs(b - a) < 0.05 * soft) return iris_rim((a + b) * 0.5, soft);
	return (iris_rim_sum(b, soft) - iris_rim_sum(a, soft)) / (b - a);
}
// 輪: 半径からのずれ d での明るさと、a から b まで変わる間の平均
float ring_at(float d, VSOut i) {
	float e = max(abs(d) - i.p0.z, 0.0) / (d < 0.0 ? i.p0.w : i.p1.x);
	return gauss(e * e);
}
float ring_sum(float d, VSOut i) {
	float soft = d < 0.0 ? i.p0.w : i.p1.x;
	return sign(d) * (min(abs(d), i.p0.z) + soft * gauss_sum(max(abs(d) - i.p0.z, 0.0) / soft));
}
float ring_mean(float a, float b, VSOut i) {
	if (abs(b - a) < 0.25 * min(i.p0.w, i.p1.x)) return ring_at((a + b) * 0.5, i);
	return (ring_sum(b, i) - ring_sum(a, i)) / (b - a);
}

Fixed fixed_of(float2 l, VSOut i, Fixed k) {
	bool ray = i.a2.x > 0.5 && i.a2.x < 1.5;
	if (ray || i.a2.x > 3.5) return k;
	float2 n = l / i.p0.xy;
	k.arc = arc_mask(n, i.a3);
	k.empty = k.arc <= 0.0;
	if (i.a2.x > 2.5) {
		k.edge = iris_edge(n, i);
		float f = length(n) * k.edge;
		if (dot(abs(k.sweep), 1.0) > 0.0) {
			float2 n0 = (l - k.sweep) / i.p0.xy, n1 = (l + k.sweep) / i.p0.xy;
			k.ends = float2(iris_edge(n0, i), iris_edge(n1, i));
			f = min(f, min(length(n0) * k.ends.x, length(n1) * k.ends.y));
		}
		if (f > (1.0 + i.p1.y) * (1.0 + i.a2.y)) k.empty = true;
		if (!k.empty && few_clouds(i)) {
			float inner = cloud_at(n / (1.0 - i.a2.y), i.p2.w), mid = cloud_at(n, i.p2.w), outer = cloud_at(n / (1.0 + i.a2.y), i.p2.w);
			k.cloud = float3(mid, (outer - inner) * 0.5, (outer + inner) * 0.5 - mid);
		}
	}
	return k;
}
// 形の明るさ(x)と、グラデーションの位置(y)
float2 shape(float2 l, VSOut i, Fixed k) {
	float2 o = float2(0.0, 0.0);
	if (i.a2.x < 0.5) {
		// Glow: p0 = 半径 xy, 芯, 減衰。端で値も傾きも 0
		float2 n = l / i.p0.xy;
		float r2 = dot(n, n);
		float w = saturate(1.0 - r2);
		o.x = pow(1.0 + r2 / (i.p0.z * i.p0.z), -i.p0.w) * w * w * k.arc;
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
		// 細い線は、半ピクセル離れた2か所の平均にする。線が縦横に動いても、明るさがピクセルの周期でゆれない
		float2 y = l.y + float2(-0.25, 0.25) * saturate(2.0 - s1 / i.p1.y);
		y = (y * y + back * back) / (s1 * s1);
		o.x = 0.5 * (gauss(y.x) + gauss(y.y)) * (s / s1) * exp(-i.p0.w * soft) * w * w;
		o.y = a;
	} else if (i.a2.x < 2.5) {
		// Ring: p0 = 半径 xy, 平らな部分の半分, 内側のぼかし / p1 = 外側のぼかし
		float2 n = l / i.p0.xy;
		float d = length(n) - 1.0;
		float inner = i.p0.z + i.p0.w * GAUSS_EXTENT;
		float outer = i.p0.z + i.p1.x * GAUSS_EXTENT;
		if (dot(abs(k.sweep), 1.0) > 0.0) {
			float d0 = length((l - k.sweep) / i.p0.xy) - 1.0, d1 = length((l + k.sweep) / i.p0.xy) - 1.0;
			o.x = (ring_mean(d0, d, i) + ring_mean(d, d1, i)) * 0.5 * k.arc;
			d = (max(min(d, min(d0, d1)), -inner) + min(max(d, max(d0, d1)), outer)) * 0.5; // 色は、輪にかかった所の真ん中で決める
		} else {
			o.x = ring_at(d, i) * k.arc;
		}
		o.y = saturate((d + inner) / (inner + outer));
	} else if (i.a2.x < 3.5) {
		// 絞りの形: p0 = 半径 xy, 角の数, 辺の傾き / p1 = 丸み, ふちのぼかし, 塗り, ふちへの偏り / p2 = 線の明るさ, 線の太さ, むら, シード
		float2 n = l / i.p0.xy;
		float r = length(n);
		float f = iris_at(n, k.edge, i);
		float line_at = 1.0 - i.p2.y * 1.5;   // ふちの線の真ん中
		float rim, rim_line;
		if (dot(abs(k.sweep), 1.0) > 0.0) {
			float f0 = iris_at((l - k.sweep) / i.p0.xy, k.ends.x, i), f1 = iris_at((l + k.sweep) / i.p0.xy, k.ends.y, i);
			float lo = min(f, min(f0, f1)), hi = max(f, max(f0, f1));
			if (lo >= 1.0 + i.p1.y) return o;
			rim = (iris_rim_mean(f0, f, i.p1.y) + iris_rim_mean(f, f1, i.p1.y)) * 0.5;
			rim_line = (gauss_mean((f0 - line_at) / i.p2.y, (f - line_at) / i.p2.y) + gauss_mean((f - line_at) / i.p2.y, (f1 - line_at) / i.p2.y)) * 0.5 * iris_rim(clamp(line_at, lo, hi), i.p1.y);
			f = (lo + min(hi, 1.0 + i.p1.y)) * 0.5;
		} else {
			if (f >= 1.0 + i.p1.y) return o;
			float d = (f - line_at) / i.p2.y;
			rim = iris_rim(f, i.p1.y);
			rim_line = gauss(d * d) * rim;
		}
		float s = saturate(f);
		float v = i.p1.z * lerp(1.0, s * s * s, i.p1.w) * rim + i.p2.x * rim_line;
		// むら: ガラスの同心円の跡と、コーティングの濃淡
		if (i.p2.z > 0.0) {
			float rings = noise2(float2(r * 26.0, i.p2.w));
			float cloud;
			if (few_clouds(i)) cloud = k.cloud.x + k.t * (k.cloud.y + k.t * k.cloud.z);
			else cloud = cloud_at(n, i.p2.w);
			v *= lerp(1.0, 0.35 + 1.3 * (rings * 0.45 + cloud * 0.55), i.p2.z);
		}
		o.x = v * k.arc;
		o.y = s;
	} else {
		// 帯: p0 = 長さの半分, 太さの半分, 端のぼかし, 横のぼかし
		float2 n = abs(l) / i.p0.xy;
		o.x = (1.0 - smoothstep(1.0 - i.p0.z, 1.0, n.x)) * (1.0 - smoothstep(1.0 - i.p0.w, 1.0, n.y));
		o.y = saturate(n.x);
	}
	return o;
}
#endif

// (MSVC は1つの文字列が約16KBまでなので、ここで分ける)
)HLSL" R"HLSL(
#if FAMILY >= 3
// レンズの模様。q = 模様の大きさを 1 とした画面の位置
float lens_dust(float2 q, float seed) {
	float v = 0.0;
	float size = 0.16;
	for (int k = 0; k < 3; k++) {
		float2 g = q / size + seed + float(k) * 19.7;
		float2 b = floor(g);
		for (int j = 0; j < 9; j++) {
			float2 c = b + float2(float(j % 3) - 1.0, float(j / 3) - 1.0);
			float2 h = hash22(c);
			float r = 0.05 + 0.4 * h.x * h.x * h.x;
			float d = length(g - c - 0.5 - (hash22(c + 7.7) - 0.5) * 0.7) / r;
			// ぼけた玉: うすい円と、少し明るいふち
			float disc = (1.0 - smoothstep(0.75, 1.0, d)) * (0.45 + 0.55 * smoothstep(0.45, 0.85, d));
			v += disc * h.y * h.y * h.y * h.y * (0.4 + 0.6 * (1.0 - h.x));
		}
		size *= 0.42;
	}
	return v;
}
float lens_scratch(float2 q, float seed, float px) {
	float v = 0.0;
	for (int k = 0; k < 4; k++) {
		float t = (hash2(float2(float(k), seed)) - 0.5) * PI;
		float c = cos(t), s = sin(t);
		float2 u = float2(q.x * c + q.y * s, q.y * c - q.x * s);
		float2 cell = float2(0.37, 0.09);
		float2 b = floor(u / cell + seed);
		float2 h = hash22(b + float(k) * 31.0);
		float2 f = frac(u / cell + seed);
		// 少し曲がった細い線。区画の端では消える
		float y = (f.y - 0.2 - 0.6 * h.x - (f.x - 0.5) * (f.x - 0.5) * (hash2(b + 9.0) - 0.5) * 2.0) * cell.y;
		float w = max(0.0011, px);
		float ends = smoothstep(0.02, 0.3, f.x) * (1.0 - smoothstep(0.7, 0.98, f.x));
		v += gauss(y * y / (w * w)) * (0.0011 / w) * ends * (h.y > 0.78 ? hash2(b + 5.0) : 0.0);
	}
	return v;
}

// 糸くず: 曲がった細い線。区画ごとに1本
float lens_fiber(float2 q, float seed, float px) {
	float v = 0.0;
	for (int k = 0; k < 3; k++) {
		float cell = 0.31 - 0.07 * float(k);
		float2 g = q / cell + seed * 1.3 + float(k) * 11.3;
		float2 b = floor(g);
		float2 h = hash22(b + 3.1);
		if (h.x > 0.42) continue;
		float t = h.y * 2.0 * PI;
		float2 f = g - b - 0.5 - (hash22(b + 6.7) - 0.5) * 0.3;
		float2 u = float2(f.x * cos(t) + f.y * sin(t), f.y * cos(t) - f.x * sin(t));
		float bend = (hash2(b + 5.3) - 0.5) * 1.6;
		float wave = 0.035 * sin(u.x * (9.0 + 14.0 * h.x) + h.y * 40.0);
		float d = (u.y - bend * (u.x * u.x - 0.04) - wave) * cell / sqrt(1.0 + 4.0 * bend * bend * u.x * u.x);
		float w = max(0.0016, px);
		float reach = 0.14 + 0.2 * hash2(b + 8.9);
		v += gauss(d * d / (w * w)) * (0.0016 / w) * (1.0 - smoothstep(reach * 0.8, reach, abs(u.x))) * (0.5 + 0.5 * h.y);
	}
	return v;
}
// 放射状の筋: 光の方へ向いた細かい傷だけが光る。筋の濃さはレンズの場所で変わる
float lens_rays(float2 d, float2 q, float seed, float px) {
	float r = length(d);
	float turn = angle_of(d) / (2.0 * PI);
	float width = px / (2.0 * PI * max(r, 1e-4));
	float a = ring_noise(turn, 160.0, 0.0, seed, width) * 0.6 + ring_noise(turn, 410.0, 0.0, seed + 41.0, width) * 0.4;
	// 筋ごとに始まりと終わりを変えて、端をなめらかに消す
	float from = ring_noise(turn, 90.0, 0.0, seed + 77.0, width) * 0.5;
	float ends = smoothstep(from, from + 0.35, r) * (1.0 - smoothstep(from + 0.7, from + 2.2, r));
	float2 m = q * 1.7 + seed;
	float n = noise2(m) * 0.7 + noise2(m * 2.3 + 4.7) * 0.3;
	float k = saturate((a - 0.5) * 3.6);
	return k * k * ends * lerp(0.15, 1.0, smoothstep(0.25, 0.75, n)) * 1.1;
}

// 光の位置によらない模様。画面に固定なので、焼いておいて使い回せる
float dirt_still(float2 q, VSOut i) {
	float seed = i.p2.y;
	float v = 0.0;
	if (i.p1.x > 0.0) v += i.p1.x * lens_dust(q, seed);
	if (i.p1.y > 0.0) v += i.p1.y * lens_scratch(q, seed, 0.75 / i.p0.w);
	if (i.p1.z > 0.0) {
		float2 m = q * 3.0 + seed;
		float n = noise2(m) * 0.5 + noise2(m * 2.3 + 3.1) * 0.3 + noise2(m * 5.7 + 9.2) * 0.2;
		v += i.p1.z * 0.3 * n * n;
	}
	if (i.q.x > 0.0) v += i.q.x * lens_fiber(q, seed, 0.75 / i.p0.w);
	return v;
}
float2 dirt_place(float2 l, VSOut i) {
	float c = cos(i.p1.w), s = sin(i.p1.w);
	return float2(l.x * c + l.y * s, l.y * c - l.x * s) / i.p0.w;
}
#if FAMILY == 4
Texture2D<float> baked : register(t0);
#endif
Fixed fixed_of(float2 l, VSOut i, Fixed k) {
#if FAMILY == 4
	k.edge = baked.Load(int3(int2(i.pos.xy), 0));
#else
	k.edge = dirt_still(dirt_place(l, i), i);
#endif
	return k;
}
float2 shape(float2 l, VSOut i, Fixed k) {
	// LensTexture: p0 = 光の位置 xy, 光の届く範囲, 模様の大きさ / p1 = ほこり, 傷, くもり, 回転 / q = 糸くず, 放射状の筋, -, 減衰
	float2 d = (l - i.p0.xy) / i.p0.z;
	float v = k.edge;
	if (i.q.y > 0.0) v += i.q.y * lens_rays(d, dirt_place(l, i), i.p2.y, (1.0 + length(k.sweep)) / i.p0.z);
	return float2(v * pow(1.0 + dot(d, d), -i.q.w), saturate(length(d) * 0.5));
}
float4 ps_bake(VSOut i) : SV_Target { return float4(dirt_still(dirt_place(i.l, i), i), 0.0, 0.0, 0.0); }
#endif

)HLSL" R"HLSL(
#if FAMILY == 1
// きらめき: 筋を1つずつゆらす。q = 量, 次の区間へ移った割合, 今と次の区間のシード
float twinkle_raw(float turn, float cells, float seed, float4 q) { return lerp(ring_raw(turn, cells, 0.0, seed + q.z), ring_raw(turn, cells, 0.0, seed + q.w), q.y); }
float twinkle(float raw, float cells, float width, float4 q) { return q.x <= 0.0 ? 1.0 : 1.0 - q.x * saturate((ring_soft(raw, cells, width) - 0.5) * 1.6 + 0.5); }

// 角度だけで決まるノイズ。n0, n1 の並びは shape で使うときと同じ
Fixed fixed_of(float2 l, VSOut i, Fixed k) {
	float evo = i.p2.x;
	float seed = i.p2.y;
	float2 n = l / i.p0.xy;
	float turn = angle_of(n) / (2.0 * PI);
	k.arc = arc_mask(n, i.a3);
	k.empty = k.arc <= 0.0;
	if (i.a2.x < 5.5) {
		float d = length(n) - 1.0;
		if (d < -i.p0.z - i.a2.y * 2.0 || d > i.p0.w + i.a2.y * (1.0 + i.p0.w)) k.empty = true;
		if (k.empty) return k;
		k.n0 = float4(ring_raw(turn, i.p1.x, evo, seed), ring_raw(turn, floor(i.p1.x * 0.31) + 3.0, evo, seed + 41.0),
			ring_raw(turn, i.p1.x, evo, seed + 77.0), ring_raw(turn, floor(i.p1.x * 0.17) + 3.0, evo, seed + 113.0));
		if (i.q.x > 0.0) k.n1.x = twinkle_raw(turn, floor(i.p1.x * 0.5) + 2.0, seed, i.q);
	} else if (i.a2.x < 6.5) {
		if (length(n) >= 1.0 + i.a2.y) k.empty = true;
		if (k.empty) return k;
		k.n0 = float4(ring_raw(turn, i.p1.x, evo, seed), ring_raw(turn, floor(i.p1.x * 2.3), evo * 1.3, seed + 41.0),
			ring_raw(turn, floor(i.p1.x * 6.1), evo * 1.7, seed + 77.0), ring_raw(turn, floor(i.p1.x * 0.7) + 2.0, evo, seed + 131.0));
		if (i.q.x > 0.0) k.n1.x = twinkle_raw(turn, i.p1.x, seed, i.q);
	} else {
		if (i.p1.z > 0.0) k.n1 = float2(ring_raw(turn, 90.0, evo, seed), ring_raw(turn, 230.0, evo, seed + 41.0));
		float side = 0.5 + 0.5 * n.x / max(length(n), 1e-4);
		k.edge = i.p0.w > 0.0 ? pow(max(side, 1e-4), 1.0 + 5.0 * i.p0.w) : 1.0;
	}
	return k;
}
float2 shape(float2 l, VSOut i, Fixed k) {
	float2 o = float2(0.0, 0.0);
	float2 n = l / i.p0.xy;
	float r = length(n);
	// 動いている間に通りすぎる筋も、細かすぎて見えない筋と同じように平均に近づける
	float2 m = k.sweep / i.p0.xy;
	float still = 1.0 / (2.0 * PI * max(r * i.p2.z, 0.5));
	float width = still + 0.4 * abs(n.x * m.y - n.y * m.x) / (PI * max(r * r, 1e-6));
	// 筋の明るさは2乗で決まるので、平均に近づけると暗くなる。動いて薄れた分を戻す量
	float k0 = saturate(1.5 - 1.5 * i.p1.x * still), k1 = saturate(1.5 - 1.5 * i.p1.x * width);
	float lost = k0 * k0 - k1 * k1;
	if (i.a2.x < 5.5) {
		// Hoop: p0 = 半径 xy, 内側の幅, 外側の幅 / p1 = 線の細かさ, 濃淡, 長さのばらつき
		float d = r - 1.0;
		if (d < -i.p0.z || d > i.p0.w) return o;
		float a = ring_soft(k.n0.x, i.p1.x, width) * 0.65 + ring_soft(k.n0.y, floor(i.p1.x * 0.31) + 3.0, width) * 0.35;
		float b = ring_soft(k.n0.z, i.p1.x, width) * 0.5 + ring_soft(k.n0.w, floor(i.p1.x * 0.17) + 3.0, width) * 0.5;
		float reach = (d < 0.0 ? i.p0.z : i.p0.w) * (1.0 - i.p1.z * b);
		float t = saturate(1.0 - abs(d) / reach);
		float s = saturate(a * 1.6 - 0.3);
		o.x = t * t * t * lerp(1.0, (s * s + 0.05 * lost) * 2.4, i.p1.y) * twinkle(k.n1.x, floor(i.p1.x * 0.5) + 2.0, width, i.q) * k.arc;
		o.y = saturate((d + i.p0.z) / (i.p0.z + i.p0.w));
	} else if (i.a2.x < 6.5) {
		// Shimmer: p0 = 半径 xy, 芯, 減衰 / p1 = 筋の細かさ, 濃淡, 細かい筋, 長さのばらつき
		if (r >= 1.0) return o;
		float a = ring_soft(k.n0.x, i.p1.x, width);
		float b = ring_soft(k.n0.y, floor(i.p1.x * 2.3), width);
		float c = ring_soft(k.n0.z, floor(i.p1.x * 6.1), width);
		float m = lerp(a, a * 0.5 + b * 0.3 + c * 0.2, i.p1.z);
		m = lerp(0.5, m, smoothstep(0.0, 0.12, r));   // 中心に筋が集まって見えないようにする
		float s = saturate((m - 0.5) * 2.2 + 0.5);
		float len = 1.0 - i.p1.w * (1.0 - ring_soft(k.n0.w, floor(i.p1.x * 0.7) + 2.0, width));
		float w = saturate(1.0 - r * r / (len * len));
		o.x = pow(1.0 + r * r / (i.p0.z * i.p0.z), -i.p0.w) * w * w * lerp(1.0, (s * s + lerp(0.15, 0.07, i.p1.z) * lost) * 2.2, i.p1.y) * twinkle(k.n1.x, i.p1.x, width, i.q) * k.arc;
		o.y = r;
	} else {
		// Caustic: p0 = 半径 xy, 曲がり, 片側への集まり / p1 = ふちの鋭さ, 内側への広がり, 細かい筋
		// 光が折り重なる線(火線)は、線の片側で 1/√距離 で明るい。少しずつずれた線を4本重ねる
		if (r >= 1.1) return o;
		float v = 0.0;
		float amp = 1.0;
		float sharp = max(i.p1.x, abs(dot(n, m)) / max(r, 1e-3) * 1.2);   // 動く間に線が通りすぎる幅より鋭くしない
		for (int j = 0; j < 4; j++) {
			float shift = i.p0.z * 0.3 * float(j) / (1.0 + 0.25 * float(j));
			float d = (1.0 - shift * 1.35) - length(n - float2(shift, 0.0));   // 内側が正
			float e = d / sharp;
			float inside = 1.0 / sqrt(1.0 + max(e, 0.0)) * exp(-max(d, 0.0) / (i.p1.y * 0.5));
			float outside = gauss(min(e, 0.0) * min(e, 0.0) * 4.0);
			v += amp * inside * outside;
			amp *= 0.5;
		}
		if (i.p1.z > 0.0) v *= lerp(1.0, 0.3 + 1.4 * (ring_soft(k.n1.x, 90.0, width) * 0.6 + ring_soft(k.n1.y, 230.0, width) * 0.4), i.p1.z);
		float w = saturate((1.1 - r) * 10.0);
		o.x = v * pow(i.p1.x / sharp, 0.4) * k.edge * w * smoothstep(0.0, 0.25, r) * k.arc;
		o.y = saturate(r);
	}
	return o;
}
#endif

float ease(float x, float a, float b) {
	float t = saturate((x - a) / max(b - a, 1e-4));
	return t * t * (3.0 - 2.0 * t);
}
float3 rainbow(float x) {
	float3 w = max(1.0 - abs(x - float3(0.85, 0.5, 0.15)) / 0.45, 0.0);
	return 2.4 * w * w * (3.0 - 2.0 * w);
}
float3 gradient(float x, VSOut i) {
	float3 c = i.c0.rgb;
	c = lerp(c, i.c1.rgb, ease(x, i.c0.w, i.c1.w));
	c = lerp(c, i.c2.rgb, ease(x, i.c1.w, i.c2.w));
	c = lerp(c, i.c3.rgb, ease(x, i.c2.w, i.c3.w));
	return c * lerp(float3(1.0, 1.0, 1.0), rainbow(x), i.a3.w);
}

#if FAMILY == 2
Texture2D<float4> media : register(t0);
SamplerState lin_border : register(s0);
SamplerState lin_mirror : register(s1);
// 画像の色を、計算の色空間のリニアにする。q.x = 乗算済みαか
float3 picture(float4 t, float black, VSOut i) {
	float3 c = max(t.rgb, 0.0);
	if (i.q.x > 0.5) c /= max(t.a, 1e-4);
	if (i.p0.w < 0.5) c = c <= 0.04045 ? c / 12.92 : pow(max((c + 0.055) / 1.055, 0.0), 2.4);
	c = max(c - black, 0.0) / (1.0 - black) * saturate(t.a);
	return float3(dot(to0.xyz, c), dot(to1.xyz, c), dot(to2.xyz, c));
}
Fixed fixed_of(float2 l, VSOut i, Fixed k) { return k; }
float3 lit(float2 l, VSOut i, Fixed k) {
	// レンズの画像: p0 = 光の位置 xy, 光の届く範囲, 値がリニアか / p1 = 大きさの半分 xy, -, 回転 / q.w = 減衰
	// 画像: p0 = 大きさの半分 xy, 黒レベル, 値がリニアか
	bool lens = i.a2.x > 9.5;
	float c = cos(i.p1.w), s = sin(i.p1.w);
	float2 n = lens ? float2(l.x * c + l.y * s, l.y * c - l.x * s) / i.p1.xy : l / i.p0.xy;
	float2 uv = n * 0.5 + 0.5;
	float2 gx = lens ? float2(k.gx.x * c + k.gx.y * s, k.gx.y * c - k.gx.x * s) / i.p1.xy * 0.5 : k.gx / i.p0.xy * 0.5;
	float2 gy = lens ? float2(k.gy.x * c + k.gy.y * s, k.gy.y * c - k.gy.x * s) / i.p1.xy * 0.5 : k.gy / i.p0.xy * 0.5;
	if (lens) {
		float2 d = (l - i.p0.xy) / i.p0.z;
		return picture(media.SampleGrad(lin_mirror, uv, gx, gy), 0.0, i) * gradient(saturate(length(d) * 0.5), i) * pow(1.0 + dot(d, d), -i.q.w);
	}
	return picture(media.SampleGrad(lin_border, uv, gx, gy), i.p0.z, i) * gradient(saturate(length(n)), i) * arc_mask(n, i.a3);
}
#else
float3 lit(float2 l, VSOut i, Fixed k) {
	float2 g = shape(l, i, k);
	return gradient(g.y, i) * g.x;
}
#endif

// 要素の座標 l での色。色収差があれば重ねる
float3 colored(float2 l, VSOut i, Fixed k) {
	k = fixed_of(l, i, k);
	float2 sweep = k.sweep;
	float3 c = float3(0.0, 0.0, 0.0);
	if (k.empty) {
		// 四角形の隅など、何も無い所
	} else if (i.a2.y > 0.0) {
		// 色収差: 大きさを少しずつ変えて8回重ね、外を赤・内を青に寄せる(なめらかな虹になる)
		float3 total = float3(0.0, 0.0, 0.0);
		for (int j = 0; j < 8; j++) {
			float t = (float(j) - 3.5) / 3.5;   // -1(内)〜 1(外)
			float3 w = max(1.0 - abs(t - float3(0.55, 0.0, -0.55)) / 0.7, 0.0);
			k.t = t;
			k.sweep = sweep / (1.0 + i.a2.y * t);
			c += lit(l / (1.0 + i.a2.y * t), i, k) * w;
			total += w;
		}
		c /= total;
	} else {
		c = lit(l, i, k);
	}
	return c;
}

)HLSL" R"HLSL(
//--- モーションブラー ---
// シャッターが開いている間(時刻 -0.5〜0.5)に、ピクセルから見た形の上の点は、l から l - v t へ直線で動く。
// 形にかかる間だけを、形の変わり方に合わせて選んだ何か所かで求めて平均する。
// 四角形を何枚も重ねるのと違って、速く動いても粒々に分かれず、遅い所や遠い所は1か所で済む
struct Sweep {
	float from, to;        // 形にかかる間
	float gap_at, gap;     // そのうち、輪の内側の穴を通る間(始まりと長さ)
	float center, width;   // width が正なら、center の近くほど細かく調べる
	float count;           // 調べる数
};
// x - v t が lo〜hi に入る間
void inside_slab(float x, float v, float lo, float hi, inout Sweep s) {
	if (abs(v) < 1e-5) {
		if (x < lo || x > hi) s.to = s.from;
		return;
	}
	float a = (x - lo) / v, b = (x - hi) / v;
	s.from = max(s.from, min(a, b));
	s.to = max(min(s.to, max(a, b)), s.from);
}
// 原点から半径 r の円に n - u t が入る間
float2 inside_circle(float2 n, float2 u, float r) {
	float a = max(dot(u, u), 1e-12), b = dot(n, u), c = dot(n, n) - r * r;
	float d = b * b - a * c;
	if (d <= 0.0) return float2(0.0, 0.0);
	d = sqrt(d);
	// 引き算で桁が落ちないほうから求める
	float e = b < 0.0 ? b - d : b + d;
	float t0 = e / a, t1 = c / (abs(e) > 1e-12 ? e : 1e-12);
	return float2(min(t0, t1), max(t0, t1));
}
void keep_circle(float2 n, float2 u, float r, inout Sweep s) {
	float2 t = inside_circle(n, u, r);
	s.from = clamp(t.x, s.from, s.to);
	s.to = clamp(t.y, s.from, s.to);
}
// (1 + 距離^2 / core^2)^-falloff の形: 芯に近づく時刻のまわりを細かく調べる
void near_core(float2 n, float2 u, float core, float falloff, float most, inout Sweep s) {
	core /= falloff > 1.0 ? sqrt(falloff) : max(falloff, 0.1);
	float a = max(dot(u, u), 1e-12);
	s.center = dot(n, u) / a;
	float2 d = n - u * s.center;
	s.width = sqrt((dot(d, d) + core * core) / a);
	float y0 = s.from - s.center, y1 = s.to - s.center;
	s.count = clamp(ceil(angle_abs(float2(s.width * s.width + y0 * y1, s.width * (y1 - y0))) * most / PI), 1.0, most);
	s.count = max(s.count, min(ceil((s.to - s.from) * length(u) * 5.0), most));   // 通り道の延長の上では、向きは変わらないが距離が変わる
}
// 円周に cells 本ある筋を横切る数に合わせて、調べる数を増やす
void cross_lines(float2 n, float2 u, float cells, float most, inout Sweep s) {
	s.count = max(s.count, min(ceil((s.to - s.from) * abs(n.x * u.y - n.y * u.x) / max(dot(n, n), 1e-6) * cells * 0.4), most));
}
Sweep sweep_of(float2 l, float2 v, VSOut i) {
	Sweep s;
	s.from = -0.5;
	s.to = 0.5;
	s.gap_at = 0.0;
	s.gap = 0.0;
	s.center = 0.0;
	s.width = 0.0;
	s.count = 1.0;
	if (dot(abs(i.motion), 1.0) <= 0.0) return s;
	float wide = 1.0 + i.a2.y;       // 色収差で広がる分
	float2 n = l / i.p0.xy, u = v / i.p0.xy;
#if FAMILY == 0
	if (i.a2.x < 0.5) {
		keep_circle(n, u, wide, s);
		near_core(n, u, i.p0.z, i.p0.w, 9.0, s);
	} else if (i.a2.x < 1.5) {
		float thick = max(i.p0.y, i.p1.y);
		inside_slab(l.x, v.x, (i.p1.x > 0.5 ? -i.p0.x : -GAUSS_EXTENT * thick) * wide, i.p0.x * wide, s);
		inside_slab(l.y, v.y, -(GAUSS_EXTENT * thick + 0.3) * wide, (GAUSS_EXTENT * thick + 0.3) * wide, s);
		// 先細りの線は、通る所の太さに合わせて絞りなおす
		float x0 = l.x - v.x * s.from, x1 = l.x - v.x * s.to;
		float a = x0 * x1 < 0.0 ? 0.0 : saturate(min(abs(x0), abs(x1)) / (i.p0.x * wide));
		thick = max(i.p0.y * pow(max(1.0 - a, 1e-4), i.p0.z), i.p1.y);
		inside_slab(l.y, v.y, -(GAUSS_EXTENT * thick + 0.3) * wide, (GAUSS_EXTENT * thick + 0.3) * wide, s);
		s.count = clamp(ceil((s.to - s.from) * max(abs(v.y) / (0.8 * thick), abs(v.x) * (3.0 + i.p0.w) / i.p0.x)), 1.0, 10.0);
	} else if (i.a2.x < 2.5) {
		keep_circle(n, u, (1.0 + i.p0.z + i.p1.x * GAUSS_EXTENT) * wide, s);
		s.count = clamp(ceil((s.to - s.from) * length(u) * 5.0), 1.0, 10.0);
	} else if (i.a2.x < 3.5) {
		keep_circle(n, u, (1.0 + i.p1.y) * wide, s);
		s.count = clamp(ceil((s.to - s.from) * length(u) * 5.0), 1.0, i.a2.y > 0.0 ? 6.0 : 10.0);
	} else {
		inside_slab(l.x, v.x, -i.p0.x * wide, i.p0.x * wide, s);
		inside_slab(l.y, v.y, -i.p0.y * wide, i.p0.y * wide, s);
		s.count = clamp(ceil((s.to - s.from) * max(abs(u.x), abs(u.y)) * 5.0), 1.0, 10.0);
	}
#elif FAMILY == 1
	if (i.a2.x < 5.5) {
		keep_circle(n, u, (1.0 + i.p0.w) * wide, s);
		float2 hole = clamp(inside_circle(n, u, max(1.0 - i.p0.z, 0.0) * (1.0 - i.a2.y)), s.from, s.to);
		s.gap_at = hole.x;
		s.gap = hole.y - hole.x;
		s.count = clamp(ceil((s.to - s.from - s.gap) * length(u) * 6.0 / (i.p0.z + i.p0.w)), 1.0, 16.0);
		cross_lines(n, u, i.p1.x, 16.0, s);
	} else if (i.a2.x < 6.5) {
		keep_circle(n, u, wide, s);
		near_core(n, u, i.p0.z, i.p0.w, 14.0, s);
		cross_lines(n, u, i.p1.x, 14.0, s);
	} else {
		keep_circle(n, u, 1.1 * wide, s);
		s.count = clamp(ceil((s.to - s.from) * length(u) * 9.0), 1.0, 16.0);
	}
#elif FAMILY == 2
	if (i.a2.x > 9.5) {
		near_core((l - i.p0.xy) / i.p0.z, i.motion.xy / i.p0.z, 1.0, i.q.w, 8.0, s);
	} else {
		inside_slab(l.x, v.x, -i.p0.x * wide, i.p0.x * wide, s);
		inside_slab(l.y, v.y, -i.p0.y * wide, i.p0.y * wide, s);
		s.count = clamp(ceil((s.to - s.from) * length(v) * 0.7), 1.0, i.a2.y > 0.0 ? 12.0 : 32.0);
	}
#else
	near_core((l - i.p0.xy) / i.p0.z, i.motion.xy / i.p0.z, 1.0, i.q.w, 8.0, s);
	if (i.q.y > 0.0) s.count = max(s.count, clamp(ceil(length(i.motion.xy) / 6.0), 1.0, 10.0));
#endif
	if (s.count < 1.5) s.width = 0.0;
	return s;
}
float3 moving(float2 l, VSOut i, Fixed k) {
	// 回転と伸び縮みの分は、中心から離れるほど速い
	float2 v = i.motion.xy + float2(l.x * i.motion.w - l.y * i.motion.z, l.y * i.motion.w + l.x * i.motion.z);
	Sweep s = sweep_of(l, v, i);
	float span = s.to - s.from - s.gap;
	if (span <= 0.0) return float3(0.0, 0.0, 0.0);
	float y0 = s.from - s.center, y1 = s.to - s.center;
	float turn0 = 0.0, turn = 0.0;
	if (s.width > 0.0) {
		turn0 = angle_of(float2(s.width, y0));
		turn = angle_abs(float2(s.width * s.width + y0 * y1, s.width * (y1 - y0)));
	}
	float3 c = float3(0.0, 0.0, 0.0);
#if FAMILY >= 3
	k = fixed_of(l, i, k);           // 動くのは光だけで、レンズの模様は止まっている
#endif
#if FAMILY >= 2
	float2 light = i.p0.xy;
#endif
	[loop] for (int j = 0; j < int(s.count); j++) {
		float x = (float(j) + 0.5) / s.count;
		float t = s.from + x * span, w = span / s.count;
		if (s.gap > 0.0 && t > s.gap_at) t += s.gap;
		if (s.width > 0.0) {
			float a = tan(clamp(turn0 + x * turn, -1.5705, 1.5705));
			t = clamp(s.center + s.width * a, s.from, s.to);
			w = s.width * (1.0 + a * a) * turn / s.count;
		}
#if FAMILY >= 3
		k.sweep = i.motion.xy * w * 0.5;
		i.p0.xy = light + i.motion.xy * t;
		c += lit(l, i, k) * w;
#elif FAMILY == 2
		bool lens = i.a2.x > 9.5;
		if (lens) i.p0.xy = light + i.motion.xy * t;
		c += colored(lens ? l : l - v * t, i, k) * w;
#else
		k.sweep = v * w * 0.5;
		c += colored(l - v * t, i, k) * w;
#endif
	}
	return c;
}

float4 ps_element(VSOut i) : SV_Target {
	Fixed k = no_fixed();
	k.gx = ddx(i.l);   // 分岐の中では求められないので、先に出しておく
	k.gy = ddy(i.l);
#if FAMILY < 2
	// ピクセルと同じくらい細かい形: 1ピクセルの中を n x n か所で求めて平均する。
	// 1か所だけだと、光が動いたときに点が光ったり消えたりしてちらつく
	int n = i.a2.z < -1.5 ? int(0.5 - i.a2.z) : 1;
	float3 c = float3(0.0, 0.0, 0.0);
	[loop] for (int m = 0; m < n * n; m++) {
		float2 o = (float2(float(m % n), float(m / n)) + 0.5) / float(n) - 0.5;
		c += moving(i.l + k.gx * o.x + k.gy * o.y, i, k);
	}
	c /= float(n * n);
#else
	float3 c = moving(i.l, i, k);
#endif
	if (dot(abs(c), 1.0) <= 0.0) discard;   // 足すものが無ければ、書き込みを省く
	// 計算の色空間によっては負の成分が出るが、足し合わせたあとで戻すのでそのまま残す
	if (i.a2.w > 0.0) {
		c = saturate(c);
		// 動きをいくつかに分けて重ねるときは、全部重ねて1回分になるように薄くする
		if (i.a2.w < 1.0) c = 1.0 - pow(max(1.0 - c, 0.0), i.a2.w);
	}
	return float4(c, 0.0);
}
)HLSL";

// 後処理:ブルーム(縮小 → 拡大しながら足す)と、合成(書き出し)
inline constexpr const char kPostHlsl[] = R"HLSL(
cbuffer PostCB : register(b0) {
	int4 size;       // 書く画像の幅・高さ / 読む画像の幅・高さ
	int4 opt;        // 合成: 出力 0=黒背景 1=透明 2=元画像に合成, トーンマッピング, 出力が8bitか, ブルームありか
	                 // 拡大: 小さい段を足すか
	float4 val;      // 合成: ブルームの強さ, ディザ, べきのガンマ(0 なら sRGB の曲線), 色収差 / 拡大: この段の重み
	float4 grade;    // 合成: コントラスト, 彩度, ブルームの画像の幅・高さ
	float4 map;      // 合成: 画面 → 作業用の画像の倍率, 画面の外に足した幅・高さ, 色収差を重ねる数の上限
	                 // ブルームの色収差: -, 中心 xy, 重ねる数の上限
	float4 to0, to1, to2;        // 入力のリニア → 計算
	float4 from0, from1, from2;  // 計算 → 入力のリニア
	float4 luma;     // w: 光の筋と照り返しを足すか
};
Texture2D<float4> tex0 : register(t0);
Texture2D<float4> tex1 : register(t1);
Texture2D<float4> tex2 : register(t2);
Texture2D<float4> tex3 : register(t3);   // 光の筋と照り返し(書く画像と同じ大きさ)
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
// 要素を足した画像を読むときに使う。光が強すぎて 16bit の上限を超えた所(無限大)を上限で止めて、
// 無限大 × 0 で壊れた値がにじみで広がらないようにする(min は、片方が NaN ならもう片方を返す)
float3 finite(float3 c) { return max(min(c, 60000.0), -60000.0); }

// 13タップの縮小
float3 down13(float2 p, float2 inv) {
	float3 c = tap(tex0, p, inv) * 0.125;
	c += (tap(tex0, p + float2(-1.0, -1.0), inv) + tap(tex0, p + float2(1.0, -1.0), inv)
		+ tap(tex0, p + float2(-1.0, 1.0), inv) + tap(tex0, p + float2(1.0, 1.0), inv)) * 0.125;
	c += (tap(tex0, p + float2(0.0, -2.0), inv) + tap(tex0, p + float2(-2.0, 0.0), inv)
		+ tap(tex0, p + float2(2.0, 0.0), inv) + tap(tex0, p + float2(0.0, 2.0), inv)) * 0.0625;
	c += (tap(tex0, p + float2(-2.0, -2.0), inv) + tap(tex0, p + float2(2.0, -2.0), inv)
		+ tap(tex0, p + float2(-2.0, 2.0), inv) + tap(tex0, p + float2(2.0, 2.0), inv)) * 0.03125;
	return finite(c);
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

// レンズ全体の色収差: 中心から離れるほど、赤を外へ・青を内へずらして重ねる。
// ずれが大きい所ほど細かく重ねて、細い線が何本にも分かれて見えないようにする。
// この幅(-8/7 〜 8/7)は、画面の外に足す幅の計算(flare_renderer.cpp の margin)でも使う
float3 spread(Texture2D<float4> t, float2 p, float2 mid, float2 inv, float limit) {
	float2 d = p - mid;
	float s = val.w * 0.1;
	int n = int(clamp(ceil(length(d) * s * (2.0 * 8.0 / 7.0) / 1.5), 4.0, limit));
	float3 c = float3(0.0, 0.0, 0.0);
	float3 total = float3(0.0, 0.0, 0.0);
	[loop] for (int k = 0; k < n; k++) {
		float x = ((float(k) + 0.5) / float(n) * 2.0 - 1.0) * (8.0 / 7.0);
		float3 w = max(1.0 - abs(x - float3(0.55, 0.0, -0.55)) / 0.7, 0.0);
		c += finite(tap(t, mid + d / (1.0 + s * x), inv)) * w;
		total += w;
	}
	return c / total;
}

// 要素を足し終えた光。レンズ全体の色収差・コントラスト・彩度を掛ける
float3 final_light(int2 id) {
	float2 p = (float2(id) + 0.5) * map.x + map.yz;
	float2 inv = 1.0 / float2(size.zw);
	float3 c;
	if (val.w > 0.0) c = spread(tex0, p, float2(size.xy) * 0.5 * map.x + map.yz, inv, map.w);
	else if (map.x < 1.0) c = finite(tap(tex0, p, inv));
	else c = finite(tex0.Load(int3(int2(p), 0)).rgb);
	// ブルームの色収差は、半分の大きさのうちに済ませてある(cs_spread)
	if (opt.w != 0) c += bspline(tex2, p * 0.5, 1.0 / grade.zw) * val.x;
	if (grade.x != 1.0) {
		// 中間の明るさ(0.18)を保って、暗い光を沈める/持ち上げる
		float l = max(dot(c, luma.xyz), 1e-7);
		c *= pow(l / 0.18, grade.x - 1.0);
	}
	if (grade.y != 1.0) c = lerp(dot(c, luma.xyz).xxx, c, grade.y);
	return c;
}

// 光(計算のリニア)と元画像(乗算済みの値)から、書き出す値を作る
float4 composite(int2 id) {
	float3 light = final_light(id);
	if (luma.w > 0.0) light += tex3.Load(int3(id, 0)).rgb;

	float4 b = float4(0.0, 0.0, 0.0, 0.0);
	float3 e;
	if (opt.x == 2) {
		// 元画像は「黒の上に重ねた見た目」としてリニアにし、光で増えた分だけを足す。
		// 光の無い所は元画像とまったく同じになる(LuminousGlow と同じ考え方)
		b = tex1.Load(int3(id, 0));
		if (dot(abs(light), 1.0) <= 0.0) return b;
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

// ブルームの色収差。なめらかなので、半分の大きさで掛ければ足りる
[numthreads(8, 8, 1)]
void cs_spread(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	out0[id.xy] = float4(spread(tex0, float2(id.xy) + 0.5, map.yz, 1.0 / float2(size.zw), map.w), 0.0);
}

[numthreads(8, 8, 1)]
void cs_composite(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	out0[id.xy] = composite(int2(id.xy));
}
)HLSL";

// 光源を探すために、画像を粗い升目に縮める。升目ごとに最大 16x16 点を読む
inline constexpr char kGridHlsl[] = R"HLSL(
cbuffer GridCB : register(b0) {
	int4 size;   // 升目の幅・高さ / 画像の幅・高さ
	int4 opt;    // 調べる値(GridValue), 不透明とみなすか
	float4 val;  // しきい値の下と上(sRGB の値)
};
Texture2D<float4> source : register(t0);
RWTexture2D<float4> grid : register(u0);

float3 to_linear(float3 c) {
	float3 lo = c / 12.92;
	float3 hi = pow(max((c + 0.055) / 1.055, 0.0), 2.4);
	return c <= 0.04045 ? lo : hi;
}

[numthreads(8, 8, 1)]
void cs_grid(uint3 id : SV_DispatchThreadID) {
	int2 cell = int2(id.xy);
	if (cell.x >= size.x || cell.y >= size.y) return;
	int2 from = cell * size.zw / size.xy;
	int2 span = max((cell + 1) * size.zw / size.xy - from, 1);
	int2 n = min(span, 16);
	float3 color = 0.0;
	float sum = 0.0, sum2 = 0.0, alpha = 0.0;
	[loop] for (int y = 0; y < n.y; y++) {
		[loop] for (int x = 0; x < n.x; x++) {
			float4 p = source.Load(int3(from + int2(x, y) * span / n, 0));
			float3 c = to_linear(clamp(p.rgb, 0.0, 16.0));   // 乗算済みαなので、透けた所はその分だけ暗い
			float top = max(c.r, max(c.g, c.b));
			float v = 0.5 * (dot(c, float3(0.2126, 0.7152, 0.0722)) + top);   // 濃い色の光も見つける
			color += c * v;
			sum += v;
			sum2 += v * v;
			float a = opt.y == 1 ? 1.0 : saturate(p.a);
			if (opt.x >= 2) {
				// 明るい所・暗い所の割合。透けた所は、その分だけ割り引く
				float3 s = a > 0.0 ? max(p.rgb, 0.0) / (opt.y == 1 ? 1.0 : a) : 0.0;
				float k = smoothstep(val.x, val.y, dot(s, float3(0.2126, 0.7152, 0.0722)));
				a *= opt.x == 2 ? k : 1.0 - k;
			}
			alpha += a;
		}
	}
	// 明るい所ほど重くした平均。升目より小さい光も、暗くならずに残る
	float value = opt.x >= 1 ? alpha / (n.x * n.y) : sum2 / max(sum, 1e-6);
	grid[cell] = float4(color / max(sum, 1e-6), value);
}
)HLSL";

// 光の筋と照り返し(gpu/scene_light.cpp)
inline constexpr char kSceneHlsl[] = R"HLSL(
cbuffer SceneCB : register(b0) {
	int4 size;       // 描く画像(筋のときは粗い絵)の幅・高さ / 絵の幅・高さ
	int4 opt;        // 筋の種類(ShaftKind), 絵を不透明とみなすか, 筋の数, 光源の数
	float4 curve;    // 絵の値のガンマ(0 なら sRGB の曲線), 粗い絵の1画素の大きさ, 絵の不透明度
	float4 to0, to1, to2;       // 入力のリニア → 計算
	float4 uv0, uv1, uv2;       // 描く画像の位置 → 絵の中の位置(0〜1)
	float4 sweep;    // cs_mask: しきい値の下と上 / cs_sweep: 光源の位置, 1か所ごとに近づく比と重みの比
	float4 turn;     // cs_sweep: 1か所ごとに回る角度
	float4 shaft;    // 強さ, 1/届く範囲, 影のべき, 1/粗い絵の1画素の大きさ
	float4 surface;  // 全体の強さ, 1/届く範囲, 凹凸, 凹凸を見る間隔
	float4 rim;      // 輪郭の強さ, 太さ, 絵の不透明度, 不透明とみなすか
	float4 light_at[16];        // 位置 xy, 影を作るか(0 なら作らない)
	float4 light_color[16];
};
Texture2D<float4> tex0 : register(t0);
Texture2D<float4> rays[4] : register(t2);
RWTexture2D<float4> out0 : register(u0);
SamplerState lin_border : register(s0);   // 線形補間、外は 0

static const float3 LUMA = float3(0.2126, 0.7152, 0.0722);

float3 to_linear(float3 c) {
	c = max(c, 0.0);
	float3 lo = c / 12.92;
	float3 hi = pow((c + 0.055) / 1.055, 2.4);
	c = curve.x > 0.0 ? pow(c, max(curve.x, 0.01)) : (c <= 0.04045 ? lo : hi);
	return float3(dot(to0.xyz, c), dot(to1.xyz, c), dot(to2.xyz, c));
}
// 描く画像の位置 p の、絵の中の位置。カメラより後ろなら、絵の外にする
float2 in_picture(float2 p) {
	float3 v = float3(p, 1.0);
	float w = dot(uv2.xyz, v);
	return w > 1e-6 ? float2(dot(uv0.xyz, v), dot(uv1.xyz, v)) / w : float2(-1.0, -1.0);
}

// 筋の元になる値を、粗い絵にする。影を作る種類では隠す割合、伸ばす種類では光
[numthreads(8, 8, 1)]
void cs_mask(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	float3 sum = float3(0.0, 0.0, 0.0);
	[loop] for (int j = 0; j < 16; j++) {
		float2 o = (float2(float(j % 4), float(j / 4)) + 0.5) * 0.25;
		float2 uv = in_picture((float2(id.xy) + o) * curve.y);
		float4 c = tex0.SampleLevel(lin_border, uv, 0.0);
		bool inside = uv.x > 0.0 && uv.y > 0.0 && uv.x < 1.0 && uv.y < 1.0;
		float a = opt.y != 0 ? (inside ? 1.0 : 0.0) : saturate(c.a);
		if (opt.x == 1 || opt.x == 4) {
			sum += a;
		} else {
			float3 s = a > 0.0 ? max(c.rgb, 0.0) / (opt.y != 0 ? 1.0 : a) : float3(0.0, 0.0, 0.0);
			float k = smoothstep(sweep.x, sweep.y, dot(s, LUMA));
			sum += opt.x == 2 ? float3(a, a, a) * (1.0 - k) : to_linear(c.rgb) * k;
		}
	}
	out0[id.xy] = float4(min(sum * curve.z / 16.0, 64.0), 1.0);
}

// 光源 L へ同じ比で近づきながら(または、まわりを回りながら)8か所を重ねる
[numthreads(8, 8, 1)]
void cs_sweep(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	float2 d = float2(id.xy) + 0.5 - sweep.xy;
	float2 inv = 1.0 / float2(size.xy);
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	float s = 1.0, w = 1.0, total = 0.0;
	[loop] for (int j = 0; j < 8; j++) {
		float a = (float(j) - 3.5) * turn.x;
		float2 e = float2(d.x * cos(a) - d.y * sin(a), d.x * sin(a) + d.y * cos(a)) * s;
		sum += tex0.SampleLevel(lin_border, (sweep.xy + e) * inv, 0.0) * w;
		total += w;
		s *= sweep.z;
		w *= sweep.w;
	}
	out0[id.xy] = sum / total;
}

// 光源からの距離 x(1 で届く範囲の端)での明るさ
float falloff(float x, float core) {
	float w = saturate(1.0 - x * x);
	return w * w / (1.0 + core * x * x);
}
// 粗い絵を、3次Bスプラインで拡大する
float4 smooth_ray(Texture2D<float4> t, float2 p, float2 inv) {
	float2 b = floor(p - 0.5) + 0.5;
	float2 f = p - b;
	float2 f2 = f * f, f3 = f2 * f;
	float2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
	float2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
	float2 w3 = f3 / 6.0;
	float2 g0 = w0 + w1, g1 = 1.0 - g0;
	float2 h0 = b - 1.0 + w1 / g0, h1 = b + 1.0 + w3 / g1;
	// 端の外は 0 なので、いちばん外の画素で止める
	float2 low = float2(0.5, 0.5), high = 1.0 / inv - 0.5;
	h0 = clamp(h0, low, high);
	h1 = clamp(h1, low, high);
	return (t.SampleLevel(lin_border, h0 * inv, 0.0) * g0.x + t.SampleLevel(lin_border, float2(h1.x, h0.y) * inv, 0.0) * g1.x) * g0.y
		+ (t.SampleLevel(lin_border, float2(h0.x, h1.y) * inv, 0.0) * g0.x + t.SampleLevel(lin_border, h1 * inv, 0.0) * g1.x) * g1.y;
}
float3 shaft_light(float4 ray, int i, float2 p) {
	// 絵の外が分からない種類(明るい所・暗い所)では、画面の中を通った分だけで決める
	float3 m = opt.x == 2 || opt.x == 3 ? ray.rgb / max(ray.a, 0.05) : ray.rgb;
	float f = shaft.x * falloff(length(p - light_at[i].xy) * shaft.y, 6.0);
	if (opt.x <= 2) m = pow(saturate(1.0 - m * light_at[i].z), shaft.z) * 0.35;
	else m *= opt.x == 3 ? 3.0 : 1.6;
	return light_color[i].rgb * m * f;
}

// 絵の不透明度。whole なら、絵の端を輪郭とみなさない
float alpha_at(float2 p, bool whole) {
	float2 uv = in_picture(p);
	if (whole) uv = clamp(uv, 0.5 / float2(size.zw), 1.0 - 0.5 / float2(size.zw));
	return saturate(tex0.SampleLevel(lin_border, uv, 0.0).a);
}
float height_at(float2 p) { return dot(max(tex0.SampleLevel(lin_border, in_picture(p), 0.0).rgb, 0.0), LUMA); }

[numthreads(8, 8, 1)]
void cs_light(uint3 id : SV_DispatchThreadID) {
	if ((int)id.x >= size.x || (int)id.y >= size.y) return;
	float2 p = float2(id.xy) + 0.5;
	float3 c = float3(0.0, 0.0, 0.0);
	float2 q = p * shaft.w, inv = shaft.w > 0.0 ? 1.0 / ceil(float2(size.xy) * shaft.w) : float2(1.0, 1.0);
	if (opt.z > 0) c += shaft_light(smooth_ray(rays[0], q, inv), 0, p);
	if (opt.z > 1) c += shaft_light(smooth_ray(rays[1], q, inv), 1, p);
	if (opt.z > 2) c += shaft_light(smooth_ray(rays[2], q, inv), 2, p);
	if (opt.z > 3) c += shaft_light(smooth_ray(rays[3], q, inv), 3, p);

	if (surface.x > 0.0 || rim.x > 0.0) {
		float4 t = tex0.SampleLevel(lin_border, in_picture(p), 0.0);
		float here = rim.w > 0.0 ? 1.0 : saturate(t.a);
		if (here > 0.0) {
			float3 albedo = to_linear(t.rgb);
			// 四隅まで不透明な絵(動画など)では、絵の端に輪郭の光を出さない
			int2 last = size.zw - 1;
			bool whole = min(min(tex0.Load(int3(0, 0, 0)).a, tex0.Load(int3(last.x, 0, 0)).a), min(tex0.Load(int3(0, last.y, 0)).a, tex0.Load(int3(last, 0)).a)) > 0.99;
			bool edges = rim.x > 0.0 && rim.w <= 0.0;
			[loop] for (int i = 0; i < opt.w; i++) {
				float2 to = light_at[i].xy - p;
				float r = length(to);
				float f = falloff(r * surface.y, 4.0) * rim.z;
				if (f <= 0.0) continue;
				float2 dir = to / max(r, 1.0);     // 光源の真下では、向きが無い
				float3 lit = albedo * surface.x;
				if (surface.x > 0.0 && surface.z > 0.0) {
					float slope = height_at(p - dir * surface.w) - height_at(p + dir * surface.w);
					slope = clamp(slope, -0.2, 0.2);   // 形の境目が、縁取りのように光らないようにする
					lit *= clamp(1.0 + slope * surface.z * 6.0, 0.0, 4.0);
				}
				if (edges) {
					float open = 0.0;
					[loop] for (int j = 1; j <= 6; j++) open += 1.0 - alpha_at(p + dir * (rim.y * float(j) / 6.0), whole);
					open /= 6.0;
					lit += here * open * open * rim.x * 1.5;
				}
				c += light_color[i].rgb * lit * f;
			}
		}
	}
	out0[id.xy] = float4(min(c, 60000.0), 0.0);
}
)HLSL";

} // namespace flare::shaders
