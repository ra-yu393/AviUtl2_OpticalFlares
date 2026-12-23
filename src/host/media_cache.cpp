// 本体から借りるもの: 画像・動画のキャッシュ(CACHE_HANDLE)と、色の設定(CONFIG_HANDLE)
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <filter2.h>
#include <cache2.h>
#include <config2.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <string>

#include "host.h"
#include "../core/log.h"
#include "../core/names.h"

namespace flare::host {

namespace {

CACHE_HANDLE* g_handle = nullptr;
CONFIG_HANDLE* g_config = nullptr;

class CacheSource : public MediaSource {
public:
	bool read(const std::string& file, double time, int64_t have, const std::function<bool(const MediaFrame&)>& use) override {
		if (file_layer(file) > 0) return read_object(file, have, use);
		if (!g_handle) return false;
		const std::wstring path = utf8_to_wide(file.c_str());
		const VIDEO_INFO info = video_info(path);
		if (info.frame_num > 1 && info.rate > 0 && info.scale > 0) {
			// 動画は最後まで行ったら先頭に戻る
			const double length = static_cast<double>(info.frame_num) * info.scale / info.rate;
			double t = std::isfinite(time) ? std::fmod(time, length) : 0.0;
			if (t < 0) t += length;
			const int frame = std::clamp(static_cast<int>(std::floor(t * info.rate / info.scale + 1e-6)), 0, info.frame_num - 1);
			if (frame == have) return true;
			return pass(g_handle->get_video_file_cache(path.c_str(), 0, frame), frame, use);
		}
		if (have == 0) return true;
		if (pass(g_handle->get_image_file_cache(path.c_str()), 0, use)) return true;
		return info.frame_num == 1 && pass(g_handle->get_video_file_cache(path.c_str(), 0, 0), 0, use);
	}

	// 編集ウィンドウで使う、ほかのオブジェクトの絵の写し
	void remember(const std::string& file, const MediaFrame& frame) {
		std::lock_guard<std::mutex> lock(mutex_);
		if (objects_.size() > 16) objects_.clear();
		Stored& s = objects_[file];
		s.frame = frame;
		s.frame.index = ++stored_;
		const auto* from = static_cast<const uint8_t*>(frame.data);
		s.data.assign(from, from + static_cast<size_t>(frame.pitch) * static_cast<size_t>(frame.height));
	}

private:
	struct Stored { MediaFrame frame; std::vector<uint8_t> data; };
	bool read_object(const std::string& file, int64_t have, const std::function<bool(const MediaFrame&)>& use) {
		std::lock_guard<std::mutex> lock(mutex_);
		const auto it = objects_.find(file);
		if (it == objects_.end()) return false;
		if (it->second.frame.index == have) return true;
		MediaFrame frame = it->second.frame;
		frame.data = it->second.data.data();
		return use(frame);
	}

	static bool pass(const CACHE_FILE_IMAGE& image, int64_t index, const std::function<bool(const MediaFrame&)>& use) {
		if (!image) return false;
		// INPUT_PIXEL_FORMAT の値は DXGI_FORMAT と同じ(filter2.h)
		return use({ image.buffer, image.width, image.height, image.pitch, static_cast<DXGI_FORMAT>(image.format), index });
	}

	// 動画の情報。動画でなければ frame_num が 0
	VIDEO_INFO video_info(const std::wstring& path) {
		std::lock_guard<std::mutex> lock(mutex_);
		const auto it = videos_.find(path);
		if (it != videos_.end()) return it->second;
		VIDEO_INFO info = {};
		if (!g_handle->get_video_file_info(path.c_str(), &info, sizeof(info))) return VIDEO_INFO{};
		if (videos_.size() > 256) videos_.clear();
		videos_[path] = info;
		return info;
	}

	std::mutex mutex_;
	std::map<std::wstring, VIDEO_INFO> videos_;
	std::map<std::string, Stored> objects_;
	int64_t stored_ = 0;
};
CacheSource g_source;

class CacheSound : public SoundReader {
public:
	bool info(const std::string& file, int track, Info* out) override {
		AUDIO_INFO a = {};
		if (!g_handle || !g_handle->get_audio_file_info || !g_handle->get_audio_file_info(utf8_to_wide(file.c_str()).c_str(), &a, sizeof(a))) return false;
		if (track < 0 || track >= std::max(a.track_num, 1)) return false;
		*out = { a.rate, a.sample_num };
		return true;
	}
	int read(const std::string& file, int track, int64_t start, int count, float* left, float* right) override {
		return g_handle && g_handle->get_audio_file_data ? g_handle->get_audio_file_data(utf8_to_wide(file.c_str()).c_str(), track, start, count, left, right) : 0;
	}
};
CacheSound g_sound;

} // namespace

void set_cache_handle(CACHE_HANDLE* handle) { g_handle = handle; }
MediaSource* media_source() { return &g_source; }
SoundReader* sound_reader() { return &g_sound; }
void remember_object_picture(const std::string& file, const MediaFrame& frame) {
	g_source.remember(file, frame);
	notify_drawn();
}

bool load_picture(const std::wstring& file, Picture* out) {
	if (!g_handle) return false;
	return g_source.read(wide_to_utf8(file.c_str()), 0, -1, [&](const MediaFrame& f) {
		const bool bgr = f.format == DXGI_FORMAT_B8G8R8A8_UNORM || f.format == DXGI_FORMAT_B8G8R8X8_UNORM;
		if (!bgr && f.format != DXGI_FORMAT_R8G8B8A8_UNORM) {
			FWARN(L"背景に使えない形式の画像です(形式%d): %ls", static_cast<int>(f.format), file.c_str());
			return false;
		}
		out->width = f.width;
		out->height = f.height;
		out->rgba.resize(static_cast<size_t>(f.width) * static_cast<size_t>(f.height) * 4);
		for (int y = 0; y < f.height; y++) {
			const uint8_t* src = static_cast<const uint8_t*>(f.data) + static_cast<ptrdiff_t>(f.pitch) * y;
			uint8_t* dst = &out->rgba[static_cast<size_t>(y) * static_cast<size_t>(f.width) * 4];
			for (int x = 0; x < f.width; x++, src += 4, dst += 4) {
				dst[0] = src[bgr ? 2 : 0];
				dst[1] = src[1];
				dst[2] = src[bgr ? 0 : 2];
				dst[3] = 255;
			}
		}
		return true;
	});
}

void set_config_handle(CONFIG_HANDLE* handle) { g_config = handle; }

std::string data_folder() {
	std::wstring base = g_config && g_config->app_data_path ? g_config->app_data_path : L"";
	if (base.empty()) {
		// 取れないときは、このプラグインのあるフォルダー
		HMODULE self = nullptr;
		wchar_t path[1024] = L"";
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&data_folder), &self);
		GetModuleFileNameW(self, path, 1024);
		base = path;
		base.resize(std::min(base.find_last_of(L"\\/"), base.size()));
	}
	while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
	return wide_to_utf8((base + L"\\" FLARE_PLUGIN_NAME).c_str());
}

namespace {
// シェルの関数は "/" の区切りを受け付けない
std::wstring shell_path(const std::string& path) {
	std::wstring w = utf8_to_wide(path.c_str());
	std::replace(w.begin(), w.end(), L'/', L'\\');
	return w;
}
} // namespace

bool move_to_trash(const std::string& path) {
	std::wstring from = shell_path(path);
	from.push_back(L'\0'); // 一覧の終わりの印
	SHFILEOPSTRUCTW op = {};
	op.wFunc = FO_DELETE;
	op.pFrom = from.c_str();
	op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
	return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

void open_folder(const std::string& path) {
	ShellExecuteW(nullptr, L"open", shell_path(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

COLORREF config_color(const char* key, COLORREF fallback) {
	const int code = g_config && g_config->get_color_code ? g_config->get_color_code(g_config, key) : 0;
	return code ? RGB((code >> 16) & 255, (code >> 8) & 255, code & 255) : fallback; // 0 は「取れない」と区別できない
}

} // namespace flare::host
