// 画像・動画の要素を、本体のキャッシュ(CACHE_HANDLE)から読む
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <filter2.h>
#include <cache2.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <string>

#include "host.h"
#include "../core/log.h"

namespace flare::host {

namespace {

CACHE_HANDLE* g_handle = nullptr;

class CacheSource : public MediaSource {
public:
	bool read(const std::string& file, double time, int64_t have, const std::function<bool(const MediaFrame&)>& use) override {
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

private:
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
};
CacheSource g_source;

} // namespace

void set_cache_handle(CACHE_HANDLE* handle) { g_handle = handle; }
MediaSource* media_source() { return g_handle ? &g_source : nullptr; }

} // namespace flare::host
