#pragma once
#include <string>
#include <vector>

namespace flare {

// 同梱のサンプル。すべてこのプロジェクトで作った値(他の製品のプリセットは使わない)
struct BuiltinPreset {
	std::string name;
	std::string json; // 1行の JSON
};
// 先頭が既定のフレア
const std::vector<BuiltinPreset>& builtin_presets();

} // namespace flare
