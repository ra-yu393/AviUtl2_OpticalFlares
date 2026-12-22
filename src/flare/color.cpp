#include "color.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

using Vec3d = std::array<double, 3>;
using Mat3d = std::array<Vec3d, 3>;

struct Primaries { double rx, ry, gx, gy, bx, by, wx, wy; };
constexpr Primaries kSrgb = { 0.640, 0.330, 0.300, 0.600, 0.150, 0.060, 0.3127, 0.3290 };
constexpr Primaries kP3 = { 0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.3127, 0.3290 };
constexpr Primaries k2020 = { 0.708, 0.292, 0.170, 0.797, 0.131, 0.046, 0.3127, 0.3290 };
constexpr Primaries kAp1 = { 0.713, 0.293, 0.165, 0.830, 0.128, 0.044, 0.32168, 0.33767 };

Mat3d mul(const Mat3d& a, const Mat3d& b) {
	Mat3d r{};
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			for (int k = 0; k < 3; k++) r[i][j] += a[i][k] * b[k][j];
	return r;
}
Vec3d mul(const Mat3d& a, const Vec3d& v) {
	Vec3d r{};
	for (int i = 0; i < 3; i++) r[i] = a[i][0] * v[0] + a[i][1] * v[1] + a[i][2] * v[2];
	return r;
}
Mat3d inverse(const Mat3d& m) {
	const double a = m[1][1] * m[2][2] - m[1][2] * m[2][1];
	const double b = m[1][2] * m[2][0] - m[1][0] * m[2][2];
	const double c = m[1][0] * m[2][1] - m[1][1] * m[2][0];
	const double d = 1.0 / (m[0][0] * a + m[0][1] * b + m[0][2] * c);
	Mat3d r;
	r[0] = { a * d, (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * d, (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * d };
	r[1] = { b * d, (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * d, (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * d };
	r[2] = { c * d, (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * d, (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * d };
	return r;
}
Vec3d xyz(double x, double y) { return { x / y, 1.0, (1.0 - x - y) / y }; }

Mat3d rgb_to_xyz(const Primaries& p) {
	const Vec3d r = xyz(p.rx, p.ry), g = xyz(p.gx, p.gy), b = xyz(p.bx, p.by);
	Mat3d m = { Vec3d{ r[0], g[0], b[0] }, Vec3d{ r[1], g[1], b[1] }, Vec3d{ r[2], g[2], b[2] } };
	const Vec3d s = mul(inverse(m), xyz(p.wx, p.wy));
	for (auto& row : m)
		for (int j = 0; j < 3; j++) row[j] *= s[j];
	return m;
}

// 白色点が違うときは Bradford で合わせる(白は白のまま)
Mat3d convert(const Primaries& from, const Primaries& to) {
	Mat3d m = rgb_to_xyz(from);
	if (from.wx != to.wx || from.wy != to.wy) {
		const Mat3d brad = { Vec3d{ 0.8951, 0.2664, -0.1614 }, Vec3d{ -0.7502, 1.7135, 0.0367 }, Vec3d{ 0.0389, -0.0685, 1.0296 } };
		const Vec3d a = mul(brad, xyz(from.wx, from.wy)), b = mul(brad, xyz(to.wx, to.wy));
		const Mat3d scale = { Vec3d{ b[0] / a[0], 0, 0 }, Vec3d{ 0, b[1] / a[1], 0 }, Vec3d{ 0, 0, b[2] / a[2] } };
		m = mul(mul(inverse(brad), mul(scale, brad)), m);
	}
	return mul(inverse(rgb_to_xyz(to)), m);
}

Mat3 to_float(const Mat3d& m) {
	Mat3 r{};
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++) r[i][j] = static_cast<float>(m[i][j]);
	return r;
}

} // namespace

float srgb_to_linear(float v) {
	v = std::max(v, 0.0f);
	return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}
float linear_to_srgb(float v) {
	v = std::max(v, 0.0f);
	return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}
Vec3 mul(const Mat3& m, const Vec3& v) {
	Vec3 r{};
	for (int i = 0; i < 3; i++) r[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
	return r;
}

ColorSetup make_color_setup(InputSpace input, WorkSpace work) {
	const Primaries& in = input == InputSpace::DisplayP3 ? kP3 : input == InputSpace::Rec2020 ? k2020 : kSrgb;
	const Primaries& wk = work == WorkSpace::Rec2020 ? k2020 : work == WorkSpace::ACEScg ? kAp1 : in;
	ColorSetup c;
	c.srgb_curve = input == InputSpace::sRGB || input == InputSpace::DisplayP3;
	c.gamma = 2.4f;
	c.to_work = to_float(convert(in, wk));
	c.from_work = to_float(convert(wk, in));
	c.srgb_to_work = to_float(convert(kSrgb, wk));
	const Mat3d m = rgb_to_xyz(wk);
	c.luma = { static_cast<float>(m[1][0]), static_cast<float>(m[1][1]), static_cast<float>(m[1][2]) };
	return c;
}

} // namespace flare
