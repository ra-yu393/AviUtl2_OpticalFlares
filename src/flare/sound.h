#pragma once
#include <chrono>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// 音の大きさを調べて、動きに変える。同じ音と時刻なら、どのフレームから調べても同じ値になる
namespace flare {

enum class SoundBand : int { All = 0, Low, Mid, High, Count };

// 音のファイルを読む窓口。スレッドをまたいで呼ばれる
class SoundReader {
public:
	struct Info { int rate = 0; int64_t samples = 0; };
	virtual ~SoundReader() = default;
	virtual bool info(const std::string& file, int track, Info* out) = 0;
	// 読めた数を返す
	virtual int read(const std::string& file, int track, int64_t start, int count, float* left, float* right) = 0;
};

// ファイルの、時刻ごとの音の大きさ。まとまりごとに一度だけ調べて覚える
class Loudness {
public:
	static constexpr double kHop = 0.01;     // 調べる細かさ(秒)
	static constexpr float kSilence = -100;  // 音が無いとき(dB)

	// 読めなかった所は、retry 秒たってから読み直す(描くたびに試すと重い)
	explicit Loudness(SoundReader* reader, double retry = 1) : reader_(reader), retry_(retry) {}
	// 秒。読めなければ負
	double length(const std::string& file, int track);
	// position 秒のあたりの大きさ(dB)。いちばん大きい音の正弦波で -3
	float db(const std::string& file, int track, double position, SoundBand band);

private:
	static constexpr int kChunk = 200;       // 1つのまとまりの長さ(kHop の数)
	static constexpr size_t kMaxChunks = 4000;
	using Clock = std::chrono::steady_clock;
	struct Track { SoundReader::Info info; bool ok = false; Clock::time_point tried; };
	struct Chunk { float db[kChunk][static_cast<int>(SoundBand::Count)]; };
	using Key = std::pair<std::string, int64_t>;

	const Track& track_of(const std::string& file, int track);
	const Chunk* chunk(const std::string& file, int track, int64_t number);
	bool analyze(const std::string& file, int track, const SoundReader::Info& info, int64_t number, Chunk* out);

	bool resting(Clock::time_point tried) const { return std::chrono::duration<double>(Clock::now() - tried).count() < retry_; }

	SoundReader* reader_;
	double retry_;
	std::mutex mutex_;
	std::map<std::pair<std::string, int>, Track> tracks_;
	std::map<Key, std::unique_ptr<Chunk>> chunks_;
	std::map<Key, Clock::time_point> failed_;
	std::list<Key> order_; // 古い順
	// 続けて同じまとまりを見ることが多い
	Key last_key_;
	const Chunk* last_ = nullptr;
};

// タイムラインに置いた音声。時刻はどれもシーンの先頭からの秒
struct SoundClip {
	std::string file;
	int track = 0;
	double start = 0, end = 0;
	struct Step { double start, position, speed; }; // start から、ファイルの position 秒を speed 倍で鳴らす
	std::vector<Step> steps;
	double range_start = 0, range_end = 0;          // 鳴らす範囲(秒)。終わりが始まりより前なら、ファイルの最後まで
	bool loop = false;
};
// time に鳴っている、ファイルの中の位置(秒)。鳴っていなければ負。length はファイルの長さ
double clip_position(const SoundClip& clip, double time, double length);

struct SoundParams {
	SoundBand band = SoundBand::All;
	float low = -30, high = -6;  // dB。low で反応が始まり、high で最大
	float release = 0.15f;       // 秒。音が消えてから、反応が弱まる速さ
	double shift = 0;            // 秒。プラスで、先の音に反応する
};
constexpr float kMaxRelease = 3;
constexpr double kReleaseTail = 5; // 余韻の何倍前の音まで調べるか

// clips の中で、time に鳴っている音の大きさ(dB)
float clips_db(Loudness& loudness, const std::vector<SoundClip>& clips, double time, SoundBand band);
// time から1フレーム(frame 秒)の間の反応 0〜1
float sound_level(Loudness& loudness, const std::vector<SoundClip>& clips, const SoundParams& params, double time, double frame);
// from から to 秒までの音に合わせて、low と high を決める。音が無ければ false
bool fit_sound(Loudness& loudness, const std::vector<SoundClip>& clips, SoundBand band, double from, double to, float* low, float* high);

} // namespace flare
