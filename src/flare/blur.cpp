#include "blur.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

constexpr float kStill = 0.1f; // これより小さい動き(ピクセル)は、止まっているとみなす

// 1つの部品の、時刻ごとの形
struct Moment {
	const Instance* shape = nullptr;
	bool dark = false; // その時刻には無い部品(明るさ 0 として扱う)
};

// a から b までの動き。mid の向きの座標で表す
struct Motion { float x = 0, y = 0, turn = 0, grow = 0; };

bool is_lens(const Instance& s) {
	const Shape t = static_cast<Shape>(static_cast<int>(s.type));
	return t == Shape::LensTexture || t == Shape::LensImage;
}
// 部品の位置。レンズの模様は画面に固定で、動くのは光の位置
const float* place_of(const Instance& s) { return is_lens(s) ? s.p : s.pos; }
float size_of(const Instance& s) {
	if (is_lens(s)) return 1;
	if (static_cast<Shape>(static_cast<int>(s.type)) == Shape::Ray) return s.p[0];
	return std::sqrt(std::max(s.p[0] * s.p[1], 0.0f));
}
// 回しても見た目が変わらない形
bool is_round(const Instance& s) {
	const Shape t = static_cast<Shape>(static_cast<int>(s.type));
	return (t == Shape::Glow || t == Shape::Ring) && s.arc < 0 && std::fabs(s.p[0] - s.p[1]) < 0.01f * s.p[0];
}

Motion motion_between(const Instance& a, const Instance& b, const Instance& mid) {
	Motion m;
	const float *p = place_of(a), *q = place_of(b);
	const float dx = q[0] - p[0], dy = q[1] - p[1];
	if (is_lens(mid)) {
		m.x = dx;
		m.y = dy;
		return m;
	}
	m.x = dx * mid.dir[0] + dy * mid.dir[1];
	m.y = dy * mid.dir[0] - dx * mid.dir[1];
	if (!is_round(mid)) m.turn = std::atan2(a.dir[0] * b.dir[1] - a.dir[1] * b.dir[0], a.dir[0] * b.dir[0] + a.dir[1] * b.dir[1]);
	const float from = size_of(a), to = size_of(b);
	if (from > 0 && to > 0) m.grow = std::clamp(std::log(to / from), -1.0f, 1.0f);
	return m;
}

// 動きを直線とみなせるように、いくつに分けるか
size_t count_parts(const std::vector<Moment>& at) {
	const size_t last = at.size() - 1;
	size_t parts = 1;
	for (; parts < last; parts *= 2) {
		const size_t step = last / parts;
		bool straight = true;
		for (size_t from = 0; from < last && straight; from += step) {
			const Instance &a = *at[from].shape, &b = *at[from + step].shape;
			const Motion m = motion_between(a, b, *at[from + step / 2].shape);
			if (std::fabs(m.turn) > 0.2f || std::fabs(m.grow) > 0.15f) straight = false;
			const float *p = place_of(a), *q = place_of(b);
			const float dx = q[0] - p[0], dy = q[1] - p[1], length = std::hypot(dx, dy);
			for (size_t i = 1; i < step && straight; i++) {
				const float t = static_cast<float>(i) / static_cast<float>(step);
				const float* r = place_of(*at[from + i].shape);
				const float ex = r[0] - p[0] - dx * t, ey = r[1] - p[1] - dy * t;
				// 道すじから横に外れる分は細かく、速さのむらは大まかに見る
				const float side = length > 0 ? std::fabs(ex * dy - ey * dx) / length : std::hypot(ex, ey);
				if (side > 0.15f + 0.005f * length || std::hypot(ex, ey) > 0.25f + 0.05f * length) straight = false;
			}
		}
		if (straight) break;
	}
	return parts;
}

// 四角形に動きを持たせて、動く分だけ広げる。戻り値は、いちばん大きく動く所の動き(ピクセル)
float set_motion(Instance* s, const Motion& m) {
	const float rx = std::max(std::fabs(s->lmin[0]), std::fabs(s->lmax[0])), ry = std::max(std::fabs(s->lmin[1]), std::fabs(s->lmax[1]));
	const float dx = std::fabs(m.x) + std::fabs(m.turn) * ry + std::fabs(m.grow) * rx, dy = std::fabs(m.y) + std::fabs(m.turn) * rx + std::fabs(m.grow) * ry;
	const float length = std::hypot(dx, dy);
	if (!(length > kStill)) return 0;
	s->motion[0] = m.x;
	s->motion[1] = m.y;
	s->motion[2] = m.turn;
	s->motion[3] = m.grow;
	if (is_lens(*s)) return length;
	const float pad = 0.5f + 0.25f * (std::fabs(m.turn) + std::fabs(m.grow));
	s->lmin[0] -= dx * pad;
	s->lmax[0] += dx * pad;
	s->lmin[1] -= dy * pad;
	s->lmax[1] += dy * pad;
	// 動く向きには時刻ごとに細かく調べるので、1ピクセルを分ける数は少なくて済む
	if (s->media < -2.5f && length > 2.0f) s->media = -2.0f;
	return length;
}

} // namespace

size_t shutter_keys(float angle) {
	size_t parts = 2;
	while (parts < 16 && static_cast<float>(parts) * 45.0f < angle) parts *= 2;
	return parts + 1;
}

void build_blurred(const Shutter& shutter, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media, std::vector<Instance>* out, float margin_x, float margin_y, float* length) {
	out->clear();
	if (length) *length = 0;
	if (shutter.empty()) return;
	const size_t keys = shutter.size(), last = keys - 1, middle = last / 2;
	std::vector<std::vector<Piece>> pieces(keys);
	struct Entry { uint64_t id; uint32_t key, index; };
	std::vector<Entry> entries;
	for (size_t k = 0; k < keys; k++) {
		build_pieces(*shutter[k].flare, shutter[k].frame, color, width, height, media, &pieces[k], margin_x, margin_y);
		for (size_t i = 0; i < pieces[k].size(); i++) entries.push_back({ pieces[k][i].id, static_cast<uint32_t>(k), static_cast<uint32_t>(i) });
	}
	// 同じ部品を時刻の順に集める。番号の順は、描く順(光源、要素)と同じ
	std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.id != b.id ? a.id < b.id : a.key < b.key; });

	std::vector<Moment> at(keys);
	for (size_t i = 0; i < entries.size();) {
		std::fill(at.begin(), at.end(), Moment{});
		size_t j = i;
		for (; j < entries.size() && entries[j].id == entries[i].id; j++) at[entries[j].key].shape = &pieces[entries[j].key][entries[j].index].shape;
		i = j;
		// 無い時刻は、いちばん近い時刻の形を暗くして使う
		const auto nearest = [&](size_t from) {
			for (size_t d = 1; d < keys; d++) {
				if (from >= d && at[from - d].shape && !at[from - d].dark) return at[from - d].shape;
				if (from + d < keys && at[from + d].shape && !at[from + d].dark) return at[from + d].shape;
			}
			return static_cast<const Instance*>(nullptr);
		};
		for (size_t k = 0; k < keys; k++)
			if (!at[k].shape) at[k] = { nearest(k), true };
		const Instance& base = *at[middle].shape;
		// 途中で形の種類が変わるもの(つまみで画像の再生位置が変わったときなど)は、動かないものとして描く
		for (Moment& m : at)
			if (m.shape->type != base.type || (m.shape->media >= 0) != (base.media >= 0)) m.shape = &base;

		size_t parts = last > 0 ? count_parts(at) : 1;
		if (out->size() + parts > kMaxBlurred) parts = 1;
		if (out->size() >= kMaxBlurred) break;
		const size_t step = last / parts;
		for (size_t n = 0; n < parts; n++) {
			const size_t from = n * step, to = from + step;
			const Instance &a = *at[from].shape, &b = *at[to].shape;
			Instance s = *at[from + step / 2].shape;
			float weight = 0;
			for (auto& c : s.color) c[0] = c[1] = c[2] = 0;
			for (size_t k = from; k <= to; k++) {
				const float w = k == from || k == to ? 0.5f : 1.0f; // 台形の公式
				weight += w;
				if (at[k].dark) continue;
				for (size_t c = 0; c < 4; c++)
					for (size_t e = 0; e < 3; e++) s.color[c][e] += at[k].shape->color[c][e] * w;
			}
			// 足し算では 1/parts の明るさを重ね、スクリーンではシェーダーで薄くする
			const bool screen = s.screen > 0;
			const float gain = 1.0f / (weight * (screen ? 1.0f : static_cast<float>(parts)));
			for (auto& c : s.color)
				for (int e = 0; e < 3; e++) c[e] *= gain;
			if (screen) s.screen = 1.0f / static_cast<float>(parts);
			if (step == 1) { // 真ん中の時刻が無いので、両端の間の向きにする
				const float x = a.dir[0] + b.dir[0], y = a.dir[1] + b.dir[1], r = std::hypot(x, y);
				if (r > 0.1f) {
					s.dir[0] = x / r;
					s.dir[1] = y / r;
				}
			}
			const float moved = step > 0 ? set_motion(&s, motion_between(a, b, s)) : 0.0f;
			if (moved > 0) {
				float* place = is_lens(s) ? s.p : s.pos;
				for (int e = 0; e < 2; e++) place[e] = (place_of(a)[e] + place_of(b)[e]) * 0.5f;
			}
			if (length) *length = std::max(*length, moved * static_cast<float>(parts));
			if (on_screen(s, static_cast<float>(width), static_cast<float>(height), margin_x, margin_y)) out->push_back(s);
		}
	}
}

} // namespace flare
