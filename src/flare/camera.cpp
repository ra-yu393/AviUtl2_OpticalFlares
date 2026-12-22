#include "camera.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

constexpr double kRadian = 3.14159265358979323846 / 180;

bool normalize(Point3* v) {
	const double n = v->length();
	if (!std::isfinite(n) || n < 1e-9) return false;
	*v = *v * (1 / n);
	return true;
}

float smooth(double t) {
	t = std::clamp(t, 0.0, 1.0);
	return static_cast<float>(t * t * (3 - 2 * t));
}

} // namespace

double Point3::length() const { return std::sqrt(dot(*this)); }
bool Point3::finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }

Camera Camera::look(const Point3& pos, const Point3& target, const Point3& up, double tilt, double distance) {
	Camera c;
	if (std::isfinite(distance) && distance > 1e-3) c.distance = distance;
	if (!pos.finite()) return c;
	c.pos = pos;
	Point3 f = target - pos;
	if (normalize(&f)) c.forward = f;
	Point3 r = (up * -1).cross(c.forward);
	if (!normalize(&r)) {
		// 上方向が無いか、視線と重なっている
		r = Point3{ 0, 1, 0 }.cross(c.forward);
		if (!normalize(&r)) r = { 1, 0, 0 };
	}
	const Point3 d = c.forward.cross(r);
	const double a = std::isfinite(tilt) ? tilt * kRadian : 0, cs = std::cos(a), sn = std::sin(a);
	c.right = r * cs + d * sn;
	c.down = d * cs - r * sn;
	return c;
}

bool Camera::project(const Point3& p, float* x, float* y) const {
	const Point3 v = p - pos;
	const double z = v.dot(forward);
	if (!(z > distance * 1e-4)) return false;
	*x = static_cast<float>(v.dot(right) * distance / z);
	*y = static_cast<float>(v.dot(down) * distance / z);
	return std::isfinite(*x) && std::isfinite(*y);
}

Placement Placement::make(const Point3& pos, const Point3& degrees, const Point3& scale, const Point3& center) {
	const double cx = std::cos(degrees.x * kRadian), sx = std::sin(degrees.x * kRadian);
	const double cy = std::cos(degrees.y * kRadian), sy = std::sin(degrees.y * kRadian);
	const double cz = std::cos(degrees.z * kRadian), sz = std::sin(degrees.z * kRadian);
	const auto turn = [&](Point3 v) {
		v = { v.x * cz - v.y * sz, v.x * sz + v.y * cz, v.z };
		v = { v.x * cy + v.z * sy, v.y, v.z * cy - v.x * sy };
		return Point3{ v.x, v.y * cx - v.z * sx, v.y * sx + v.z * cx };
	};
	Placement p;
	p.pos = pos;
	p.center = center;
	p.x = turn({ scale.x, 0, 0 });
	p.y = turn({ 0, scale.y, 0 });
	p.z = turn({ 0, 0, scale.z });
	return p;
}

Transform2D Placement::view(const Camera& c) const {
	// 絵の (u, v) は origin + x * u + y * v にある。画面では (右の成分, 下の成分) / 奥行き * 距離
	const Point3 origin = apply({ 0, 0, 0 }) - c.pos;
	Transform2D t;
	const Point3* columns[3] = { &x, &y, &origin };
	for (int i = 0; i < 3; i++) {
		t.m[i] = columns[i]->dot(c.right);
		t.m[3 + i] = columns[i]->dot(c.down);
		t.m[6 + i] = columns[i]->dot(c.forward) / c.distance;
	}
	return t;
}

void place_light(LightSource* light, const Camera& camera, const Point3& at, const Point3* front, const DepthParams& p) {
	if (!camera.project(at, &light->x, &light->y)) {
		light->x = light->y = 0;
		light->brightness = 0;
		return;
	}
	const double depth = camera.depth(at), reference = p.reference > 0 ? p.reference : camera.distance;
	// カメラのすぐ前では大きくなりすぎるので、比を抑えて、だんだん消す
	const double near_ratio = std::min(reference / depth, 32.0);
	light->scale *= static_cast<float>(std::pow(near_ratio, std::clamp(p.size, 0.0f, 1.0f)));
	light->brightness *= static_cast<float>(std::min(std::pow(near_ratio, 2.0 * std::clamp(p.brightness, 0.0f, 1.0f)), 32.0));
	light->brightness *= smooth((depth / camera.distance - 0.02) / 0.08);
	if (front && p.facing > 0) {
		Point3 n = *front, to_camera = camera.pos - at;
		if (normalize(&n) && normalize(&to_camera)) {
			const double angle = std::acos(std::clamp(n.dot(to_camera), -1.0, 1.0)) / kRadian, half = std::clamp(p.spread * 0.5f, 0.1f, 180.0f);
			light->brightness *= 1 - std::min(p.facing, 1.0f) * smooth((angle / half - 0.5) / 0.5); // 半分の角度までは弱めない
		}
	}
}

} // namespace flare
