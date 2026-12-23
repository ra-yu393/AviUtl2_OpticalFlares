#pragma once
#include <memory>
#include <string>
#include <vector>

#include "graphics.h"
#include "../gpu/gpu_meter.h"

namespace flare::ui {

// 「重さ」のタブ。フレアを描くのにかかるGPU時間を、解像度と品質を変えて測って表にする
class LoadPanel {
public:
	void init(const Graphics& gfx) { gfx_ = gfx; }
	void release() { *this = LoadPanel(); }
	// flare と settings は編集中のもの
	void draw(const FlareDef& flare, const host::FlareSettings& settings);
	// 測っている途中なら、1か所ずつ進める。画面の描画のたびに呼ぶ
	void run();
	bool running() const { return next_ < jobs_.size(); }

private:
	static constexpr int kColumns = 4; // 1920x1080 標準・軽い、3840x2160 標準・軽い
	struct Row {
		std::string name;
		FlareDef flare;
		FinishParams finish;
		bool part = false;      // 要素1つだけの行。何も無いときの時間を引いて出す
		double ms[kColumns] = { -1, -1, -1, -1 };
	};
	struct Job { size_t row; int column; };
	void start(std::string title, std::vector<Row> rows);
	void start_flare(const FlareDef& flare, const host::FlareSettings& settings);
	void start_presets(const FinishParams& finish);
	void step();
	void finish(bool stopped);
	double shown_ms(const Row& row, int column) const;
	std::string text() const; // 表計算に貼れる形(タブ区切り)

	Graphics gfx_;
	std::unique_ptr<FlareRenderer> renderer_; // 4K の作業用テクスチャは大きいので、測る間だけ持つ
	GpuMeter meter_;
	ComPtr<ID3D11Texture2D> target_;
	std::string title_, adapter_, error_;
	std::vector<Row> rows_;
	std::vector<Job> jobs_;
	size_t next_ = 0;
};

} // namespace flare::ui
