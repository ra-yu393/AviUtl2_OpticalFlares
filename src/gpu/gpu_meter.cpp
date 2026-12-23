#include "gpu_meter.h"

#include <algorithm>
#include <chrono>
#include <vector>

namespace flare {

namespace {
using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

// 結果が出るまで待つ。GPUが止まったときのために時間を切る
bool wait_for(ID3D11DeviceContext* ctx, ID3D11Query* query, void* data, UINT size) {
	const auto from = Clock::now();
	for (;;) {
		const HRESULT hr = ctx->GetData(query, data, size, 0);
		if (hr == S_OK) return true;
		if (FAILED(hr) || ms_since(from) > 5000) return false;
		Sleep(0);
	}
}
} // namespace

bool GpuMeter::init(ID3D11Device* device) {
	D3D11_QUERY_DESC qd = {};
	qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
	if (!device || FAILED(device->CreateQuery(&qd, &disjoint_))) return false;
	qd.Query = D3D11_QUERY_TIMESTAMP;
	return SUCCEEDED(device->CreateQuery(&qd, &start_)) && SUCCEEDED(device->CreateQuery(&qd, &stop_));
}

double GpuMeter::measure(ID3D11DeviceContext* ctx, const std::function<bool()>& draw, double budget_ms) {
	if (!ctx || !disjoint_ || !start_ || !stop_) return -1;
	constexpr size_t kLeast = 3, kMost = 200;
	std::vector<double> samples;
	const auto from = Clock::now();
	for (size_t i = 0; i < kMost && (i < kLeast || ms_since(from) < budget_ms); i++) {
		ctx->Begin(disjoint_.Get());
		ctx->End(start_.Get());
		const bool ok = draw();
		ctx->End(stop_.Get());
		ctx->End(disjoint_.Get());
		if (!ok) return -1;
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
		UINT64 t0 = 0, t1 = 0;
		if (!wait_for(ctx, disjoint_.Get(), &dj, sizeof(dj)) || !wait_for(ctx, start_.Get(), &t0, sizeof(t0)) || !wait_for(ctx, stop_.Get(), &t1, sizeof(t1))) return -1;
		// 途中でGPUの動作周波数が変わった回は使わない
		if (!dj.Disjoint && dj.Frequency > 0 && t1 >= t0) samples.push_back(static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(dj.Frequency));
	}
	if (samples.empty()) return -1;
	// 前半は、休んでいたGPUが本来の速さになるまでの分が混ざるので使わない
	const auto first = samples.begin() + static_cast<std::ptrdiff_t>(samples.size() / 2);
	const auto middle = first + (samples.end() - first) / 2;
	std::nth_element(first, middle, samples.end());
	return *middle;
}

} // namespace flare
