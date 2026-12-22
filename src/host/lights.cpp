// 光源の位置を決める: 座標・ほかのオブジェクト・画像の明るい部分・形の輪郭
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <d3d11.h>
#include <plugin2.h>
#include <filter2.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <list>
#include <mutex>
#include <string>

#include "lights.h"
#include "../core/log.h"

namespace flare::host {

namespace {

constexpr const wchar_t* kResource = L"resource:LuminousFlareSource"; // フィルタ処理のあとに本体が捨てる

bool same(const std::vector<LightSource>& a, const std::vector<LightSource>& b) {
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); i++) {
		if (std::fabs(a[i].x - b[i].x) > 0.05f || std::fabs(a[i].y - b[i].y) > 0.05f || std::fabs(a[i].brightness - b[i].brightness) > 0.002f || std::fabs(a[i].scale - b[i].scale) > 0.002f || a[i].tint != b[i].tint) return false;
	}
	return true;
}

// 端での弱め方と「描く光源」
void finish(std::vector<LightSource>* lights, const LightOptions& o, int width, int height) {
	const float w = static_cast<float>(width), h = static_cast<float>(height);
	for (LightSource& l : *lights) l.brightness *= edge_factor(l.x + w * 0.5f, l.y + h * 0.5f, w, h, o.edge);
	if (o.only <= 0) return;
	const size_t i = static_cast<size_t>(o.only - 1);
	if (i < lights->size()) *lights = { (*lights)[i] };
	else lights->clear();
}

std::vector<LightSource> points(const FlareSettings& s) {
	std::vector<LightSource> v(1);
	v[0].x = static_cast<float>(s.light_x);
	v[0].y = static_cast<float>(s.light_y);
	const int n = std::clamp(s.source.extra_count, 0, static_cast<int>(std::size(s.source.extra)));
	for (int i = 0; i < n; i++) {
		LightSource l;
		l.x = static_cast<float>(s.source.extra[i].x);
		l.y = static_cast<float>(s.source.extra[i].y);
		l.brightness = static_cast<float>(s.source.extra[i].brightness / 100.0);
		v.push_back(l);
	}
	return v;
}

bool image_param(FILTER_PROC_VIDEO* video, OBJECT_HANDLE object, double offset, OBJECT_IMAGE_PARAM* p) {
	*p = OBJECT_IMAGE_PARAM{};
	return video->get_output_image_param && video->get_output_image_param(object, offset, p, sizeof(*p)) && std::isfinite(p->x) && std::isfinite(p->y) && std::isfinite(p->rz);
}

Transform2D placement(const OBJECT_IMAGE_PARAM& p) { return Transform2D::place(p.x, p.y, p.rz, p.sx, p.sy); }

// シーンの座標から、このフレアの画像の座標へ。フレアの側の「標準描画」で動かした分を打ち消す
Transform2D scene_to_image(FILTER_PROC_VIDEO* video) {
	OBJECT_IMAGE_PARAM own;
	if (video->object->is_filter_object() || !image_param(video, nullptr, 0, &own)) return {};
	return placement(own).inverse();
}

// 対象のオブジェクト。自動なら、すぐ上(番号の小さいほう)のレイヤーから探す
OBJECT_HANDLE find_target(FILTER_PROC_VIDEO* video, int layer, int* found) {
	if (!video->get_image_object) return nullptr;
	if (layer > 0) {
		*found = layer - 1;
		OBJECT_HANDLE o = video->get_image_object(layer - 1, 0);
		return o == video->object->handle ? nullptr : o; // 自分には付けられない
	}
	for (int l = video->object->effect_layer - 1; l >= 0; l--) {
		if (OBJECT_HANDLE o = video->get_image_object(l, 0)) {
			*found = l;
			return o;
		}
	}
	return nullptr;
}

ID3D11Texture2D* copy_layer(FILTER_PROC_VIDEO* video, int number) {
	const std::wstring name = L"layer:" + std::to_wstring(number) + L"+"; // + は、そのオブジェクトに足したフィルタも掛ける指定
	if (!video->copy_image_resource || !video->get_image_resource_texture2d || !video->copy_image_resource(kResource, name.c_str())) return nullptr;
	return video->get_image_resource_texture2d(kResource);
}

// 画像リソース名 "layer:N" の N を 0 と 1 のどちらから数えるかは、SDK のヘッダに書かれていない。
// いちばん上のオブジェクト(レイヤー m)で確かめる: 0 から数えるなら "layer:m" で取れ、1 からなら何も無いので取れない
int layer_base(FILTER_PROC_VIDEO* video) {
	static std::atomic<int> base{ -1 };
	if (base >= 0) return base;
	int top = 0;
	while (top < 1000 && !video->get_image_object(top, 0)) top++;
	if (top >= 1000) return 1;
	const bool from_zero = copy_layer(video, top) != nullptr && copy_layer(video, 9999) == nullptr;
	base = from_zero ? 0 : 1;
	FINFO(L"レイヤーの画像の番号は %d から数えます", base.load());
	return base;
}

void resolve_object(FILTER_PROC_VIDEO* video, const LightOptions& o, LightSnapshot* out) {
	int layer = 0;
	OBJECT_HANDLE target = find_target(video, o.layer, &layer);
	out->found = target != nullptr;
	if (!target) return;
	// 遅れの時刻を真ん中にして、前後をならす
	constexpr int kSamples = 9;
	const int n = o.smooth > 0 ? kSamples : 1;
	double sum = 0, x = 0, y = 0, sx = 0, sy = 0, alpha = 0, turn = 0, first = 0;
	for (int i = 0; i < n; i++) {
		const double t = n > 1 ? static_cast<double>(i) / (n - 1) * 2 - 1 : 0, w = 1 - 0.8 * t * t;
		OBJECT_IMAGE_PARAM p;
		if (!image_param(video, target, -o.delay + t * o.smooth * 0.5, &p)) continue; // オブジェクトの始まりより前など
		if (sum == 0) first = p.rz;
		sum += w;
		x += w * p.x; y += w * p.y; sx += w * p.sx; sy += w * p.sy; alpha += w * p.alpha; turn += w * (p.rz - first);
	}
	OBJECT_IMAGE_PARAM p;
	if (sum > 0) {
		p = OBJECT_IMAGE_PARAM{};
		p.x = static_cast<float>(x / sum); p.y = static_cast<float>(y / sum);
		p.sx = static_cast<float>(sx / sum); p.sy = static_cast<float>(sy / sum);
		p.rz = static_cast<float>(first + turn / sum);
		p.alpha = static_cast<float>(alpha / sum);
	} else if (!image_param(video, target, 0, &p)) {
		out->found = false;
		return;
	}
	// ずれは対象の上の位置。対象が回ったり大きくなったりすると、一緒に動く
	out->offset = placement(p).then(scene_to_image(video));
	out->has_offset = true;
	LightSource l;
	out->offset.apply(static_cast<float>(o.offset_x), static_cast<float>(o.offset_y), &l.x, &l.y);
	if (o.object_alpha) l.brightness = std::clamp(p.alpha, 0.0f, 1.0f);
	const float size = std::sqrt(std::fabs(p.sx * p.sy));
	l.scale = 1 + (size - 1) * static_cast<float>(std::clamp(o.object_size / 100.0, 0.0, 1.0));
	out->lights.push_back(l);
}

void resolve_picture(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, GridSampler& sampler, const LightOptions& o, ID3D11Texture2D* image, LightSnapshot* out) {
	const bool outline = o.kind == LightKind::Outline;
	ID3D11Texture2D* source = nullptr;
	Transform2D place;
	if (o.layer > 0 || (outline && !image)) {
		// レイヤーの絵。オブジェクトの置き方に合わせて動かす
		int layer = 0;
		OBJECT_HANDLE target = find_target(video, o.layer, &layer);
		OBJECT_IMAGE_PARAM p;
		if (target && image_param(video, target, 0, &p)) {
			source = copy_layer(video, layer + layer_base(video));
			place = placement(p).then(scene_to_image(video));
		}
	} else if (image) {
		source = image; // 掛ける画像そのもの
	} else if (video->get_framebuffer_texture2d) {
		source = video->get_framebuffer_texture2d(); // 下の絵(このレイヤーより前に描かれたもの)全体
		place = scene_to_image(video);
	}
	SampleGrid grid;
	out->found = source && sampler.sample(ctx, source, outline ? o.resolution * 2 : o.resolution, outline && o.outline_alpha, &grid);
	if (!out->found) return;
	D3D11_TEXTURE2D_DESC desc;
	source->GetDesc(&desc);
	out->lights = outline ? along_outline(grid, o.outline) : find_spots(grid, o.spots);
	for (size_t i = 0; i < out->lights.size(); i++) {
		LightSource& l = out->lights[i];
		place.apply((l.x - 0.5f) * static_cast<float>(desc.Width), (l.y - 0.5f) * static_cast<float>(desc.Height), &l.x, &l.y);
		if (i == 0) {
			out->offset.t[0] = l.x;
			out->offset.t[1] = l.y;
			out->has_offset = true;
		}
		l.x += static_cast<float>(o.offset_x);
		l.y += static_cast<float>(o.offset_y);
	}
}

//--- 編集ウィンドウのための控え ---
struct Remembered { int64_t object; LightSnapshot snapshot; };
std::mutex g_mutex;
std::list<Remembered> g_remembered; // 新しい順
HWND g_notify = nullptr;
UINT g_message = 0;

} // namespace

void place_points(FlareSettings* s, int width, int height) {
	std::vector<LightSource> v = points(*s);
	finish(&v, s->source, width, height);
	s->lights = std::move(v);
}

LightSnapshot resolve_lights(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, GridSampler& sampler, const FlareSettings& s, ID3D11Texture2D* image, int width, int height) {
	LightSnapshot out;
	out.width = width;
	out.height = height;
	switch (s.source.kind) {
	case LightKind::Object: resolve_object(video, s.source, &out); break;
	case LightKind::Spots:
	case LightKind::Outline: resolve_picture(video, ctx, sampler, s.source, image, &out); break;
	default: out.lights = points(s); break;
	}
	finish(&out.lights, s.source, width, height);
	return out;
}

void remember_lights(FILTER_PROC_VIDEO* video, const LightSnapshot& snapshot) {
	const int64_t id = video->edit && video->edit->get_object_id && video->object->handle ? video->edit->get_object_id(video->object->handle) : video->object->id;
	std::lock_guard<std::mutex> lock(g_mutex);
	auto it = std::find_if(g_remembered.begin(), g_remembered.end(), [&](const Remembered& r) { return r.object == id; });
	bool changed = true;
	if (it != g_remembered.end()) {
		changed = !same(it->snapshot.lights, snapshot.lights) || it->snapshot.found != snapshot.found;
		it->snapshot = snapshot;
		g_remembered.splice(g_remembered.begin(), g_remembered, it);
	} else {
		g_remembered.push_front({ id, snapshot });
		if (g_remembered.size() > 64) g_remembered.pop_back();
	}
	if (changed && g_notify) PostMessageW(g_notify, g_message, 0, 0);
}

bool last_lights(int64_t object, LightSnapshot* out) {
	std::lock_guard<std::mutex> lock(g_mutex);
	for (const Remembered& r : g_remembered) {
		if (r.object != object) continue;
		*out = r.snapshot;
		return true;
	}
	return false;
}

void watch_lights(HWND notify, UINT message) {
	std::lock_guard<std::mutex> lock(g_mutex);
	g_notify = notify;
	g_message = message;
}

} // namespace flare::host
