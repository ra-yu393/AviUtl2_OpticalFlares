#include "load_panel.h"
#include "theme.h"
#include "widgets.h"
#include "../core/log.h"
#include "../core/version.h"
#include "../flare/presets.h"

#include <algorithm>
#include <cstdio>

namespace flare::ui {

namespace {
struct Column {
	int width, height;
	Quality quality;
	const char* label;
	const char* size;
};
constexpr Column kColumn[] = {
	{ 1920, 1080, Quality::Standard, "標準", "1920x1080" },
	{ 1920, 1080, Quality::Light, "軽い", "1920x1080" },
	{ 3840, 2160, Quality::Standard, "標準", "3840x2160" },
	{ 3840, 2160, Quality::Light, "軽い", "3840x2160" },
};
constexpr double kBudget = 40;       // 1か所にかける時間(ミリ秒)
constexpr double kFrame60 = 1000.0 / 60;

std::string adapter_name(ID3D11Device* device) {
	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIAdapter> adapter;
	DXGI_ADAPTER_DESC desc = {};
	if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&desc))) return "GPU 不明";
	return wide_to_utf8(desc.Description);
}

std::string number(double ms) {
	char buf[32];
	if (ms < 0) return "-";
	std::snprintf(buf, sizeof(buf), "%.3f", ms);
	return buf;
}
} // namespace

void LoadPanel::start(std::string title, std::vector<Row> rows) {
	title_ = std::move(title);
	error_.clear();
	rows_ = std::move(rows);
	jobs_.clear();
	next_ = 0;
	adapter_ = adapter_name(gfx_.device.Get());
	renderer_ = std::make_unique<FlareRenderer>();
	if (!renderer_->init(gfx_.device.Get()) || !meter_.init(gfx_.device.Get())) {
		renderer_.reset();
		error_ = "GPU時間を測る準備ができません。理由はログを見てください";
		FERR(L"重さを測る準備ができません");
		return;
	}
	// 大きさごとにまとめて、作業用テクスチャを作り直す回数を減らす
	for (int c = 0; c < kColumns; c++)
		for (size_t r = 0; r < rows_.size(); r++) jobs_.push_back({ r, c });
}

void LoadPanel::start_flare(const FlareDef& def, const host::FlareSettings& settings) {
	const FlareDef flare = with_knobs(def, settings.knobs);
	std::vector<Row> rows(3);
	rows[0].name = "フレア全体";
	rows[0].flare = flare;
	rows[0].finish = settings.finish;
	// 点を1つだけ描いて、画面全体にかかる処理の時間を見る
	rows[1].name = "仕上げ(ブルームなど)";
	rows[1].flare = flare;
	rows[1].flare.elements = { make_element(ElementType::Glow) };
	rows[1].flare.elements[0].size = 0.01f;
	rows[1].finish = settings.finish;
	rows[2].name = "合成だけ";
	rows[2].finish = settings.finish;
	rows[2].finish.bloom = 0;
	const bool solo = std::any_of(flare.elements.begin(), flare.elements.end(), [](const Element& e) { return e.visible && e.solo; });
	for (const Element& e : flare.elements) {
		if (!e.visible || (solo && !e.solo)) continue;
		Row row;
		row.name = e.name.empty() ? type_desc(e.type).label : e.name;
		row.flare = flare;
		row.flare.global.chroma = 0;
		row.flare.elements = { e };
		row.finish = rows[2].finish;
		row.part = true;
		rows.push_back(std::move(row));
	}
	start("編集中のフレア", std::move(rows));
}

void LoadPanel::start_presets(const FinishParams& finish) {
	std::vector<Row> rows;
	for (const auto& p : builtin_presets()) {
		Row row;
		row.name = p.name;
		if (!load_flare(p.json, &row.flare).ok) continue;
		row.finish = finish;
		rows.push_back(std::move(row));
	}
	start("同梱プリセット", std::move(rows));
}

// 1か所だけ測る。画面の描画のたびに1回呼んで、窓が固まらないようにする
void LoadPanel::step() {
	const Job job = jobs_[next_];
	const Column& c = kColumn[job.column];
	Row& row = rows_[job.row];
	D3D11_TEXTURE2D_DESC td = {};
	if (target_) target_->GetDesc(&td);
	if (!target_ || td.Width != static_cast<UINT>(c.width) || td.Height != static_cast<UINT>(c.height)) {
		td = {};
		td.Width = static_cast<UINT>(c.width);
		td.Height = static_cast<UINT>(c.height);
		td.MipLevels = td.ArraySize = 1;
		td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		td.SampleDesc.Count = 1;
		td.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		target_.Reset();
		if (FAILED(gfx_.device->CreateTexture2D(&td, nullptr, &target_))) {
			error_ = "描く先の画像を作れません";
			finish(true);
			return;
		}
	}
	// 光源は、画面の左上寄り。ゴーストが画面いっぱいに並ぶ位置
	host::FlareSettings s;
	s.light_x = -c.width * 0.2;
	s.light_y = -c.height * 0.2;
	const FrameParams frame = host::make_frame(s, c.width, c.height, c.width, c.height, 1.0f);
	FinishParams f = row.finish;
	f.output = OutputMode::OverSource;
	f.quality = c.quality;
	row.ms[job.column] = meter_.measure(gfx_.ctx.Get(), [&] { return renderer_->render(gfx_.ctx.Get(), target_.Get(), row.flare, frame, f, host::media_source(), nullptr); }, kBudget);
	if (++next_ == jobs_.size()) finish(false);
}

void LoadPanel::run() {
	if (running()) step();
}

void LoadPanel::finish(bool stopped) {
	jobs_.clear();
	next_ = 0;
	renderer_.reset();
	target_.Reset();
	meter_ = GpuMeter();
	if (stopped) return;
	FINFO(L"重さ(%ls) %ls LuminousFlare %ls 1920x1080 標準 / 軽い、3840x2160 標準 / 軽い(ミリ秒)", utf8_to_wide(title_.c_str()).c_str(), utf8_to_wide(adapter_.c_str()).c_str(), FLARE_VERSION_WSTR);
	for (const Row& r : rows_) {
		const std::string line = number(shown_ms(r, 0)) + " / " + number(shown_ms(r, 1)) + "、" + number(shown_ms(r, 2)) + " / " + number(shown_ms(r, 3)) + "  " + r.name;
		FINFO(L"重さ: %ls", utf8_to_wide(line.c_str()).c_str());
	}
}

double LoadPanel::shown_ms(const Row& row, int column) const {
	const double ms = row.ms[column];
	if (!row.part || ms < 0) return ms;
	const double base = rows_[2].ms[column]; // 「合成だけ」
	return base < 0 ? -1 : std::max(ms - base, 0.0);
}

std::string LoadPanel::text() const {
	std::string s = title_ + "\t" + adapter_ + "\tLuminousFlare " + wide_to_utf8(FLARE_VERSION_WSTR) + "\r\nGPU時間(ミリ秒)";
	for (const Column& c : kColumn) s += std::string("\t") + c.size + " " + c.label;
	s += "\r\n";
	for (const Row& r : rows_) {
		s += r.name;
		for (int c = 0; c < kColumns; c++) s += "\t" + number(shown_ms(r, c));
		s += "\r\n";
	}
	return s;
}

void LoadPanel::draw(const FlareDef& flare, const host::FlareSettings& settings) {
	const bool busy = running();
	ImGui::BeginDisabled(busy);
	if (ImGui::Button("編集中のフレアを測る")) start_flare(flare, settings);
	tooltip("全体と、要素1つずつの重さを測ります");
	same_line_if_fits(button_width("プリセットを全部測る"));
	if (ImGui::Button("プリセットを全部測る")) start_presets(settings.finish);
	tooltip("同梱プリセットの重さを順に測ります");
	ImGui::EndDisabled();
	if (busy) {
		same_line_if_fits(button_width("やめる"));
		if (ImGui::Button("やめる")) finish(true);
	} else if (!rows_.empty()) {
		same_line_if_fits(button_width("コピー"));
		if (ImGui::Button("コピー")) ImGui::SetClipboardText(text().c_str());
		tooltip("表計算に貼れる形でコピーします");
	}
	if (running()) {
		char label[64];
		std::snprintf(label, sizeof(label), "%zu / %zu", next_, jobs_.size());
		ImGui::ProgressBar(static_cast<float>(next_) / static_cast<float>(jobs_.size()), { -1, 0 }, label);
	}
	ImGui::PushStyleColor(ImGuiCol_Text, color(error_.empty() ? g_theme.text_dim : g_theme.warn));
	if (!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
	else if (rows_.empty()) ImGui::TextWrapped("1枚を描くのにかかるGPUの時間(ミリ秒)を測ります。60fpsでは、1枚に使えるのは全部で約16.7ミリ秒です。");
	else ImGui::TextWrapped("%s: GPU時間(ミリ秒)  %s", title_.c_str(), adapter_.c_str());
	ImGui::PopStyleColor();

	if (!rows_.empty() && ImGui::BeginTable("##load", kColumns + 1, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) {
		ImGui::TableSetupScrollFreeze(0, 2);
		ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch);
		const float w = ImGui::CalcTextSize("1920x1080").x;
		for (int c = 0; c < kColumns; c++) ImGui::TableSetupColumn(kColumn[c].label, ImGuiTableColumnFlags_WidthFixed, w);
		ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
		for (int c = 0; c < kColumns; c += 2) {
			ImGui::TableSetColumnIndex(c + 1);
			ImGui::TextUnformatted(kColumn[c].size);
		}
		ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
		for (int c = 0; c < kColumns; c++) {
			ImGui::TableSetColumnIndex(c + 1);
			ImGui::TextUnformatted(kColumn[c].label);
		}
		for (const Row& r : rows_) {
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(r.name.c_str());
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) tooltip(r.name.c_str());
			for (int c = 0; c < kColumns; c++) {
				ImGui::TableSetColumnIndex(c + 1);
				const double ms = shown_ms(r, c);
				const std::string s = number(ms);
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(s.c_str()).x, 0.0f));
				ImGui::TextColored(color(ms < 0 ? g_theme.text_dim : ms > kFrame60 ? g_theme.warn : g_theme.text), "%s", s.c_str());
			}
		}
		ImGui::EndTable();
	}
}

} // namespace flare::ui
