// 光源の位置を決める: 座標・3D座標・ほかのオブジェクト・画像の明るい部分・形の輪郭。ものの後ろに隠れているかも、ここで調べる
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <d3d11.h>
#include <plugin2.h>
#include <filter2.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <list>
#include <mutex>
#include <string>

#include "lights.h"
#include "../core/log.h"

namespace flare::host {

namespace {

bool same(const LightSnapshot& p, const LightSnapshot& q) {
	const std::vector<LightSource>&a = p.lights, &b = q.lights;
	if (a.size() != b.size() || p.found != q.found || p.occluders != q.occluders || p.shaft_picture != q.shaft_picture || p.surface_picture != q.surface_picture || p.hidden.size() != q.hidden.size() || p.view != q.view || p.shift != q.shift || std::memcmp(&p.camera, &q.camera, sizeof(Camera)) != 0 || std::memcmp(&p.to_image, &q.to_image, sizeof(Transform2D)) != 0) return false;
	for (size_t i = 0; i < a.size(); i++) {
		if (std::fabs(a[i].x - b[i].x) > 0.05f || std::fabs(a[i].y - b[i].y) > 0.05f || std::fabs(a[i].brightness - b[i].brightness) > 0.002f || std::fabs(a[i].scale - b[i].scale) > 0.002f || a[i].tint != b[i].tint) return false;
	}
	for (size_t i = 0; i < p.hidden.size(); i++) if (std::fabs(p.hidden[i] - q.hidden[i]) > 0.002f) return false;
	return true;
}

// 登場と退場で動かす
void shift_lights(std::vector<LightSource>* lights, const FlareSettings& s) {
	for (LightSource& l : *lights) {
		l.x += s.light_shift[0];
		l.y += s.light_shift[1];
	}
}

// 隠れ具合・端での弱め方・「描く光源」
void finish(std::vector<LightSource>* lights, const FlareSettings& s, const std::vector<float>& hidden, int width, int height) {
	const LightOptions& o = s.source;
	const float w = static_cast<float>(width), h = static_cast<float>(height);
	for (size_t i = 0; i < lights->size(); i++) {
		LightSource& l = (*lights)[i];
		l.id = static_cast<uint32_t>(i);
		l.brightness *= edge_factor(l.x + w * 0.5f, l.y + h * 0.5f, w, h, o.edge);
		if (hidden.size() == lights->size()) {
			l.brightness *= 1 - hidden[i] * std::clamp(s.occlusion.strength, 0.0f, 1.0f);
			l.scale *= 1 - hidden[i] * std::clamp(s.occlusion.shrink, 0.0f, 1.0f);
			if (l.brightness < 1e-4f) l.brightness = 0;
		}
	}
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

Point3 point_at(const FlareSettings& s, int point) {
	if (point < PointExtra) return { s.light_x, s.light_y, s.light_z };
	const auto& e = s.source.extra[point - PointExtra];
	return { e.x, e.y, e.z };
}

// 「3D座標」の光源を、画像の中に置く
std::vector<LightSource> space_points(const FlareSettings& s, const Camera& camera, const Transform2D& to_image) {
	std::vector<LightSource> v = points(s);
	const Point3 front = Placement::make({}, { s.source.facing_x, s.source.facing_y, 0 }, { 1, 1, 1 }, {}).front();
	for (size_t i = 0; i < v.size(); i++) {
		LightSource& l = v[i];
		place_light(&l, camera, point_at(s, i ? PointExtra + static_cast<int>(i) - 1 : static_cast<int>(PointLight)), &front, s.source.depth);
		if (!to_image.apply(l.x, l.y, &l.x, &l.y)) l.brightness = 0;
	}
	return v;
}
std::vector<Point3> space_positions(const FlareSettings& s) {
	std::vector<Point3> v{ point_at(s, PointLight) };
	const int n = std::clamp(s.source.extra_count, 0, static_cast<int>(std::size(s.source.extra)));
	for (int i = 0; i < n; i++) v.push_back(point_at(s, PointExtra + i));
	return v;
}

bool image_param(FILTER_PROC_VIDEO* video, OBJECT_HANDLE object, double offset, OBJECT_IMAGE_PARAM* p) {
	*p = OBJECT_IMAGE_PARAM{};
	return video->get_output_image_param && video->get_output_image_param(object, offset, p, sizeof(*p)) && std::isfinite(p->x) && std::isfinite(p->y) && std::isfinite(p->z) && std::isfinite(p->rx) && std::isfinite(p->ry) && std::isfinite(p->rz);
}

Placement placement(const OBJECT_IMAGE_PARAM& p) {
	return Placement::make({ p.x, p.y, p.z }, { p.rx, p.ry, p.rz }, { p.sx, p.sy, p.sz }, { p.cx, p.cy, p.cz });
}

// 今の視点。カメラ制御の対象でなければ、標準の視点
Camera current_camera(FILTER_PROC_VIDEO* video, LightSnapshot::View* view) {
	*view = LightSnapshot::View::Plain;
	const CAMERA_MODE mode = video->get_camera_mode ? video->get_camera_mode() : CAMERA_MODE::OFF;
	CAMERA_PARAM p = {};
	if (mode == CAMERA_MODE::OFF || !video->get_camera_param || !video->get_camera_param(&p, sizeof(p))) return {};
	// 上方向の Y の符号(画面の上がマイナスか)は、SDK のヘッダに書かれていない。
	// カメラが逆さまになることはまれなので、最初に見た向きを上とみなす
	static std::atomic<int> sign{ 0 };
	if (!sign && std::fabs(p.up.y) > 0.3f) {
		sign = p.up.y > 0 ? -1 : 1;
		FINFO(L"カメラの上方向は (%.2f, %.2f, %.2f)。Y の%lsを画面の上とみなします", p.up.x, p.up.y, p.up.z, p.up.y > 0 ? L"プラス" : L"マイナス");
	}
	*view = mode == CAMERA_MODE::EDIT_VIEW ? LightSnapshot::View::Edit : LightSnapshot::View::Camera;
	const double k = sign < 0 ? -1 : 1;
	return Camera::look({ p.pos.x, p.pos.y, p.pos.z }, { p.target.x, p.target.y, p.target.z }, { p.up.x * k, p.up.y * k, p.up.z * k }, p.angle, p.distance);
}

// 画面の位置から、フレアを描く画像の中の位置へ。フレアの側の「標準描画」で動かした分を打ち消す
Transform2D screen_to_image(FILTER_PROC_VIDEO* video, const Camera& camera, const PinnedPlane& plane) {
	if (plane.pinned) return plane.own.inverse();
	OBJECT_IMAGE_PARAM own;
	if (video->object->is_filter_object() || !image_param(video, nullptr, 0, &own)) return {};
	return placement(own).view(video->object->is_camera_target() ? camera : Camera{}).inverse();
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
	const std::wstring resource = L"resource:LuminousFlare" + std::to_wstring(number); // フィルタ処理のあとに本体が捨てる
	if (!video->copy_image_resource || !video->get_image_resource_texture2d || !video->copy_image_resource(resource.c_str(), name.c_str())) return nullptr;
	return video->get_image_resource_texture2d(resource.c_str());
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

// 光源を作る絵に、レイヤーのオブジェクトを使うか
bool source_uses_layer(const LightOptions& o, bool has_image) {
	return (o.kind == LightKind::Spots || o.kind == LightKind::Outline) && (o.layer > 0 || (o.kind == LightKind::Outline && !has_image));
}
// 絵をどこから取るか(隠すもの・光の筋・照り返し)
struct PictureFrom {
	enum class From { Nothing, Picture, Below, Layer } from = From::Nothing; // 無い・掛ける画像そのもの・下の絵・レイヤーのオブジェクト
	OBJECT_HANDLE target = nullptr;
	int layer = 0; // 0 から数えた番号
};
// 隠すものを決める。並びは OcclusionOptions::at と同じ。
// 「不透明な所」が自動なら、掛ける画像、すぐ上のオブジェクト、その上のオブジェクト…の順に、まだ使っていないものを選ぶ
std::vector<PictureFrom> list_occluders(FILTER_PROC_VIDEO* video, const FlareSettings& s, bool has_image) {
	const OcclusionOptions& q = s.occlusion;
	std::vector<PictureFrom> list(static_cast<size_t>(q.count()));
	if (list.empty()) return list;
	// 光源を付けたオブジェクトと、番号で選んであるオブジェクトは、自動では選ばない
	std::vector<int> taken;
	int layer = 0;
	if ((s.source.kind == LightKind::Object || source_uses_layer(s.source, has_image)) && find_target(video, s.source.layer, &layer)) taken.push_back(layer);
	for (int i = 0; i < q.count(); i++) if (q.at(i).layer > 0) taken.push_back(q.at(i).layer - 1);
	bool image_left = has_image;
	int above = video->object->effect_layer;
	for (int i = 0; i < q.count(); i++) {
		const OccluderOptions& o = q.at(i);
		PictureFrom& to = list[static_cast<size_t>(i)];
		if (o.layer > 0) {
			to.target = find_target(video, o.layer, &to.layer);
		} else if (o.kind != OcclusionKind::Alpha) {
			to.from = has_image ? PictureFrom::From::Picture : PictureFrom::From::Below;
		} else if (image_left) {
			to.from = PictureFrom::From::Picture;
			image_left = false;
		} else {
			while (!to.target && video->get_image_object && --above >= 0) {
				if (std::find(taken.begin(), taken.end(), above) != taken.end()) continue;
				to.target = video->get_image_object(above, 0);
				to.layer = above;
			}
		}
		if (to.target) to.from = PictureFrom::From::Layer;
	}
	return list;
}

// 光の筋と照り返しに使う絵。自動なら、掛ける画像、by_alpha ならすぐ上のオブジェクト(光源を付けたものは飛ばす)、それ以外は下の絵の全体
PictureFrom find_picture(FILTER_PROC_VIDEO* video, const FlareSettings& s, int number, bool by_alpha, bool has_image) {
	FlareSettings one = s;
	one.occlusion.first = { by_alpha ? OcclusionKind::Alpha : OcclusionKind::Bright, number, 0, 0 };
	one.occlusion.extra_count = 0;
	return list_occluders(video, one, has_image).front();
}
bool shafts_by_alpha(const FlareSettings& s) { return s.shafts.kind == ShaftKind::AlphaShadow || s.shafts.kind == ShaftKind::Alpha; }
PictureFrom shaft_picture(FILTER_PROC_VIDEO* video, const FlareSettings& s, bool has_image) { return find_picture(video, s, s.shaft_layer, shafts_by_alpha(s), has_image); }
// 下の絵の全体には輪郭が無いので、「輪郭だけ」ではオブジェクトを使う
PictureFrom surface_picture(FILTER_PROC_VIDEO* video, const FlareSettings& s, bool has_image) { return find_picture(video, s, s.surface_layer, s.surface.kind == SurfaceKind::Rim, has_image); }

void resolve_object(FILTER_PROC_VIDEO* video, const LightOptions& o, double shift, LightSnapshot* out) {
	int layer = 0;
	OBJECT_HANDLE target = find_target(video, o.layer, &layer);
	out->found = target != nullptr;
	if (!target) return;
	// 遅れの時刻を真ん中にして、前後をならす
	constexpr int kSamples = 9;
	const int n = o.smooth > 0 ? kSamples : 1;
	constexpr size_t kFields = sizeof(OBJECT_IMAGE_PARAM) / sizeof(float);
	double sum = 0, total[kFields] = {};
	OBJECT_IMAGE_PARAM p;
	for (int i = 0; i < n; i++) {
		const double t = n > 1 ? static_cast<double>(i) / (n - 1) * 2 - 1 : 0, w = 1 - 0.8 * t * t;
		if (!image_param(video, target, shift - o.delay + t * o.smooth * 0.5, &p)) continue; // オブジェクトの始まりより前など
		float field[kFields];
		std::memcpy(field, &p, sizeof(p));
		for (size_t k = 0; k < kFields; k++) total[k] += w * field[k];
		sum += w;
	}
	if (sum > 0) {
		float field[kFields];
		for (size_t k = 0; k < kFields; k++) field[k] = static_cast<float>(total[k] / sum);
		std::memcpy(&p, field, sizeof(p));
	} else if (!image_param(video, target, 0, &p)) {
		out->found = false;
		return;
	}
	// ずれは対象の上の位置。対象が回ったり大きくなったりすると、一緒に動く
	const Placement place = placement(p);
	out->offset = place.view(out->camera).then(out->to_image);
	out->has_offset = true;
	LightSource l;
	const Point3 front = place.front(), at = place.apply({ o.offset_x, o.offset_y, 0 });
	out->points = { at };
	place_light(&l, out->camera, at, &front, o.depth);
	if (!out->to_image.apply(l.x, l.y, &l.x, &l.y)) l.brightness = 0;
	if (o.object_alpha) l.brightness *= std::clamp(p.alpha, 0.0f, 1.0f);
	const float size = std::sqrt(std::fabs(p.sx * p.sy));
	l.scale *= 1 + (size - 1) * static_cast<float>(std::clamp(o.object_size / 100.0, 0.0, 1.0));
	out->lights.push_back(l);
}

// 絵の中で見つけた光源を、描く画像の中に置く。レイヤーの絵は、shift 秒だけ離れた時刻のオブジェクトの置き方に合わせる
void place_picture(FILTER_PROC_VIDEO* video, const LightOptions& o, const PictureLights& picture, double shift, LightSnapshot* out) {
	Transform2D place = picture.place; // 絵の中の位置から、画像の中の位置へ
	Placement plane;                   // レイヤーの絵の、3D での置き方
	const bool in_space = picture.target != nullptr;
	if (in_space) {
		OBJECT_IMAGE_PARAM p;
		if (!image_param(video, picture.target, shift, &p) && !image_param(video, picture.target, 0, &p)) return;
		plane = placement(p);
		place = plane.view(out->camera).then(out->to_image);
	}
	out->lights = picture.found;
	for (size_t i = 0; i < out->lights.size(); i++) {
		LightSource& l = out->lights[i];
		const float x = (l.x - 0.5f) * picture.width, y = (l.y - 0.5f) * picture.height;
		if (in_space) {
			const Point3 front = plane.front(), at = plane.apply({ x, y, 0 });
			out->points.push_back(at);
			place_light(&l, out->camera, at, &front, o.depth);
		}
		if (!place.apply(x, y, &l.x, &l.y)) l.brightness = 0;
		if (i == 0) {
			out->offset = Transform2D::shift(l.x, l.y);
			out->has_offset = true;
		}
		l.x += static_cast<float>(o.offset_x);
		l.y += static_cast<float>(o.offset_y);
	}
}

void resolve_picture(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, GridSampler& sampler, const LightOptions& o, ID3D11Texture2D* image, const LayerImages& layers, PictureLights* picture, LightSnapshot* out) {
	const bool outline = o.kind == LightKind::Outline;
	ID3D11Texture2D* source = nullptr;
	if (source_uses_layer(o, image != nullptr)) {
		// レイヤーの絵。オブジェクトの置き方に合わせて動かす
		int layer = 0;
		OBJECT_HANDLE target = find_target(video, o.layer, &layer);
		OBJECT_IMAGE_PARAM p;
		if (target && image_param(video, target, 0, &p)) {
			source = layers.get(layer);
			picture->target = target;
		}
	} else if (image) {
		source = image; // 掛ける画像そのもの
	} else if (video->get_framebuffer_texture2d) {
		source = video->get_framebuffer_texture2d(); // 下の絵(このレイヤーより前に描かれたもの)全体
		picture->place = out->to_image;
	}
	GridRequest request;
	request.short_side = outline ? o.resolution * 2 : o.resolution;
	if (outline && o.outline_alpha) request.value = GridValue::Alpha;
	out->found = source && sampler.sample(ctx, source, request, &picture->grid);
	if (!out->found) return;
	D3D11_TEXTURE2D_DESC desc;
	source->GetDesc(&desc);
	picture->width = static_cast<float>(desc.Width);
	picture->height = static_cast<float>(desc.Height);
	picture->found = outline ? along_outline(picture->grid, o.outline) : find_spots(picture->grid, o.spots);
	place_picture(video, o, *picture, 0, out);
}

// 絵と、その置き方
struct PlacedPicture {
	ID3D11Texture2D* texture = nullptr; // 無いときと、真横を向いていて見えないときは nullptr
	Transform2D to_picture;             // 描く画像の中心からの位置 → 絵の中の位置(0〜1)
	Placement plane;
	float alpha = 1;
	bool in_space = false; // plane に意味があるか
	bool opaque = false;   // 全体を不透明とみなすか(下の絵)
};
PlacedPicture place_picture_from(FILTER_PROC_VIDEO* video, const PictureFrom& from, ID3D11Texture2D* image, const LayerImages& layers, const LightSnapshot& now) {
	PlacedPicture out;
	Transform2D place;
	OBJECT_IMAGE_PARAM p;
	ID3D11Texture2D* source = nullptr;
	if (from.from == PictureFrom::From::Layer && image_param(video, from.target, 0, &p)) {
		source = layers.get(from.layer);
		out.plane = placement(p);
		out.alpha = p.alpha;
		out.in_space = true;
		place = out.plane.view(now.camera).then(now.to_image);
	} else if (from.from == PictureFrom::From::Picture) {
		source = image;
	} else if (from.from == PictureFrom::From::Below && video->get_framebuffer_texture2d) {
		source = video->get_framebuffer_texture2d();
		place = now.to_image;
		out.opaque = true;
	}
	if (!source || !place.invertible()) return out;
	D3D11_TEXTURE2D_DESC desc;
	source->GetDesc(&desc);
	out.to_picture = place.inverse().then(Transform2D::place(0.5f, 0.5f, 0, 1.0f / static_cast<float>(desc.Width), 1.0f / static_cast<float>(desc.Height)));
	out.texture = source;
	return out;
}
// カメラから光源へ向かう線が、絵の面と、光源より奥で交わるか(光源のほうが手前にあるか)
bool in_front(const Point3& light, const PlacedPicture& picture, const Camera& camera) {
	const Point3 ray = light - camera.pos, normal = picture.plane.front();
	const double toward = normal.dot(ray), cross = normal.dot(picture.plane.pos - camera.pos) / toward;
	return std::fabs(toward) > 1e-9 && cross > 1 + 0.5 / std::max(ray.length(), 1.0);
}

// 光源ごとに、隠すものとの重なりを調べる
void resolve_occlusion(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, LightSamplers& samplers, const FlareSettings& s, ID3D11Texture2D* image, const LayerImages& layers, int width, int height, LightSnapshot* out) {
	const OcclusionOptions& q = s.occlusion;
	if (!q.used() || out->lights.empty()) return;
	out->hidden.assign(out->lights.size(), 0.0f);
	const std::vector<PictureFrom> list = list_occluders(video, s, image != nullptr);
	out->occluders.assign(list.size(), false);
	struct Wall {
		SampleGrid grid;
		PlacedPicture picture;
		bool started = false;
	};
	std::vector<Wall> walls(list.size());
	for (size_t i = 0; i < list.size(); i++) {
		const OccluderOptions& o = q.at(static_cast<int>(i));
		Wall& wall = walls[i];
		wall.picture = place_picture_from(video, list[i], image, layers, *out);
		GridRequest request;
		request.value = o.kind == OcclusionKind::Alpha ? GridValue::Alpha : o.kind == OcclusionKind::Bright ? GridValue::Bright : GridValue::Dark;
		request.threshold = o.threshold;
		request.soft = o.soft;
		request.opaque = wall.picture.opaque;
		wall.started = wall.picture.texture && samplers.occluder[i].start(ctx, wall.picture.texture, request);
	}
	for (size_t i = 0; i < walls.size(); i++) out->occluders[i] = walls[i].started && samplers.occluder[i].read(ctx, &walls[i].grid);
	const float radius = std::max(q.radius, 0.0f) * static_cast<float>(std::min(width, height));
	std::vector<Cover> covers;
	for (size_t i = 0; i < out->lights.size(); i++) {
		const LightSource& l = out->lights[i];
		if (!(l.brightness > 0)) continue;
		covers.clear();
		for (size_t k = 0; k < walls.size(); k++) {
			const Wall& wall = walls[k];
			if (!out->occluders[k]) continue;
			// 手前にあるものだけに隠れる
			if (q.depth && wall.picture.in_space && out->points.size() == out->lights.size() && in_front(out->points[i], wall.picture, out->camera)) continue;
			covers.push_back({ &wall.grid, wall.picture.to_picture, wall.picture.alpha });
		}
		out->hidden[i] = covered(covers, l.x, l.y, radius * l.scale);
	}
}

//--- 編集ウィンドウのための控え ---
struct Remembered { int64_t object; LightSnapshot snapshot; };
std::mutex g_mutex;
std::list<Remembered> g_remembered; // 新しい順
HWND g_notify = nullptr;
UINT g_message = 0;

} // namespace

void LayerImages::collect(FILTER_PROC_VIDEO* video, const FlareSettings& settings, const FlareDef& flare, bool has_image) {
	// 相手のオブジェクトにもフレアが付いていると、ここからもう一度描画に入る。互いに使い合っていても終わるようにする
	static thread_local int depth = 0;
	if (depth >= 2) return;
	depth++;
	const auto add = [&](int layer) {
		if (layer < 0 || get(layer) || !video->get_image_object || !video->get_image_object(layer, 0)) return;
		if (ID3D11Texture2D* t = copy_layer(video, layer + layer_base(video))) images_.push_back({ layer, t });
	};
	int layer = -1;
	if (source_uses_layer(settings.source, has_image) && find_target(video, settings.source.layer, &layer)) add(layer);
	for (const PictureFrom& o : list_occluders(video, settings, has_image)) if (o.from == PictureFrom::From::Layer) add(o.layer);
	const auto add_picture = [&](const PictureFrom& from) { if (from.from == PictureFrom::From::Layer) add(from.layer); };
	if (settings.shafts.kind != ShaftKind::None) add_picture(shaft_picture(video, settings, has_image));
	if (settings.surface.kind != SurfaceKind::None) add_picture(surface_picture(video, settings, has_image));
	for (const Element& e : flare.elements) {
		const int n = e.visible ? file_layer(e.file) : 0;
		if (n > 0 && find_target(video, n, &layer)) add(layer);
	}
	depth--;
}

ID3D11Texture2D* LayerImages::get(int layer) const {
	for (const Image& i : images_) if (i.layer == layer) return i.texture.Get();
	return nullptr;
}

PinnedPlane pin_to_screen(FILTER_PROC_VIDEO* video) {
	PinnedPlane plane;
	LightSnapshot::View view;
	const Camera camera = current_camera(video, &view);
	if (view == LightSnapshot::View::Plain || !video->object->is_camera_target() || !video->param || !video->set_billboard_mode) return plane;
	OBJECT_IMAGE_PARAM own = {};
	own.sx = own.sy = own.sz = 1;
	OBJECT_IMAGE_PARAM read;
	if (image_param(video, nullptr, 0, &read)) own = read;
	// カメラの正面の、画面と同じ大きさに見える所に置いて、カメラに向ける
	Point3 at = camera.at(own.x, own.y, camera.distance);
	alignas(16) float m[16] = {};
	if (video->object->is_group_target() && video->get_group_matrix && video->get_group_matrix(reinterpret_cast<DirectX::XMMATRIX*>(m))) {
		// グループ制御はこのあとに掛かるので、先に打ち消しておく(行ベクトルに右から掛ける行列)
		const Point3 x{ m[0], m[1], m[2] }, y{ m[4], m[5], m[6] }, z{ m[8], m[9], m[10] }, d = at - Point3{ m[12], m[13], m[14] };
		const double det = x.dot(y.cross(z));
		if (std::isfinite(det) && std::fabs(det) > 1e-9) at = Point3{ d.dot(y.cross(z)), d.dot(z.cross(x)), d.dot(x.cross(y)) } * (1 / det);
	}
	if (!at.finite()) return plane;
	video->param->x = static_cast<float>(at.x - own.x);
	video->param->y = static_cast<float>(at.y - own.y);
	video->param->z = static_cast<float>(at.z - own.z);
	video->param->rx = -own.rx;
	video->param->ry = -own.ry;
	video->set_billboard_mode(BILLBOARD_MODE::CAMERA);
	plane.pinned = true;
	plane.own = Placement::make({ own.x, own.y, 0 }, { 0, 0, own.rz }, { own.sx, own.sy, 1 }, { own.cx, own.cy, 0 }).view({});
	return plane;
}

void place_points(FlareSettings* s, const LightSnapshot& last, int width, int height) {
	std::vector<LightSource> v = s->source.kind == LightKind::Space ? space_points(*s, last.camera, last.to_image) : points(*s);
	shift_lights(&v, *s);
	finish(&v, *s, last.hidden, width, height);
	s->lights = std::move(v);
}

bool locate_point(const FlareSettings& s, const LightSnapshot& last, int point, float* x, float* y) {
	return last.camera.project(point_at(s, point), x, y) && last.to_image.apply(*x, *y, x, y);
}

void move_point(FlareSettings* s, const LightSnapshot& last, int point, float x, float y) {
	float sx, sy;
	if (!last.to_image.inverse().apply(x, y, &sx, &sy)) return;
	const Point3 from = point_at(*s, point), to = last.camera.at(sx, sy, last.camera.depth(from));
	const double z = std::fabs(to.z - from.z) > 0.05 ? to.z : from.z;
	if (point < PointExtra) {
		s->light_x = to.x; s->light_y = to.y; s->light_z = z;
	} else {
		auto& e = s->source.extra[point - PointExtra];
		e.x = to.x; e.y = to.y; e.z = z;
	}
}

LightSnapshot resolve_lights(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, LightSamplers& samplers, const FlareSettings& s, ID3D11Texture2D* image, const LayerImages& layers, const PinnedPlane& plane, int width, int height, PictureLights* picture) {
	LightSnapshot out;
	out.width = width;
	out.height = height;
	if (needs_snapshot(s)) {
		out.camera = current_camera(video, &out.view);
		out.to_image = screen_to_image(video, out.camera, plane);
	}
	switch (s.source.kind) {
	case LightKind::Space:
		out.lights = space_points(s, out.camera, out.to_image);
		out.points = space_positions(s);
		break;
	case LightKind::Object: resolve_object(video, s.source, 0, &out); break;
	case LightKind::Spots:
	case LightKind::Outline: resolve_picture(video, ctx, samplers.source, s.source, image, layers, picture, &out); break;
	default: out.lights = points(s); break;
	}
	shift_lights(&out.lights, s);
	out.shift = s.light_shift;
	resolve_occlusion(video, ctx, samplers, s, image, layers, width, height, &out);
	out.open = out.lights;
	finish(&out.open, s, {}, width, height);
	finish(&out.lights, s, out.hidden, width, height);
	return out;
}

SceneParams resolve_scene(FILTER_PROC_VIDEO* video, const FlareSettings& s, const FrameParams& frame, ID3D11Texture2D* image, const LayerImages& layers, int width, int height, LightSnapshot* now) {
	SceneParams scene;
	scene.shafts = s.shafts;
	scene.surface = s.surface;
	if (!frame.lights) return scene;
	const Transform2D center = Transform2D::shift(static_cast<float>(width) * -0.5f, static_cast<float>(height) * -0.5f);
	const auto put = [&](const PictureFrom& from, ScenePicture* to) {
		const PlacedPicture p = place_picture_from(video, from, image, layers, *now);
		*to = { p.texture, center.then(p.to_picture), p.alpha, p.opaque };
		return p;
	};
	PlacedPicture wall;
	if (s.shafts.kind != ShaftKind::None) {
		wall = put(shaft_picture(video, s, image != nullptr), &scene.shaft_picture);
		now->shaft_picture = wall.texture != nullptr;
	}
	if (s.surface.kind != SurfaceKind::None) now->surface_picture = put(surface_picture(video, s, image != nullptr), &scene.surface_picture).texture != nullptr;
	const size_t n = frame.lights->size();
	for (size_t i = 0; i < n; i++) {
		LightSource l = (*frame.lights)[i];
		// 登場と退場では、光源のそばの要素と同じように光る
		const EntrancePlace place{ 0, 0, n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f };
		l.brightness *= frame.brightness * (frame.entrance.active() ? entrance_gain(frame.entrance, place).brightness : 1.0f);
		scene.lights.push_back(l);
		scene.in_front.push_back(wall.in_space && l.id < now->points.size() && in_front(now->points[l.id], wall, now->camera));
	}
	return scene;
}

std::vector<LightSource> lights_at(FILTER_PROC_VIDEO* video, const FlareSettings& s, const LightSnapshot& now, const PictureLights& picture, int width, int height) {
	LightSnapshot out;
	out.camera = now.camera;
	out.to_image = now.to_image;
	switch (s.source.kind) {
	case LightKind::Space: out.lights = space_points(s, now.camera, now.to_image); break;
	case LightKind::Object: resolve_object(video, s.source, s.shift, &out); break;
	case LightKind::Spots: place_picture(video, s.source, picture, s.shift, &out); break;
	case LightKind::Outline: {
		PictureLights moved = picture;
		if (now.found) moved.found = along_outline(picture.grid, s.source.outline); // 「輪郭の位置」が動いているとき
		place_picture(video, s.source, moved, s.shift, &out);
		break;
	}
	default: out.lights = points(s); break;
	}
	shift_lights(&out.lights, s);
	finish(&out.lights, s, now.hidden, width, height);
	return out.lights.size() == now.lights.size() ? out.lights : now.lights;
}

int64_t object_id(FILTER_PROC_VIDEO* video) {
	return video->edit && video->edit->get_object_id && video->object->handle ? video->edit->get_object_id(video->object->handle) : video->object->id;
}

void remember_lights(FILTER_PROC_VIDEO* video, const LightSnapshot& snapshot) {
	const int64_t id = object_id(video);
	std::lock_guard<std::mutex> lock(g_mutex);
	auto it = std::find_if(g_remembered.begin(), g_remembered.end(), [&](const Remembered& r) { return r.object == id; });
	bool changed = true;
	if (it != g_remembered.end()) {
		changed = !same(it->snapshot, snapshot);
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

void notify_drawn() {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_notify) PostMessageW(g_notify, g_message, 0, 0);
}

void watch_lights(HWND notify, UINT message) {
	std::lock_guard<std::mutex> lock(g_mutex);
	g_notify = notify;
	g_message = message;
}

} // namespace flare::host
