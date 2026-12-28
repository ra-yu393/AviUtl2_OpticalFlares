#include "source.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace flare {

namespace {

float to_srgb(float v) { return v <= 0.0031308f ? std::max(v, 0.0f) * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }
float smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3 - 2 * t); }

struct Point { float x, y; };

} // namespace

void grid_size(int width, int height, int short_side, int* gw, int* gh) {
	constexpr int kMaxLong = 1024;
	const double s = std::min({ static_cast<double>(short_side) / std::max(std::min(width, height), 1), static_cast<double>(kMaxLong) / std::max(std::max(width, height), 1), 1.0 });
	*gw = std::max(static_cast<int>(std::lround(width * s)), 1);
	*gh = std::max(static_cast<int>(std::lround(height * s)), 1);
}

//---------------------------------------------------------------------
// 明るい部分
//---------------------------------------------------------------------
std::vector<LightSource> find_spots(const SampleGrid& g, const SpotParams& p) {
	const size_t n = static_cast<size_t>(std::max(g.w, 0)) * static_cast<size_t>(std::max(g.h, 0));
	std::vector<LightSource> out;
	if (!n || g.cells.size() < n * 4 || p.max_count <= 0) return out;

	std::vector<float> excess(n);
	for (size_t i = 0; i < n; i++) {
		const float v = to_srgb(std::min(g.cells[i * 4 + 3], 1.0f)) - p.threshold;
		excess[i] = v > 0 ? v : -1; // NaN もここで外れる
	}
	// つながった升目を1つの明るい部分として集める
	struct Spot { double weight = 0, x = 0, y = 0, rgb[3] = {}, area = 0; float peak = 0; };
	std::vector<Spot> spots;
	std::vector<int> stack;
	const float soft = std::clamp(1.0f - p.threshold, 0.01f, 0.1f); // しきい値のすぐ上は、急に点かないように弱める
	for (size_t start = 0; start < n; start++) {
		if (excess[start] < 0) continue;
		Spot s;
		stack.assign(1, static_cast<int>(start));
		float e = excess[start];
		excess[start] = -1;
		std::vector<float> values(1, e);
		while (!stack.empty()) {
			const int i = stack.back(), x = i % g.w, y = i / g.w;
			e = values.back();
			stack.pop_back();
			values.pop_back();
			const double w = smooth(e / soft) + 1e-4;
			s.weight += w;
			s.area += w;
			s.x += w * (x + 0.5);
			s.y += w * (y + 0.5);
			for (size_t k = 0; k < 3; k++) s.rgb[k] += w * std::clamp(g.cells[static_cast<size_t>(i) * 4 + k], 0.0f, 64.0f);
			s.peak = std::max(s.peak, e);
			for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
				const int nx = x + dx, ny = y + dy;
				if (nx < 0 || ny < 0 || nx >= g.w || ny >= g.h) continue;
				const size_t j = static_cast<size_t>(ny) * static_cast<size_t>(g.w) + static_cast<size_t>(nx);
				if (excess[j] < 0) continue;
				stack.push_back(static_cast<int>(j));
				values.push_back(excess[j]);
				excess[j] = -1;
			}
		}
		spots.push_back(s);
	}
	const auto stronger = [](const Spot& a, const Spot& b) { return a.weight != b.weight ? a.weight > b.weight : a.y / a.weight != b.y / b.weight ? a.y / a.weight < b.y / b.weight : a.x / a.weight < b.x / b.weight; };
	std::sort(spots.begin(), spots.end(), stronger);
	if (spots.size() > 4096) spots.resize(4096); // 細かいノイズだらけの絵でも、時間が掛かりすぎないように

	// 近いものは強いほうへまとめる
	const double unit = std::min(g.w, g.h), near = p.spacing * unit;
	std::vector<Spot> merged;
	for (const Spot& s : spots) {
		Spot* to = nullptr;
		for (Spot& m : merged) {
			if (std::hypot(m.x / m.weight - s.x / s.weight, m.y / m.weight - s.y / s.weight) < near) { to = &m; break; }
		}
		if (!to) {
			if (merged.size() < 256) merged.push_back(s);
			continue;
		}
		to->weight += s.weight; to->x += s.x; to->y += s.y; to->area += s.area;
		for (int k = 0; k < 3; k++) to->rgb[k] += s.rgb[k];
		to->peak = std::max(to->peak, s.peak);
	}
	std::sort(merged.begin(), merged.end(), stronger);
	for (const Spot& s : merged) {
		if (static_cast<int>(out.size()) >= std::min(p.max_count, kMaxLights)) break;
		LightSource l;
		l.x = static_cast<float>(s.x / s.weight / g.w);
		l.y = static_cast<float>(s.y / s.weight / g.h);
		l.brightness = smooth(s.peak / soft);
		if (!(l.brightness > 0)) continue;
		// 大きさ: 同じ広さの円の直径。短い辺の 5% を等倍とする
		const double diameter = 2 * std::sqrt(s.area / 3.14159265) / unit;
		l.scale = 1 + (static_cast<float>(std::clamp(diameter / 0.05, 0.2, 4.0)) - 1) * std::clamp(p.use_size, 0.0f, 1.0f);
		const double top = std::max({ s.rgb[0], s.rgb[1], s.rgb[2] });
		if (top > 0) for (size_t k = 0; k < 3; k++) l.tint[k] = 1 + (to_srgb(static_cast<float>(s.rgb[k] / top)) - 1) * std::clamp(p.use_color, 0.0f, 1.0f);
		out.push_back(l);
	}
	return out;
}

//---------------------------------------------------------------------
// 輪郭
//---------------------------------------------------------------------
namespace {

struct Loop {
	std::vector<Point> points; // 閉じている(最後の点の次は最初の点)
	double length = 0, cx = 0;
};

double distance(Point a, Point b) { return std::hypot(static_cast<double>(b.x) - a.x, static_cast<double>(b.y) - a.y); }

// 升目の中心を頂点とするマーチングスクエア。画像の外は形の外とみなすので、輪郭は必ず閉じる
std::vector<Loop> trace(const SampleGrid& g, const OutlineParams& p) {
	const int w = g.w + 2, h = g.h + 2;
	std::vector<float> field(static_cast<size_t>(w) * static_cast<size_t>(h), -std::max(p.threshold, 1e-3f));
	for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) {
		const float v = std::min(g.value(x, y), 1.0f);
		field[static_cast<size_t>(y + 1) * static_cast<size_t>(w) + static_cast<size_t>(x + 1)] = (v > 0 ? p.srgb ? to_srgb(v) : v : 0) - std::max(p.threshold, 1e-3f);
	}
	const auto at = [&](int x, int y) { return field[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]; };
	// 辺の番号: 頂点 (x, y) から右へ伸びる辺が 0、下へ伸びる辺が 1
	const auto edge = [&](int x, int y, int d) { return (static_cast<int64_t>(y) * w + x) * 2 + d; };
	const auto cut = [&](int64_t e) {
		const int x = static_cast<int>((e / 2) % w), y = static_cast<int>((e / 2) / w);
		const float a = at(x, y), b = (e & 1) ? at(x, y + 1) : at(x + 1, y), t = a / (a - b);
		return (e & 1) ? Point{ static_cast<float>(x) - 0.5f, static_cast<float>(y) - 0.5f + t } : Point{ static_cast<float>(x) - 0.5f + t, static_cast<float>(y) - 0.5f };
	};
	// 形の内側を右に見て進む向き(画面では時計回り)に、辺から辺へつなぐ
	std::unordered_map<int64_t, int64_t> next;
	std::vector<int64_t> starts;
	for (int y = 0; y + 1 < h; y++) for (int x = 0; x + 1 < w; x++) {
		const bool tl = at(x, y) > 0, tr = at(x + 1, y) > 0, br = at(x + 1, y + 1) > 0, bl = at(x, y + 1) > 0;
		const int code = tl | tr << 1 | br << 2 | bl << 3;
		if (code == 0 || code == 15) continue;
		const int64_t T = edge(x, y, 0), R = edge(x + 1, y, 1), B = edge(x, y + 1, 0), L = edge(x, y, 1);
		const auto link = [&](int64_t from, int64_t to) { next[from] = to; starts.push_back(from); };
		const bool joined = (at(x, y) + at(x + 1, y) + at(x + 1, y + 1) + at(x, y + 1)) > 0; // 斜めに向かい合うとき、真ん中が内側か
		switch (code) {
		case 1: link(T, L); break;
		case 2: link(R, T); break;
		case 3: link(R, L); break;
		case 4: link(B, R); break;
		case 5: if (joined) { link(T, R); link(B, L); } else { link(T, L); link(B, R); } break;
		case 6: link(B, T); break;
		case 7: link(B, L); break;
		case 8: link(L, B); break;
		case 9: link(T, B); break;
		case 10: if (joined) { link(R, B); link(L, T); } else { link(R, T); link(L, B); } break;
		case 11: link(R, B); break;
		case 12: link(L, R); break;
		case 13: link(T, R); break;
		case 14: link(L, T); break;
		}
	}
	std::vector<Loop> loops;
	for (int64_t s : starts) {
		Loop loop;
		for (auto it = next.find(s); it != next.end(); it = next.find(s)) {
			loop.points.push_back(cut(s));
			s = it->second;
			next.erase(it);
		}
		if (loop.points.size() < 3) continue;
		// 升目のがたつきをならす
		for (int pass = 0; pass < 2; pass++) {
			const std::vector<Point> q = loop.points;
			const size_t n = q.size();
			for (size_t i = 0; i < n; i++) {
				const Point a = q[(i + n - 1) % n], b = q[i], c = q[(i + 1) % n];
				loop.points[i] = { (a.x + b.x * 2 + c.x) * 0.25f, (a.y + b.y * 2 + c.y) * 0.25f };
			}
		}
		for (size_t i = 0; i < loop.points.size(); i++) {
			const Point a = loop.points[i], b = loop.points[(i + 1) % loop.points.size()];
			const double d = distance(a, b);
			loop.length += d;
			loop.cx += d * (a.x + b.x) * 0.5;
		}
		if (loop.length < 4) continue; // 升目1つほどのごみ
		loop.cx /= loop.length;
		loops.push_back(std::move(loop));
	}
	return loops;
}

// 真ん中の真上から始まるように回す
void start_at_top(Loop* loop) {
	auto& q = loop->points;
	const size_t n = q.size();
	const float cx = static_cast<float>(loop->cx);
	size_t best = n;
	Point top{ 0, 1e9f };
	for (size_t i = 0; i < n; i++) {
		const Point a = q[i], b = q[(i + 1) % n];
		if ((a.x <= cx) == (b.x <= cx)) continue;
		const float y = a.y + (b.y - a.y) * (cx - a.x) / (b.x - a.x);
		if (y < top.y) { top = { cx, y }; best = i; }
	}
	if (best == n) return;
	std::rotate(q.begin(), q.begin() + static_cast<std::ptrdiff_t>((best + 1) % n), q.end());
	q.insert(q.begin(), top);
}

} // namespace

std::vector<LightSource> along_outline(const SampleGrid& g, const OutlineParams& p) {
	std::vector<LightSource> out;
	if (g.w <= 0 || g.h <= 0 || g.cells.size() < static_cast<size_t>(g.w) * static_cast<size_t>(g.h) * 4) return out;
	std::vector<Loop> loops = trace(g, p);
	if (loops.empty()) return out;
	if (p.all) {
		std::sort(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) { return a.cx < b.cx; });
	} else {
		const auto longest = std::max_element(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) { return a.length < b.length; });
		loops = { *longest };
	}
	double total = 0;
	for (Loop& l : loops) { start_at_top(&l); total += l.length; }
	const int count = std::clamp(p.count, 1, kMaxLights);
	const double base = std::isfinite(p.position) ? p.position : 0;
	for (int i = 0; i < count; i++) {
		double u = base + static_cast<double>(i) / count;
		u = (u - std::floor(u)) * total;
		size_t l = 0;
		while (l + 1 < loops.size() && u >= loops[l].length) u -= loops[l++].length;
		const auto& q = loops[l].points;
		LightSource s;
		s.x = q[0].x; s.y = q[0].y;
		for (size_t k = 0; k < q.size(); k++) {
			const Point a = q[k], b = q[(k + 1) % q.size()];
			const double d = distance(a, b);
			if (u <= d) {
				const float t = d > 0 ? static_cast<float>(u / d) : 0;
				s.x = a.x + (b.x - a.x) * t;
				s.y = a.y + (b.y - a.y) * t;
				break;
			}
			u -= d;
		}
		s.x /= static_cast<float>(g.w);
		s.y /= static_cast<float>(g.h);
		out.push_back(s);
	}
	return out;
}

//---------------------------------------------------------------------
// 画面の外と端
//---------------------------------------------------------------------
float edge_factor(float x, float y, float width, float height, const EdgeParams& p) {
	const float unit = std::min(width, height);
	if (!(unit > 0) || !std::isfinite(x) || !std::isfinite(y)) return 1;
	// 内側なら端までの距離(正)、外側なら端からの距離(負)
	const float ox = std::max({ -x, x - width, 0.0f }), oy = std::max({ -y, y - height, 0.0f });
	const float outside = std::hypot(ox, oy) / unit;
	const float inside = outside > 0 ? 0 : std::min({ x, width - x, y, height - y }) / unit;
	float f = 1;
	if (p.weaken > 0) {
		const float t = p.width > 0 ? smooth(inside / p.width) : outside > 0 ? 0.0f : 1.0f;
		f *= 1 - std::min(p.weaken, 1.0f) * (1 - t);
	}
	if (p.fade > 0) f *= 1 - smooth(outside / p.fade);
	return f;
}

//---------------------------------------------------------------------
// 隠れ具合
//---------------------------------------------------------------------
float covered(const SampleGrid& grid, const Transform2D& to_picture, float x, float y, float radius) { return covered(std::vector<Cover>{ { &grid, to_picture, 1.0f } }, x, y, radius); }

float covered(const std::vector<Cover>& covers, float x, float y, float radius) {
	if (covers.empty() || !std::isfinite(x) || !std::isfinite(y)) return 0;
	const auto hides = [](const Cover& c, float px, float py) {
		const SampleGrid& g = *c.grid;
		if (g.w <= 0 || g.h <= 0) return 0.0f;
		const auto at = [&](int cx, int cy) { return std::clamp(g.value(cx, cy), 0.0f, 1.0f); };
		float u, v;
		if (!c.to_picture.apply(px, py, &u, &v) || u <= 0 || v <= 0 || u >= 1 || v >= 1) return 0.0f; // 絵の外は何も隠さない
		// 絵の端では、いちばん外の升目の値をそのまま使う
		u = std::clamp(u * static_cast<float>(g.w) - 0.5f, 0.0f, static_cast<float>(g.w - 1));
		v = std::clamp(v * static_cast<float>(g.h) - 0.5f, 0.0f, static_cast<float>(g.h - 1));
		const int cx = static_cast<int>(u), cy = static_cast<int>(v);
		const float fx = u - static_cast<float>(cx), fy = v - static_cast<float>(cy);
		const int nx = std::min(cx + 1, g.w - 1), ny = std::min(cy + 1, g.h - 1);
		return (at(cx, cy) * (1 - fx) + at(nx, cy) * fx) * (1 - fy) + (at(cx, ny) * (1 - fx) + at(nx, ny) * fx) * fy;
	};
	const auto sample = [&](float px, float py) {
		float through = 1; // 隠されずに届く割合
		for (const Cover& c : covers) through *= 1 - hides(c, px, py) * std::clamp(c.alpha, 0.0f, 1.0f);
		return 1 - through;
	};
	if (!(radius > 0)) return sample(x, y);
	// 円の中にむらなく点を打つ(ひまわりの種の並び)
	constexpr int kPoints = 96;
	float sum = 0;
	for (int i = 0; i < kPoints; i++) {
		const float r = radius * std::sqrt((static_cast<float>(i) + 0.5f) / kPoints), a = static_cast<float>(i) * 2.39996323f;
		sum += sample(x + r * std::cos(a), y + r * std::sin(a));
	}
	return sum / kPoints;
}

//---------------------------------------------------------------------
// 変換
//---------------------------------------------------------------------
bool Transform2D::apply(float x, float y, float* ox, float* oy) const {
	const double w = m[6] * x + m[7] * y + m[8];
	const double px = (m[0] * x + m[1] * y + m[2]) / w, py = (m[3] * x + m[4] * y + m[5]) / w;
	const bool ok = w > 1e-6 && std::fabs(px) < 1e7 && std::fabs(py) < 1e7;
	*ox = ok ? static_cast<float>(px) : 0;
	*oy = ok ? static_cast<float>(py) : 0;
	return ok;
}

Transform2D Transform2D::then(const Transform2D& n) const {
	Transform2D r;
	for (size_t i = 0; i < 3; i++) for (size_t j = 0; j < 3; j++) r.m[i * 3 + j] = n.m[i * 3] * m[j] + n.m[i * 3 + 1] * m[3 + j] + n.m[i * 3 + 2] * m[6 + j];
	return r;
}

bool Transform2D::invertible() const {
	const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) + m[1] * (m[5] * m[6] - m[3] * m[8]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
	return std::isfinite(det) && std::fabs(det) >= 1e-9;
}

Transform2D Transform2D::inverse() const {
	Transform2D r;
	const double a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6];
	const double det = m[0] * a + m[1] * b + m[2] * c;
	if (!std::isfinite(det) || std::fabs(det) < 1e-9) return r;
	const double v[9] = { a, m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4], b, m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5], c, m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3] };
	for (size_t i = 0; i < 9; i++) r.m[i] = v[i] / det;
	return r;
}

Transform2D Transform2D::shift(float x, float y) {
	Transform2D r;
	r.m[2] = x;
	r.m[5] = y;
	return r;
}

Transform2D Transform2D::place(float x, float y, float degrees, float sx, float sy) {
	const double a = degrees * 3.14159265358979 / 180, c = std::cos(a), s = std::sin(a);
	Transform2D r;
	r.m[0] = c * sx; r.m[1] = -s * sy; r.m[2] = x;
	r.m[3] = s * sx; r.m[4] = c * sy; r.m[5] = y;
	return r;
}

} // namespace flare
