#pragma once
#include "source.h"

// 3D の位置とカメラ。Windows にも D3D にも依存しない。
// 座標は AviUtl2 と同じ: X は右、Y は下、Z は奥が正。画面の座標は中心からのずれ(ピクセル)
namespace flare {

struct Point3 {
	double x = 0, y = 0, z = 0;
	Point3 operator+(const Point3& o) const { return { x + o.x, y + o.y, z + o.z }; }
	Point3 operator-(const Point3& o) const { return { x - o.x, y - o.y, z - o.z }; }
	Point3 operator*(double k) const { return { x * k, y * k, z * k }; }
	double dot(const Point3& o) const { return x * o.x + y * o.y + z * o.z; }
	Point3 cross(const Point3& o) const { return { y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x }; }
	double length() const;
	bool finite() const;
};

// 初期値は、カメラ制御が無いときの視点(Z = 0 の面が、画面にちょうど重なる)
struct Camera {
	Point3 pos{ 0, 0, -1024 }, right{ 1, 0, 0 }, down{ 0, 1, 0 }, forward{ 0, 0, 1 };
	double distance = 1024; // カメラから画面までの距離
	// tilt はカメラを時計回りに傾ける角度(度)。おかしな値のときは、使えるところだけを使う
	static Camera look(const Point3& pos, const Point3& target, const Point3& up, double tilt, double distance);
	double depth(const Point3& p) const { return (p - pos).dot(forward); }
	// 画面の位置。カメラより後ろなら false
	bool project(const Point3& p, float* x, float* y) const;
	// 画面の位置 (x, y) に見える、奥行き depth の点
	Point3 at(double x, double y, double depth) const { return pos + (right * (x / distance) + down * (y / distance) + forward) * depth; }
};

// オブジェクトの置き方。回転は Z・Y・X の軸の順に掛ける
struct Placement {
	Point3 pos, x{ 1, 0, 0 }, y{ 0, 1, 0 }, z{ 0, 0, 1 }; // x, y, z は、オブジェクトの軸の向きと大きさ
	Point3 center;                                          // 回転と拡大の中心(オブジェクトの座標)
	static Placement make(const Point3& pos, const Point3& degrees, const Point3& scale, const Point3& center);
	Point3 apply(const Point3& p) const { const Point3 q = p - center; return pos + x * q.x + y * q.y + z * q.z; }
	Point3 front() const { return x.cross(y) * -1; } // 絵の表の向き(長さは決まっていない)
	// 絵の中の位置(中心からのずれ)から、画面の位置への変換
	Transform2D view(const Camera& camera) const;
};

// 奥行きと向きで、光源の大きさと明るさを変える
struct DepthParams {
	float size = 0.5f;       // 1 で遠近法のとおり
	float brightness = 0.5f; // 1 で距離の2乗に反比例
	float reference = 0;     // 大きさと明るさが変わらない距離。0 ならカメラから画面までの距離
	float facing = 0;        // 0〜1。光がカメラを向いていないときの弱め方
	float spread = 120;      // 光の広がる角度(度)。この外では、いちばん弱くなる
};
// 光源を画面に置く。front は光の向き(無ければ nullptr)。カメラより後ろなら明るさを 0 にする
void place_light(LightSource* light, const Camera& camera, const Point3& at, const Point3* front, const DepthParams& params);

} // namespace flare
