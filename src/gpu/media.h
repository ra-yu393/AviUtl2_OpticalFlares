#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "../flare/layout.h"

namespace flare {

// 画像・動画の1フレーム。data は use の中でだけ使える
struct MediaFrame {
	const void* data = nullptr;
	int width = 0, height = 0, pitch = 0;
	DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; // RGBA8 / BGRA8 / BGRX8 / RGBA16 / RGBA16F / YUY2
	int64_t index = 0;                        // 同じ番号なら同じ絵
	bool premultiplied = false;               // 色に不透明度を掛けてあるか
};

// 画像・動画の読み込み元(本体のキャッシュなど)
class MediaSource {
public:
	virtual ~MediaSource() = default;
	// time(秒)のフレームを渡す。番号が have と同じなら use を呼ばずに true を返す
	virtual bool read(const std::string& file, double time, int64_t have, const std::function<bool(const MediaFrame&)>& use) = 0;
	// ほかのオブジェクトの絵(file は layer_file の形)。次に呼ぶまで使える。今のフレームに無ければ nullptr
	virtual ID3D11Texture2D* object_texture(const std::string&) { return nullptr; }
	// object_texture の小さな写しを受け取る(編集ウィンドウのプレビュー用)。要らなければ wants_copy で false を返す
	virtual bool wants_copy(const std::string&) { return false; }
	virtual void take_copy(const std::string&, const MediaFrame&) {}
};

// 画像・動画のテクスチャ。絵が変わったときだけ送り直す
class MediaTextures {
public:
	void init(ID3D11Device* device) { device_ = device; }
	// フレアで使う画像をそろえる。読めないものは一覧に入らない
	const std::vector<MediaInfo>& prepare(ID3D11DeviceContext* ctx, const FlareDef& def, double time, MediaSource* source);
	// prepare の一覧の番号で取る
	ID3D11ShaderResourceView* view(int index) const;

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	struct Entry {
		MediaInfo info;
		int64_t index = -1;
		int width = 0, height = 0;
		DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
		ComPtr<ID3D11Texture2D> tex;
		ComPtr<ID3D11ShaderResourceView> srv;
		uint64_t used = 0;      // 最後に使った描画の番号
		uint64_t retry_at = 0;  // 読めなかったとき、次に試す時刻(ミリ秒)
		bool reported = false;
	};
	bool allocate(Entry& e, int width, int height, DXGI_FORMAT format);
	bool upload(ID3D11DeviceContext* ctx, Entry& e, const MediaFrame& frame);
	bool copy_object(ID3D11DeviceContext* ctx, Entry& e, ID3D11Texture2D* image);
	void send_copy(ID3D11DeviceContext* ctx, const Entry& e, MediaSource* source);

	ComPtr<ID3D11Device> device_;
	std::vector<Entry> entries_;
	std::vector<MediaInfo> infos_;
	std::vector<ComPtr<ID3D11ShaderResourceView>> views_;
	std::vector<uint8_t> converted_;
	uint64_t renders_ = 0;
};

} // namespace flare
