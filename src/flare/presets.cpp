#include "presets.h"
#include "model.h"

namespace flare {

namespace {

// 書かれていない項目は、種類ごとの初期値になる
const char* const kSources[] = {
R"JSON({"schema":1,"name":"あたたかい太陽","global":{"chroma":0.15},"elements":[
{"type":"glow","name":"広い光","brightness":0.3,"size":2.4,"gradient":[[0,"#ffd2a0"],[0.5,"#ff8a3c"],[1,"#c03a10"]],"params":{"core":0.1,"falloff":0.9}},
{"type":"shimmer","name":"もやの筋","brightness":0.55,"size":1.5,"seed":4,"gradient":[[0,"#ffe6c4"],[1,"#ff8a40"]],"params":{"core":0.12,"falloff":0.95,"density":40,"contrast":0.55,"detail":0.7,"length_random":0.4}},
{"type":"glow","name":"芯","brightness":5,"size":0.7,"gradient":[[0,"#ffffff"],[0.35,"#ffd9a8"],[1,"#ff9a4a"]],"params":{"core":0.05,"falloff":1.5}},
{"type":"spike_ball","name":"細い光条","brightness":0.35,"size":0.8,"seed":7,"gradient":[[0,"#fff3e0"],[1,"#ffa050"]],"params":{"count":170,"thickness":0.006,"taper":1.3,"falloff":3.6,"length_random":0.75,"bright_random":0.8}},
{"type":"glint","name":"太い光条","brightness":0.9,"size":1.4,"rotation":12,"seed":3,"gradient":[[0,"#fff6ea"],[1,"#ffb56b"]],"params":{"count":6,"thickness":0.012,"taper":1.4,"falloff":5,"length_random":0.2,"bright_random":0.2,"angle_random":0}},
{"type":"hoop","name":"虹の輪","brightness":0.05,"size":0.8,"spectrum":0.9,"seed":2,"gradient":[[0,"#ffe0c0"]],"params":{"width_in":0.12,"width_out":0.3,"density":420,"contrast":0.6,"length_random":0.6}},
{"type":"multi_iris","name":"ゴースト","brightness":0.07,"size":0.24,"position":1.35,"chroma":0.25,"seed":12,"gradient":[[0,"#ffb070"],[1,"#ff8a50"]],"params":{"sides":7,"roundness":0.35,"count":13,"range":2.1,"size_random":0.8,"bright_random":0.75,"hue_random":0.65,"softness":0.07,"fill":0.7,"edge":0.4,"outline":0.4}},
{"type":"caustic","name":"反対側の火線","brightness":0.12,"size":0.5,"position":2.05,"align":true,"chroma":0.3,"gradient":[[0,"#ffcf9a"],[1,"#8fb8ff"]],"params":{"curve":0.5,"focus":0.6,"sharpness":0.75,"spread":0.18,"detail":0.2}},
{"type":"orbs","name":"レンズの玉","brightness":0.05,"size":2.4,"seed":9,"gradient":[[0,"#ffd0a0"]],"params":{"count":70,"orb_size":0.07,"reach":0.35}}
]})JSON",
R"JSON({"schema":1,"name":"青いアナモルフィック","global":{"chroma":0.1},"elements":[
{"type":"streak","name":"主の横線","brightness":3,"size":3.8,"gradient":[[0,"#ffffff"],[0.12,"#a8d4ff"],[1,"#2a60ff"]],"params":{"thickness":0.0022,"taper":0.3,"falloff":3.2}},
{"type":"streak","name":"横線のにじみ","brightness":0.35,"size":3.4,"gradient":[[0,"#7fb8ff"],[1,"#1a3cff"]],"params":{"thickness":0.014,"taper":0.6,"falloff":4}},
{"type":"streak","name":"細い線の束","brightness":0.3,"size":2.4,"seed":11,"gradient":[[0,"#9accff"],[1,"#2a58ff"]],"params":{"count":11,"thickness":0.0010,"taper":0.4,"falloff":4,"spread":0.06,"length_random":0.6,"bright_random":0.7}},
{"type":"glow","name":"芯","brightness":4,"size":0.45,"aspect":1.8,"gradient":[[0,"#ffffff"],[0.5,"#8cc4ff"],[1,"#2a60ff"]],"params":{"core":0.06,"falloff":1.6}},
{"type":"shimmer","name":"もや","brightness":0.3,"size":1.4,"aspect":2.2,"gradient":[[0,"#5a98ff"],[1,"#1a30c0"]],"params":{"core":0.16,"falloff":1,"density":30,"contrast":0.4,"detail":0.6,"length_random":0.3}},
{"type":"streak","name":"反対側の線","brightness":0.35,"size":1.3,"position":2,"move":[1,0.5],"gradient":[[0,"#80c0ff"],[1,"#2040ff"]],"params":{"thickness":0.003,"taper":0.5,"falloff":4}},
{"type":"multi_iris","name":"縦長のゴースト","brightness":0.08,"size":0.3,"aspect":0.45,"position":1.3,"move":[1,0.5],"seed":5,"gradient":[[0,"#5a9cff"],[1,"#3a5cff"]],"params":{"roundness":1,"count":9,"range":2.2,"size_random":0.75,"bright_random":0.7,"hue_random":0.15,"softness":0.1,"fill":0.6,"edge":0.6,"outline":0.5,"outline_width":0.04}},
{"type":"lens_texture","name":"レンズの汚れ","brightness":0.10,"seed":3,"gradient":[[0,"#80b4ff"]],"params":{"dust":1,"scratch":0.5,"smudge":0.5,"reach":0.35}}
]})JSON",
R"JSON({"schema":1,"name":"映画のアナモルフィック","global":{"chroma":0.2,"contrast":1.1},"elements":[
{"type":"glow","name":"広い光","brightness":0.22,"size":2.6,"aspect":1.5,"gradient":[[0,"#bfe8ff"],[0.4,"#3aa0d0"],[1,"#0a2a50"]],"params":{"core":0.09,"falloff":0.95}},
{"type":"glow","name":"芯","brightness":6,"size":0.5,"gradient":[[0,"#ffffff"],[0.5,"#c8f0ff"],[1,"#40b0ff"]],"params":{"core":0.06,"falloff":1.6}},
{"type":"streak","name":"横線","brightness":2.2,"size":4,"gradient":[[0,"#ffffff"],[0.1,"#a0e4ff"],[1,"#1070ff"]],"params":{"thickness":0.0018,"taper":0.25,"falloff":2.6}},
{"type":"streak","name":"横線の広がり","brightness":0.22,"size":3.6,"gradient":[[0,"#70d0ff"],[1,"#1040c0"]],"params":{"thickness":0.022,"taper":0.8,"falloff":3.4}},
{"type":"spike_ball","name":"光条","brightness":0.22,"size":0.6,"seed":31,"gradient":[[0,"#e8f8ff"],[1,"#60b8ff"]],"params":{"count":120,"thickness":0.007,"falloff":3.2,"length_random":0.8,"bright_random":0.8}},
{"type":"hoop","name":"楕円の輪","brightness":0.10,"size":0.95,"aspect":0.7,"position":0.35,"spectrum":0.5,"arc":150,"arc_feather":120,"align":true,"gradient":[[0,"#a0dcff"]],"params":{"width_in":0.05,"width_out":0.22,"density":520,"contrast":0.7,"length_random":0.8}},
{"type":"multi_iris","name":"暖色のゴースト","brightness":0.07,"size":0.34,"aspect":0.55,"position":1.45,"move":[1,0.7],"chroma":0.2,"seed":23,"gradient":[[0,"#ffb060"],[1,"#ff6a30"]],"params":{"roundness":1,"count":7,"range":1.8,"size_random":0.8,"bright_random":0.7,"hue_random":0.25,"softness":0.06,"fill":0.45,"edge":0.8,"outline":0.8,"outline_width":0.03}},
{"type":"iris","name":"大きなゴースト","brightness":0.06,"size":0.75,"aspect":0.55,"position":2.2,"move":[1,0.7],"chroma":0.35,"gradient":[[0,"#40a0c0"],[1,"#80e0ff"]],"params":{"roundness":1,"softness":0.05,"fill":0.25,"edge":0.9,"outline":0.7,"outline_width":0.02,"texture":0.3}},
{"type":"lens_texture","name":"レンズの汚れ","brightness":0.10,"seed":8,"gradient":[[0,"#a8dcff"]],"params":{"dust":1.2,"scratch":0.6,"smudge":0.5,"reach":0.4}}
]})JSON",
R"JSON({"schema":1,"name":"オールドレンズ","global":{"chroma":0.25,"saturation":0.9},"elements":[
{"type":"glow","name":"かぶり","brightness":0.35,"size":3.2,"gradient":[[0,"#ffe2b8"],[0.5,"#d08858"],[1,"#603030"]],"params":{"core":0.14,"falloff":0.75}},
{"type":"glow","name":"芯","brightness":4,"size":0.6,"gradient":[[0,"#fffdf6"],[1,"#ffc080"]],"params":{"core":0.08,"falloff":1.5}},
{"type":"shimmer","name":"筋","brightness":0.6,"size":1.1,"seed":15,"gradient":[[0,"#fff0d8"],[1,"#ffa860"]],"params":{"core":0.14,"falloff":1.1,"density":18,"contrast":0.7,"detail":0.6,"length_random":0.6}},
{"type":"ring","name":"虹の弧","brightness":0.09,"size":1.35,"spectrum":1,"arc":130,"arc_feather":110,"align":true,"params":{"thickness":0.02,"soft_in":0.05,"soft_out":0.05}},
{"type":"multi_iris","name":"六角のゴースト","brightness":0.10,"size":0.3,"position":1.3,"rotation":15,"chroma":0.3,"seed":42,"gradient":[[0,"#ffcf90"],[1,"#ffb060"]],"params":{"sides":6,"roundness":0.12,"count":12,"range":2.4,"size_random":0.8,"bright_random":0.7,"hue_random":0.8,"softness":0.05,"fill":0.7,"edge":0.35,"outline":0.35,"texture":0.35}},
{"type":"iris","name":"緑のゴースト","brightness":0.10,"size":0.42,"position":1.75,"rotation":15,"chroma":0.3,"gradient":[[0,"#80d0a0"],[1,"#a0ffc0"]],"params":{"sides":6,"roundness":0.12,"softness":0.04,"fill":0.6,"edge":0.6,"outline":0.4,"texture":0.4}},
{"type":"caustic","name":"火線","brightness":0.14,"size":0.62,"position":2.3,"align":true,"chroma":0.3,"gradient":[[0,"#ffb870"],[1,"#c080ff"]],"params":{"curve":0.65,"focus":0.45,"sharpness":0.7,"spread":0.22,"detail":0.25}},
{"type":"lens_texture","name":"ほこりと傷","brightness":0.16,"seed":21,"gradient":[[0,"#ffe0b8"]],"params":{"dust":1.4,"scratch":1.2,"smudge":0.8,"reach":0.5}}
]})JSON",
R"JSON({"schema":1,"name":"宇宙の恒星","global":{"contrast":1.15},"elements":[
{"type":"glow","name":"広い光","brightness":0.25,"size":2,"gradient":[[0,"#a8c8ff"],[0.5,"#3050d0"],[1,"#200a60"]],"params":{"core":0.1,"falloff":1}},
{"type":"glow","name":"芯","brightness":7,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#90b8ff"]],"params":{"core":0.07,"falloff":1.7}},
{"type":"glint","name":"十字","brightness":2.2,"size":1.5,"gradient":[[0,"#ffffff"],[1,"#90b0ff"]],"params":{"count":4,"thickness":0.006,"taper":1.4,"falloff":4.5,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glint","name":"斜めの光条","brightness":0.8,"size":0.6,"rotation":45,"gradient":[[0,"#ffffff"],[1,"#80a0ff"]],"params":{"count":4,"thickness":0.010,"taper":1.4,"falloff":4,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"spike_ball","name":"光条","brightness":0.3,"size":0.55,"seed":17,"gradient":[[0,"#f0f4ff"],[1,"#7090ff"]],"params":{"count":300,"thickness":0.005,"falloff":3,"length_random":0.8,"bright_random":0.85}},
{"type":"sparkle","name":"きらめき","brightness":1.6,"size":1.1,"seed":3,"spectrum":0.4,"gradient":[[0,"#d8e4ff"]],"params":{"count":260,"inner":0.12,"length":0.025,"thickness":0.0022,"falloff":2.6}},
{"type":"ring","name":"輪","brightness":0.06,"size":0.62,"spectrum":0.8,"gradient":[[0,"#c0d0ff"]],"params":{"thickness":0.005,"soft_in":0.05,"soft_out":0.03}},
{"type":"multi_iris","name":"ゴースト","brightness":0.05,"size":0.2,"position":1.4,"chroma":0.3,"seed":8,"gradient":[[0,"#7090ff"],[1,"#a060ff"]],"params":{"roundness":1,"count":9,"range":2,"size_random":0.8,"bright_random":0.7,"hue_random":0.3,"edge":0.8,"outline":0.6}}
]})JSON",
R"JSON({"schema":1,"name":"ステージのライト","elements":[
{"type":"glow","name":"もや","brightness":0.3,"size":2.2,"gradient":[[0,"#ffc8f0"],[0.4,"#d050c0"],[1,"#401070"]],"params":{"core":0.12,"falloff":0.95}},
{"type":"glow","name":"芯","brightness":5,"size":0.55,"gradient":[[0,"#ffffff"],[1,"#ff90e0"]],"params":{"core":0.09,"falloff":1.6}},
{"type":"shimmer","name":"光の筋","brightness":0.9,"size":1.4,"seed":6,"gradient":[[0,"#ffe0f8"],[1,"#c040ff"]],"params":{"core":0.13,"falloff":1,"density":14,"contrast":0.85,"detail":0.45,"length_random":0.6}},
{"type":"streak","name":"横線","brightness":0.9,"size":2.8,"gradient":[[0,"#ffffff"],[0.2,"#ff90e8"],[1,"#6020ff"]],"params":{"thickness":0.0025,"taper":0.4,"falloff":4}},
{"type":"orbs","name":"玉ボケ","brightness":0.16,"size":2.6,"seed":14,"gradient":[[0,"#ff90e0"],[1,"#a060ff"]],"params":{"sides":6,"roundness":0.4,"count":120,"orb_size":0.11,"hue_random":0.5,"reach":0.5,"softness":0.08}},
{"type":"multi_iris","name":"ゴースト","brightness":0.08,"size":0.26,"position":1.4,"chroma":0.2,"seed":33,"gradient":[[0,"#c060ff"],[1,"#ff60c0"]],"params":{"sides":6,"roundness":0.3,"count":10,"range":2.2,"hue_random":0.35}}
]})JSON",
R"JSON({"schema":1,"name":"虹のプリズム","elements":[
{"type":"glow","name":"芯","brightness":4,"size":0.6,"gradient":[[0,"#ffffff"],[1,"#ffe8d0"]],"params":{"core":0.07,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.16,"size":2.4,"gradient":[[0,"#fff4e8"],[1,"#c0a0ff"]],"params":{"core":0.14,"falloff":0.9}},
{"type":"hoop","name":"大きな虹","brightness":0.35,"size":1.15,"spectrum":1,"seed":5,"params":{"width_in":0.04,"width_out":0.45,"density":600,"contrast":0.75,"length_random":0.85}},
{"type":"glint","name":"虹の光条","brightness":0.8,"size":1.2,"spectrum":0.85,"seed":10,"params":{"count":26,"thickness":0.018,"taper":1.2,"falloff":2.6,"length_random":0.6,"bright_random":0.6,"angle_random":0.8}},
{"type":"caustic","name":"虹の火線","brightness":0.25,"size":0.55,"position":2,"align":true,"spectrum":0.8,"chroma":0.4,"params":{"curve":0.6,"focus":0.5,"sharpness":0.7,"spread":0.25,"detail":0.3}},
{"type":"iris","name":"虹のゴースト","brightness":0.12,"size":0.3,"position":1.4,"chroma":0.8,"params":{"roundness":1,"softness":0.03,"fill":0.3,"edge":0.8,"outline":0.8}}
]})JSON",
R"JSON({"schema":1,"name":"SFのコア","global":{"contrast":1.05},"elements":[
{"type":"glow","name":"芯","brightness":5,"size":0.4,"gradient":[[0,"#ffffff"],[1,"#60ffe0"]],"params":{"core":0.09,"falloff":1.7}},
{"type":"glow","name":"広い光","brightness":0.22,"size":1.8,"gradient":[[0,"#60ffe0"],[1,"#0060a0"]],"params":{"core":0.13,"falloff":1}},
{"type":"polygon","name":"六角の枠","brightness":0.5,"size":0.55,"rotation":30,"gradient":[[0,"#40ffe0"]],"params":{"sides":6,"outline":1,"outline_width":0.008}},
{"type":"polygon","name":"内側の枠","brightness":0.35,"size":0.38,"gradient":[[0,"#80fff0"]],"params":{"sides":6,"outline":1,"outline_width":0.012}},
{"type":"ring","name":"欠けた輪","brightness":0.5,"size":0.8,"arc":230,"arc_feather":20,"arc_rotation":60,"gradient":[[0,"#40e0ff"]],"params":{"thickness":0.006,"soft_in":0.006,"soft_out":0.006}},
{"type":"stripe","name":"走査線","brightness":0.10,"size":2.4,"aspect":3,"gradient":[[0,"#60fff0"],[1,"#0080ff"]],"params":{"count":15,"thickness":0.012,"spacing":0.05,"soft_end":0.9,"soft_side":0.9}},
{"type":"streak","name":"横線","brightness":1.6,"size":3,"gradient":[[0,"#ffffff"],[0.15,"#80fff0"],[1,"#0080ff"]],"params":{"thickness":0.002,"taper":0.3,"falloff":3.4}},
{"type":"multi_glint","name":"小さな星","brightness":0.9,"size":0.9,"seed":19,"gradient":[[0,"#e0fffa"],[1,"#40d0ff"]],"params":{"points":22,"count":4,"thickness":0.05,"size_random":0.8}}
]})JSON",
R"JSON({"schema":1,"name":"星のきらめき","elements":[
{"type":"glint","name":"十字","brightness":2.6,"size":1.1,"gradient":[[0,"#ffffff"],[1,"#cfe0ff"]],"params":{"count":4,"thickness":0.012,"taper":1.6,"falloff":5,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glint","name":"斜めの光条","brightness":1.2,"size":0.45,"rotation":45,"gradient":[[0,"#ffffff"],[1,"#c0d4ff"]],"params":{"count":4,"thickness":0.018,"taper":1.6,"falloff":4,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glow","name":"芯","brightness":4,"size":0.35,"gradient":[[0,"#ffffff"],[1,"#a8c4ff"]],"params":{"core":0.07,"falloff":1.7}}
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
