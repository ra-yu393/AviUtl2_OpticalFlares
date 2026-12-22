#include "presets.h"
#include "model.h"

namespace flare {

namespace {

// 書かれていない項目は、種類ごとの初期値になる
const char* const kSources[] = {
R"JSON({"schema":1,"name":"あたたかい太陽","elements":[
{"type":"glow","name":"広い光","brightness":0.35,"size":2.2,"gradient":[[0,"#ffd2a0"],[0.5,"#ff8a3c"],[1,"#c03a10"]],"params":{"core":0.12,"falloff":0.9}},
{"type":"glow","name":"芯","brightness":5,"size":0.7,"gradient":[[0,"#ffffff"],[0.35,"#ffd9a8"],[1,"#ff9a4a"]],"params":{"core":0.05,"falloff":1.5}},
{"type":"glint","name":"細い光条","brightness":0.7,"size":0.95,"seed":7,"gradient":[[0,"#fff3e0"],[1,"#ffa050"]],"params":{"count":44,"thickness":0.012,"taper":1.2,"falloff":4.5,"length_random":0.65,"bright_random":0.6,"angle_random":0.9}},
{"type":"glint","name":"太い光条","brightness":0.9,"size":1.3,"rotation":12,"seed":3,"gradient":[[0,"#fff6ea"],[1,"#ffb56b"]],"params":{"count":6,"thickness":0.014,"taper":1.4,"falloff":5,"length_random":0.2,"bright_random":0.2,"angle_random":0}},
{"type":"ring","name":"虹の輪","brightness":0.07,"size":0.85,"chroma":0.45,"gradient":[[0,"#ffd9b0"],[1,"#ffb080"]],"params":{"thickness":0.01,"soft_in":0.05,"soft_out":0.03}},
{"type":"ring","name":"反対側の弧","brightness":0.08,"size":0.6,"position":2,"align":true,"chroma":0.3,"gradient":[[0,"#ffc890"],[1,"#7fb0ff"]],"params":{"thickness":0.02,"soft_in":0.09,"soft_out":0.03,"arc":110,"arc_feather":80}},
{"type":"glow","name":"ゴースト 橙","brightness":0.10,"size":0.16,"position":1.35,"chroma":0.3,"gradient":[[0,"#ffb060"],[1,"#ff7030"]],"params":{"core":0.9,"falloff":0.6}},
{"type":"glow","name":"ゴースト 青","brightness":0.08,"size":0.26,"position":1.7,"chroma":0.3,"gradient":[[0,"#80b8ff"],[1,"#4070ff"]],"params":{"core":0.9,"falloff":0.6}}
]})JSON",
R"JSON({"schema":1,"name":"青いアナモルフィック","elements":[
{"type":"streak","name":"主の横線","brightness":3,"size":3.6,"gradient":[[0,"#ffffff"],[0.12,"#a8d4ff"],[1,"#2a60ff"]],"params":{"thickness":0.0022,"taper":0.3,"falloff":3.2}},
{"type":"streak","name":"横線のにじみ","brightness":0.35,"size":3.2,"gradient":[[0,"#7fb8ff"],[1,"#1a3cff"]],"params":{"thickness":0.014,"taper":0.6,"falloff":4}},
{"type":"streak","name":"細い線の束","brightness":0.35,"size":2.2,"seed":11,"gradient":[[0,"#9accff"],[1,"#2a58ff"]],"params":{"count":9,"thickness":0.0012,"taper":0.4,"falloff":4,"spread":0.05,"length_random":0.6,"bright_random":0.7}},
{"type":"glow","name":"芯","brightness":4,"size":0.45,"aspect":1.8,"gradient":[[0,"#ffffff"],[0.5,"#8cc4ff"],[1,"#2a60ff"]],"params":{"core":0.06,"falloff":1.6}},
{"type":"glow","name":"もや","brightness":0.16,"size":1.8,"aspect":2.4,"gradient":[[0,"#4a8cff"],[1,"#1a30c0"]],"params":{"core":0.2,"falloff":1}},
{"type":"streak","name":"反対側の線","brightness":0.3,"size":1.2,"position":2,"move":[1,0.6],"gradient":[[0,"#80c0ff"],[1,"#2040ff"]],"params":{"thickness":0.004,"taper":0.5,"falloff":4}},
{"type":"glow","name":"ゴースト","brightness":0.10,"size":0.22,"aspect":0.5,"position":1.5,"move":[1,0.6],"gradient":[[0,"#60a8ff"],[1,"#3050ff"]],"params":{"core":0.9,"falloff":0.6}}
]})JSON",
R"JSON({"schema":1,"name":"星のきらめき","elements":[
{"type":"glint","name":"十字","brightness":2.6,"size":1.1,"gradient":[[0,"#ffffff"],[1,"#cfe0ff"]],"params":{"count":4,"thickness":0.012,"taper":1.6,"falloff":5,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glint","name":"斜めの光条","brightness":1.2,"size":0.45,"rotation":45,"gradient":[[0,"#ffffff"],[1,"#c0d4ff"]],"params":{"count":4,"thickness":0.018,"taper":1.6,"falloff":4,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glow","name":"芯","brightness":4,"size":0.35,"gradient":[[0,"#ffffff"],[1,"#a8c4ff"]],"params":{"core":0.07,"falloff":1.7}}
]})JSON",
R"JSON({"schema":1,"name":"夕焼けの輪","elements":[
{"type":"glow","name":"もや","brightness":0.5,"size":2.6,"gradient":[[0,"#ffb088"],[0.4,"#ff5a50"],[1,"#6a1a80"]],"params":{"core":0.18,"falloff":1}},
{"type":"glow","name":"芯","brightness":5,"size":0.5,"gradient":[[0,"#fffaf0"],[1,"#ff9060"]],"params":{"core":0.07,"falloff":1.6}},
{"type":"ring","name":"大きな輪","brightness":0.35,"size":0.9,"chroma":0.25,"gradient":[[0,"#ff6a50"],[0.5,"#ffb070"],[1,"#c060ff"]],"params":{"thickness":0.015,"soft_in":0.12,"soft_out":0.04}},
{"type":"ring","name":"小さな輪","brightness":0.2,"size":0.42,"gradient":[[0,"#ffd0a0"],[1,"#ff7060"]],"params":{"thickness":0.01,"soft_in":0.03,"soft_out":0.03}},
{"type":"glint","name":"光条","brightness":0.6,"size":1.2,"rotation":15,"seed":21,"gradient":[[0,"#ffe8d0"],[1,"#ff8060"]],"params":{"count":18,"thickness":0.02,"taper":1.4,"falloff":4.5,"length_random":0.5,"bright_random":0.5,"angle_random":0.6}}
]})JSON",
R"JSON({"schema":1,"name":"やわらかい光","elements":[
{"type":"glow","name":"光","brightness":2.4,"size":1.1,"gradient":[[0,"#ffffff"],[0.6,"#fff0d8"],[1,"#ffd8a8"]],"params":{"core":0.09,"falloff":1.3}},
{"type":"glow","name":"広がり","brightness":0.12,"size":2.8,"gradient":[[0,"#fff4e4"],[1,"#ffd0a0"]],"params":{"core":0.2,"falloff":0.9}}
]})JSON",
};

std::vector<BuiltinPreset> make() {
	std::vector<BuiltinPreset> list;
	for (const char* src : kSources) {
		FlareDef def;
		if (load_flare(src, &def).ok) list.push_back({ def.name, save_flare(def) });
	}
	return list;
}

} // namespace

const std::vector<BuiltinPreset>& builtin_presets() {
	static const std::vector<BuiltinPreset> list = make();
	return list;
}

} // namespace flare
