#include "presets.h"
#include "model.h"

namespace flare {

namespace {

// 書かれていない項目は、種類ごとの初期値になる
struct Source { const char* category; const char* json; };
const Source kSources[] = {
{ "太陽と空", R"JSON({"schema":1,"name":"あたたかい太陽","tags":["太陽","暖色","昼"],"global":{"chroma":0.15},"knob_names":["光条の長さ","輪の大きさ","ゴーストの広がり",""],"elements":[
{"type":"glow","name":"広い光","brightness":0.3,"size":2.4,"gradient":[[0,"#ffd2a0"],[0.5,"#ff8a3c"],[1,"#c03a10"]],"params":{"core":0.1,"falloff":0.9}},
{"type":"shimmer","name":"もやの筋","brightness":0.55,"size":1.5,"seed":4,"gradient":[[0,"#ffe6c4"],[1,"#ff8a40"]],"params":{"core":0.12,"falloff":0.95,"density":40,"contrast":0.55,"detail":0.7,"length_random":0.4}},
{"type":"glow","name":"芯","brightness":5,"size":0.7,"gradient":[[0,"#ffffff"],[0.35,"#ffd9a8"],[1,"#ff9a4a"]],"params":{"core":0.05,"falloff":1.5}},
{"type":"spike_ball","name":"細い光条","brightness":0.35,"size":0.8,"seed":7,"gradient":[[0,"#fff3e0"],[1,"#ffa050"]],"params":{"count":170,"thickness":0.006,"taper":1.3,"falloff":3.6,"length_random":0.75,"bright_random":0.8},"links":[{"knob":"A","item":"size","to":1.6}]},
{"type":"glint","name":"太い光条","brightness":0.9,"size":1.4,"rotation":12,"seed":3,"gradient":[[0,"#fff6ea"],[1,"#ffb56b"]],"params":{"count":6,"thickness":0.012,"taper":1.4,"falloff":5,"length_random":0.2,"bright_random":0.2,"angle_random":0},"links":[{"knob":"A","item":"size","to":3}]},
{"type":"hoop","name":"虹の輪","brightness":0.05,"size":0.8,"spectrum":0.9,"seed":2,"gradient":[[0,"#ffe0c0"]],"params":{"width_in":0.12,"width_out":0.3,"density":420,"contrast":0.6,"length_random":0.6},"links":[{"knob":"B","item":"size","to":1.7},{"knob":"B","item":"brightness","to":0.08}]},
{"type":"multi_iris","name":"ゴースト","brightness":0.07,"size":0.24,"position":1.35,"chroma":0.25,"seed":12,"gradient":[[0,"#ffb070"],[1,"#ff8a50"]],"params":{"sides":7,"roundness":0.35,"count":13,"range":2.1,"size_random":0.8,"bright_random":0.75,"hue_random":0.65,"softness":0.07,"fill":0.7,"edge":0.4,"outline":0.4},"links":[{"knob":"C","item":"params.range","to":4.2},{"knob":"C","item":"size","to":0.36}]},
{"type":"caustic","name":"反対側の火線","brightness":0.12,"size":0.5,"position":2.05,"align":true,"chroma":0.3,"gradient":[[0,"#ffcf9a"],[1,"#8fb8ff"]],"params":{"curve":0.5,"focus":0.6,"sharpness":0.75,"spread":0.18,"detail":0.2}},
{"type":"orbs","name":"レンズの玉","brightness":0.05,"size":2.4,"seed":9,"gradient":[[0,"#ffd0a0"]],"params":{"count":70,"orb_size":0.07,"reach":0.35}}
]})JSON" },
{ "太陽と空", R"JSON({"schema":1,"name":"夕日","tags":["太陽","暖色","夕方","赤"],"global":{"chroma":0.2,"saturation":1.1},"knob_names":["横線の長さ","弧の大きさ","ゴーストの広がり",""],"elements":[
{"type":"glow","name":"夕焼けの広がり","brightness":0.42,"size":3,"gradient":[[0,"#ffc070"],[0.4,"#ff6028"],[1,"#701030"]],"params":{"core":0.12,"falloff":0.8}},
{"type":"glow","name":"芯","brightness":5,"size":0.8,"gradient":[[0,"#fffbe8"],[0.4,"#ffc060"],[1,"#ff5a20"]],"params":{"core":0.07,"falloff":1.4}},
{"type":"streak","name":"にじんだ横線","brightness":0.5,"size":3,"gradient":[[0,"#ffd090"],[1,"#ff4020"]],"params":{"thickness":0.012,"taper":0.7,"falloff":3.6},"links":[{"knob":"A","item":"size","to":6},{"knob":"A","item":"brightness","to":1}]},
{"type":"shimmer","name":"もやの筋","brightness":0.5,"size":1.8,"seed":21,"gradient":[[0,"#ffd8a0"],[1,"#ff6030"]],"params":{"core":0.12,"falloff":0.95,"density":26,"contrast":0.5,"detail":0.6,"length_random":0.5}},
{"type":"multi_iris","name":"赤いゴースト","brightness":0.08,"size":0.3,"position":1.35,"chroma":0.3,"seed":18,"gradient":[[0,"#ff9050"],[1,"#ff4038"]],"params":{"sides":8,"roundness":0.6,"count":9,"range":2.2,"size_random":0.8,"bright_random":0.7,"hue_random":0.3,"softness":0.08,"fill":0.6,"edge":0.5,"outline":0.4},"links":[{"knob":"C","item":"params.range","to":4.2}]},
{"type":"ring","name":"反対側の弧","brightness":0.07,"size":1.1,"position":2,"align":true,"arc":120,"arc_feather":110,"spectrum":0.8,"params":{"thickness":0.02,"soft_in":0.06,"soft_out":0.05},"links":[{"knob":"B","item":"size","to":1.9}]}
]})JSON" },
{ "太陽と空", R"JSON({"schema":1,"name":"真昼の太陽","tags":["太陽","白","昼","青空"],"global":{"chroma":0.15},"knob_names":["光条の長さ","ゴーストの広がり","",""],"elements":[
{"type":"glow","name":"広い光","brightness":0.3,"size":2.6,"gradient":[[0,"#ffffff"],[0.5,"#c8e0ff"],[1,"#4070c0"]],"params":{"core":0.12,"falloff":0.9}},
{"type":"glow","name":"芯","brightness":7,"size":0.7,"gradient":[[0,"#ffffff"],[1,"#fff0d0"]],"params":{"core":0.07,"falloff":1.5}},
{"type":"glint","name":"絞りの光条","brightness":1.3,"size":1.3,"rotation":11,"gradient":[[0,"#ffffff"],[1,"#fff0d8"]],"params":{"count":14,"thickness":0.01,"taper":1.5,"falloff":4.6,"length_random":0.12,"bright_random":0.15,"angle_random":0},"links":[{"knob":"A","item":"size","to":2.8}]},
{"type":"spike_ball","name":"細い光条","brightness":0.25,"size":0.7,"seed":5,"gradient":[[0,"#ffffff"],[1,"#d8e8ff"]],"params":{"count":220,"thickness":0.005,"taper":1.2,"falloff":3.4,"length_random":0.8,"bright_random":0.8},"links":[{"knob":"A","item":"size","to":1.4}]},
{"type":"multi_iris","name":"ゴースト","brightness":0.06,"size":0.2,"position":1.35,"rotation":11,"chroma":0.35,"seed":27,"gradient":[[0,"#a0ffb0"],[1,"#80b0ff"]],"params":{"sides":7,"roundness":0.2,"count":14,"range":2.3,"size_random":0.85,"bright_random":0.75,"hue_random":0.6,"softness":0.05,"fill":0.6,"edge":0.5,"outline":0.5},"links":[{"knob":"B","item":"params.range","to":4.4}]},
{"type":"iris","name":"大きなゴースト","brightness":0.05,"size":0.6,"position":2.15,"rotation":11,"chroma":0.35,"gradient":[[0,"#80c0ff"],[1,"#a0ffd0"]],"params":{"sides":7,"roundness":0.25,"softness":0.04,"fill":0.4,"edge":0.7,"outline":0.5},"links":[{"knob":"B","item":"size","to":1}]}
]})JSON" },
{ "太陽と空", R"JSON({"schema":1,"name":"木漏れ日","tags":["太陽","緑","森","玉ボケ"],"global":{"chroma":0.1},"elements":[
{"type":"glow","name":"広い光","brightness":0.35,"size":2.6,"gradient":[[0,"#fff8c8"],[0.5,"#a0c850"],[1,"#204010"]],"params":{"core":0.12,"falloff":0.85}},
{"type":"glow","name":"芯","brightness":4,"size":0.6,"gradient":[[0,"#ffffff"],[1,"#ffe890"]],"params":{"core":0.07,"falloff":1.5}},
{"type":"shimmer","name":"葉の間の筋","brightness":1.1,"size":2.1,"seed":44,"gradient":[[0,"#fffce0"],[1,"#c8e070"]],"params":{"core":0.1,"falloff":0.9,"density":16,"contrast":0.95,"detail":0.8,"length_random":0.8}},
{"type":"orbs","name":"葉の玉ボケ","brightness":0.16,"size":2.8,"seed":31,"gradient":[[0,"#f8ffb0"],[1,"#90d060"]],"params":{"count":110,"orb_size":0.1,"hue_random":0.15,"reach":0.55,"softness":0.12}},
{"type":"multi_iris","name":"ゴースト","brightness":0.07,"size":0.26,"position":1.4,"chroma":0.25,"seed":9,"gradient":[[0,"#c0ff80"],[1,"#ffe080"]],"params":{"sides":6,"roundness":0.4,"count":8,"range":2,"size_random":0.8,"bright_random":0.7,"hue_random":0.3,"softness":0.08,"fill":0.6,"edge":0.5,"outline":0.3}}
]})JSON" },
{ "太陽と空", R"JSON({"schema":1,"name":"月明かり","tags":["月","青","夜","静か"],"global":{"saturation":0.85},"elements":[
{"type":"glow","name":"広い光","brightness":0.22,"size":2.2,"gradient":[[0,"#d0e0ff"],[0.5,"#5070b8"],[1,"#101838"]],"params":{"core":0.16,"falloff":0.9}},
{"type":"glow","name":"芯","brightness":3,"size":0.55,"gradient":[[0,"#ffffff"],[1,"#c0d4ff"]],"params":{"core":0.12,"falloff":1.7}},
{"type":"ring","name":"月のかさ","brightness":0.05,"size":0.95,"spectrum":0.35,"gradient":[[0,"#c0d0f0"]],"params":{"thickness":0.02,"soft_in":0.05,"soft_out":0.16}},
{"type":"iris","name":"淡いゴースト","brightness":0.05,"size":0.22,"position":2,"chroma":0.2,"gradient":[[0,"#90b0f0"]],"params":{"roundness":1,"softness":0.2,"fill":0.6,"edge":0.4,"outline":0.1}}
]})JSON" },
{ "太陽と空", R"JSON({"schema":1,"name":"画面の端で光る太陽","tags":["太陽","暖色","トリガー","動き"],"global":{"chroma":0.15},"elements":[
{"type":"glow","name":"芯","brightness":4,"size":0.6,"gradient":[[0,"#ffffff"],[0.35,"#ffe0b4"],[1,"#ff9a4a"]],"params":{"core":0.06,"falloff":1.5}},
{"type":"glow","name":"端で広がる光","brightness":0.16,"size":2.2,"gradient":[[0,"#ffe2b8"],[0.5,"#ff9a4c"],[1,"#b03a14"]],"params":{"core":0.12,"falloff":0.9},"trigger":{"type":"border","from":"light","inner":0.3,"outer":0.35,"brightness":7,"size":1.4}},
{"type":"streak","name":"端で伸びる横線","brightness":0.25,"size":1.4,"gradient":[[0,"#fff4e0"],[1,"#ff8a40"]],"params":{"thickness":0.006,"taper":0.6,"falloff":3.6},"trigger":{"type":"border","from":"light","inner":0.25,"outer":0.3,"brightness":7,"size":2.4}},
{"type":"shimmer","name":"筋","brightness":0.5,"size":1.2,"seed":24,"gradient":[[0,"#ffecd0"],[1,"#ff9850"]],"params":{"core":0.13,"falloff":1,"density":22,"contrast":0.65,"detail":0.6,"length_random":0.5},"trigger":{"type":"border","from":"light","inner":0.3,"outer":0.3,"brightness":2.5,"size":1.5}},
{"type":"multi_iris","name":"端で赤くなるゴースト","brightness":0.08,"size":0.24,"position":1.3,"chroma":0.25,"seed":25,"gradient":[[0,"#ffd090"],[1,"#ffb070"]],"params":{"sides":7,"roundness":0.3,"count":10,"range":2.2,"size_random":0.8,"bright_random":0.7,"hue_random":0.4,"softness":0.06,"fill":0.7,"edge":0.4,"outline":0.4},"trigger":{"type":"border","width":0.02,"inner":0.2,"outer":0.2,"brightness":2.5,"color":"#ff7040"}}
]})JSON" },
{ "アナモルフィック", R"JSON({"schema":1,"name":"青いアナモルフィック","tags":["青","横線","映画"],"global":{"chroma":0.1},"knob_names":["横線の長さ","横線の太さ","ゴーストの広がり",""],"elements":[
{"type":"streak","name":"主の横線","brightness":3,"size":3.8,"gradient":[[0,"#ffffff"],[0.12,"#a8d4ff"],[1,"#2a60ff"]],"params":{"thickness":0.0022,"taper":0.3,"falloff":3.2},"links":[{"knob":"A","item":"size","to":8},{"knob":"B","item":"params.thickness","to":0.008}]},
{"type":"streak","name":"横線のにじみ","brightness":0.35,"size":3.4,"gradient":[[0,"#7fb8ff"],[1,"#1a3cff"]],"params":{"thickness":0.014,"taper":0.6,"falloff":4},"links":[{"knob":"A","item":"size","to":7},{"knob":"B","item":"params.thickness","to":0.04}]},
{"type":"streak","name":"細い線の束","brightness":0.3,"size":2.4,"seed":11,"gradient":[[0,"#9accff"],[1,"#2a58ff"]],"params":{"count":11,"thickness":0.0010,"taper":0.4,"falloff":4,"spread":0.06,"length_random":0.6,"bright_random":0.7},"links":[{"knob":"A","item":"size","to":5}]},
{"type":"glow","name":"芯","brightness":4,"size":0.45,"aspect":1.8,"gradient":[[0,"#ffffff"],[0.5,"#8cc4ff"],[1,"#2a60ff"]],"params":{"core":0.06,"falloff":1.6}},
{"type":"shimmer","name":"もや","brightness":0.3,"size":1.4,"aspect":2.2,"gradient":[[0,"#5a98ff"],[1,"#1a30c0"]],"params":{"core":0.16,"falloff":1,"density":30,"contrast":0.4,"detail":0.6,"length_random":0.3}},
{"type":"streak","name":"反対側の線","brightness":0.35,"size":1.3,"position":2,"move":[1,0.5],"gradient":[[0,"#80c0ff"],[1,"#2040ff"]],"params":{"thickness":0.003,"taper":0.5,"falloff":4}},
{"type":"multi_iris","name":"縦長のゴースト","brightness":0.08,"size":0.3,"aspect":0.45,"position":1.3,"move":[1,0.5],"seed":5,"gradient":[[0,"#5a9cff"],[1,"#3a5cff"]],"params":{"roundness":1,"count":9,"range":2.2,"size_random":0.75,"bright_random":0.7,"hue_random":0.15,"softness":0.1,"fill":0.6,"edge":0.6,"outline":0.5,"outline_width":0.04},"links":[{"knob":"C","item":"params.range","to":4.2}]},
{"type":"lens_texture","name":"レンズの汚れ","brightness":0.10,"seed":3,"gradient":[[0,"#80b4ff"]],"params":{"dust":1,"scratch":0.5,"smudge":0.5,"reach":0.35}}
]})JSON" },
{ "アナモルフィック", R"JSON({"schema":1,"name":"映画のアナモルフィック","tags":["青","横線","映画","ゴースト"],"global":{"chroma":0.2,"contrast":1.1},"knob_names":["横線の長さ","輪の大きさ","ゴーストの広がり",""],"elements":[
{"type":"glow","name":"広い光","brightness":0.22,"size":2.6,"aspect":1.5,"gradient":[[0,"#bfe8ff"],[0.4,"#3aa0d0"],[1,"#0a2a50"]],"params":{"core":0.09,"falloff":0.95}},
{"type":"glow","name":"芯","brightness":6,"size":0.5,"gradient":[[0,"#ffffff"],[0.5,"#c8f0ff"],[1,"#40b0ff"]],"params":{"core":0.06,"falloff":1.6}},
{"type":"streak","name":"横線","brightness":2.2,"size":4,"gradient":[[0,"#ffffff"],[0.1,"#a0e4ff"],[1,"#1070ff"]],"params":{"thickness":0.0018,"taper":0.25,"falloff":2.6},"links":[{"knob":"A","item":"size","to":8}]},
{"type":"streak","name":"横線の広がり","brightness":0.22,"size":3.6,"gradient":[[0,"#70d0ff"],[1,"#1040c0"]],"params":{"thickness":0.022,"taper":0.8,"falloff":3.4},"links":[{"knob":"A","item":"size","to":7}]},
{"type":"spike_ball","name":"光条","brightness":0.22,"size":0.6,"seed":31,"gradient":[[0,"#e8f8ff"],[1,"#60b8ff"]],"params":{"count":120,"thickness":0.007,"falloff":3.2,"length_random":0.8,"bright_random":0.8}},
{"type":"hoop","name":"楕円の輪","brightness":0.10,"size":0.95,"aspect":0.7,"position":0.35,"spectrum":0.5,"arc":150,"arc_feather":120,"align":true,"gradient":[[0,"#a0dcff"]],"params":{"width_in":0.05,"width_out":0.22,"density":520,"contrast":0.7,"length_random":0.8},"links":[{"knob":"B","item":"size","to":1.8}]},
{"type":"multi_iris","name":"暖色のゴースト","brightness":0.07,"size":0.34,"aspect":0.55,"position":1.45,"move":[1,0.7],"chroma":0.2,"seed":23,"gradient":[[0,"#ffb060"],[1,"#ff6a30"]],"params":{"roundness":1,"count":7,"range":1.8,"size_random":0.8,"bright_random":0.7,"hue_random":0.25,"softness":0.06,"fill":0.45,"edge":0.8,"outline":0.8,"outline_width":0.03},"links":[{"knob":"C","item":"params.range","to":3.6}]},
{"type":"iris","name":"大きなゴースト","brightness":0.06,"size":0.75,"aspect":0.55,"position":2.2,"move":[1,0.7],"chroma":0.35,"gradient":[[0,"#40a0c0"],[1,"#80e0ff"]],"params":{"roundness":1,"softness":0.05,"fill":0.25,"edge":0.9,"outline":0.7,"outline_width":0.02,"texture":0.3},"links":[{"knob":"C","item":"size","to":1.2}]},
{"type":"lens_texture","name":"レンズの汚れ","brightness":0.10,"seed":8,"gradient":[[0,"#a8dcff"]],"params":{"dust":1.2,"scratch":0.6,"smudge":0.5,"reach":0.4}}
]})JSON" },
{ "アナモルフィック", R"JSON({"schema":1,"name":"金のアナモルフィック","tags":["金","横線","暖色","映画"],"global":{"chroma":0.12},"knob_names":["横線の長さ","火花の広がり","ゴーストの広がり",""],"elements":[
{"type":"streak","name":"主の横線","brightness":2.6,"size":3.8,"gradient":[[0,"#ffffff"],[0.12,"#ffe0a0"],[1,"#ff8010"]],"params":{"thickness":0.0024,"taper":0.3,"falloff":3},"links":[{"knob":"A","item":"size","to":8}]},
{"type":"streak","name":"横線のにじみ","brightness":0.35,"size":3.4,"gradient":[[0,"#ffc870"],[1,"#c04808"]],"params":{"thickness":0.016,"taper":0.6,"falloff":3.8},"links":[{"knob":"A","item":"size","to":7}]},
{"type":"glow","name":"芯","brightness":4.5,"size":0.5,"aspect":1.6,"gradient":[[0,"#ffffff"],[0.5,"#ffd890"],[1,"#ff8820"]],"params":{"core":0.06,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.2,"size":2.4,"aspect":1.7,"gradient":[[0,"#ffd890"],[1,"#602008"]],"params":{"core":0.12,"falloff":0.9}},
{"type":"multi_iris","name":"縦長のゴースト","brightness":0.09,"size":0.32,"aspect":0.5,"position":1.35,"move":[1,0.6],"chroma":0.2,"seed":16,"gradient":[[0,"#ffc060"],[1,"#ff7028"]],"params":{"roundness":1,"count":8,"range":2.1,"size_random":0.8,"bright_random":0.7,"hue_random":0.2,"softness":0.08,"fill":0.45,"edge":0.8,"outline":0.7,"outline_width":0.03},"links":[{"knob":"C","item":"params.range","to":4}]},
{"type":"sparkle","name":"火花","brightness":1,"size":0.8,"aspect":1.5,"seed":12,"gradient":[[0,"#ffe8b0"]],"params":{"count":150,"inner":0.15,"length":0.03,"thickness":0.002,"falloff":2.4},"links":[{"knob":"B","item":"size","to":2}]}
]})JSON" },
{ "アナモルフィック", R"JSON({"schema":1,"name":"赤い警告灯","tags":["赤","横線","SF"],"global":{"contrast":1.1},"elements":[
{"type":"streak","name":"横線","brightness":2.8,"size":3.4,"gradient":[[0,"#ffffff"],[0.1,"#ff7060"],[1,"#d00010"]],"params":{"thickness":0.0028,"taper":0.35,"falloff":3}},
{"type":"streak","name":"線の束","brightness":0.35,"size":2.2,"seed":3,"gradient":[[0,"#ff9080"],[1,"#c00018"]],"params":{"count":9,"thickness":0.0012,"taper":0.4,"falloff":3.6,"spread":0.08,"length_random":0.6,"bright_random":0.7}},
{"type":"glow","name":"芯","brightness":4,"size":0.5,"gradient":[[0,"#fff0e8"],[0.4,"#ff5040"],[1,"#c00010"]],"params":{"core":0.07,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.3,"size":2,"gradient":[[0,"#ff4030"],[1,"#400008"]],"params":{"core":0.13,"falloff":0.95}},
{"type":"hoop","name":"輪","brightness":0.08,"size":0.7,"seed":8,"gradient":[[0,"#ff6050"]],"params":{"width_in":0.06,"width_out":0.25,"density":360,"contrast":0.7,"length_random":0.7}},
{"type":"multi_iris","name":"ゴースト","brightness":0.07,"size":0.24,"aspect":0.7,"position":1.4,"seed":20,"gradient":[[0,"#ff5040"],[1,"#ff2050"]],"params":{"roundness":1,"count":7,"range":2,"size_random":0.8,"bright_random":0.7,"hue_random":0.1,"edge":0.8,"outline":0.6}}
]})JSON" },
{ "レンズ", R"JSON({"schema":1,"name":"オールドレンズ","tags":["暖色","古い","ほこり","ゴースト"],"global":{"chroma":0.25,"saturation":0.9},"elements":[
{"type":"glow","name":"かぶり","brightness":0.35,"size":3.2,"gradient":[[0,"#ffe2b8"],[0.5,"#d08858"],[1,"#603030"]],"params":{"core":0.14,"falloff":0.75}},
{"type":"glow","name":"芯","brightness":4,"size":0.6,"gradient":[[0,"#fffdf6"],[1,"#ffc080"]],"params":{"core":0.08,"falloff":1.5}},
{"type":"shimmer","name":"筋","brightness":0.6,"size":1.1,"seed":15,"gradient":[[0,"#fff0d8"],[1,"#ffa860"]],"params":{"core":0.14,"falloff":1.1,"density":18,"contrast":0.7,"detail":0.6,"length_random":0.6}},
{"type":"ring","name":"虹の弧","brightness":0.09,"size":1.35,"spectrum":1,"arc":130,"arc_feather":110,"align":true,"params":{"thickness":0.02,"soft_in":0.05,"soft_out":0.05}},
{"type":"multi_iris","name":"六角のゴースト","brightness":0.10,"size":0.3,"position":1.3,"rotation":15,"chroma":0.3,"seed":42,"gradient":[[0,"#ffcf90"],[1,"#ffb060"]],"params":{"sides":6,"roundness":0.12,"count":12,"range":2.4,"size_random":0.8,"bright_random":0.7,"hue_random":0.8,"softness":0.05,"fill":0.7,"edge":0.35,"outline":0.35,"texture":0.35}},
{"type":"iris","name":"緑のゴースト","brightness":0.10,"size":0.42,"position":1.75,"rotation":15,"chroma":0.3,"gradient":[[0,"#80d0a0"],[1,"#a0ffc0"]],"params":{"sides":6,"roundness":0.12,"softness":0.04,"fill":0.6,"edge":0.6,"outline":0.4,"texture":0.4}},
{"type":"caustic","name":"火線","brightness":0.14,"size":0.62,"position":2.3,"align":true,"chroma":0.3,"gradient":[[0,"#ffb870"],[1,"#c080ff"]],"params":{"curve":0.65,"focus":0.45,"sharpness":0.7,"spread":0.22,"detail":0.25}},
{"type":"lens_texture","name":"ほこりと傷","brightness":0.16,"seed":21,"gradient":[[0,"#ffe0b8"]],"params":{"dust":1.4,"scratch":1.2,"smudge":0.8,"reach":0.5}}
]})JSON" },
{ "レンズ", R"JSON({"schema":1,"name":"単焦点レンズ","tags":["白","絞り","光条","写真"],"global":{"chroma":0.2},"elements":[
{"type":"glow","name":"芯","brightness":6,"size":0.55,"gradient":[[0,"#ffffff"],[1,"#ffe8c8"]],"params":{"core":0.06,"falloff":1.6}},
{"type":"glow","name":"広い光","brightness":0.14,"size":2.2,"gradient":[[0,"#fff0dc"],[1,"#6070a0"]],"params":{"core":0.12,"falloff":1}},
{"type":"glint","name":"絞り9枚の光条","brightness":1.8,"size":1.5,"rotation":5,"gradient":[[0,"#ffffff"],[1,"#ffe4c0"]],"params":{"count":18,"thickness":0.008,"taper":1.6,"falloff":5,"length_random":0.08,"bright_random":0.1,"angle_random":0}},
{"type":"iris","name":"緑のコーティング","brightness":0.09,"size":0.16,"position":1.5,"rotation":5,"chroma":0.25,"gradient":[[0,"#50ff90"],[1,"#a0ffc8"]],"params":{"sides":9,"roundness":0.3,"softness":0.05,"fill":0.7,"edge":0.4,"outline":0.4}},
{"type":"iris","name":"紫のコーティング","brightness":0.07,"size":0.3,"position":1.8,"rotation":5,"chroma":0.25,"gradient":[[0,"#a060ff"],[1,"#ff80e0"]],"params":{"sides":9,"roundness":0.3,"softness":0.05,"fill":0.5,"edge":0.6,"outline":0.5}},
{"type":"iris","name":"手前の小さな光","brightness":0.12,"size":0.06,"position":0.6,"rotation":5,"gradient":[[0,"#ffd090"]],"params":{"sides":9,"roundness":0.3,"softness":0.1,"fill":0.8}},
{"type":"caustic","name":"火線","brightness":0.12,"size":0.4,"position":2.15,"align":true,"chroma":0.3,"gradient":[[0,"#fff0c0"],[1,"#80a0ff"]],"params":{"curve":0.5,"focus":0.55,"sharpness":0.8,"spread":0.15,"detail":0.15}}
]})JSON" },
{ "レンズ", R"JSON({"schema":1,"name":"広角ズーム","tags":["ゴースト","多い","写真","緑"],"global":{"chroma":0.3},"elements":[
{"type":"glow","name":"芯","brightness":5,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#fff0d8"]],"params":{"core":0.07,"falloff":1.6}},
{"type":"glow","name":"広い光","brightness":0.18,"size":2.6,"gradient":[[0,"#fff4e0"],[1,"#5080a0"]],"params":{"core":0.12,"falloff":0.9}},
{"type":"glint","name":"光条","brightness":1.1,"size":0.9,"rotation":20,"gradient":[[0,"#ffffff"],[1,"#ffe8c8"]],"params":{"count":6,"thickness":0.012,"taper":1.5,"falloff":4.6,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"multi_iris","name":"小さなゴーストの列","brightness":0.1,"size":0.14,"position":1.2,"rotation":20,"chroma":0.3,"seed":51,"gradient":[[0,"#80ffb0"],[1,"#ffb070"]],"params":{"sides":6,"roundness":0.2,"count":22,"range":2.8,"size_random":0.85,"bright_random":0.8,"hue_random":0.9,"softness":0.05,"fill":0.7,"edge":0.4,"outline":0.5}},
{"type":"multi_iris","name":"大きなゴースト","brightness":0.05,"size":0.5,"position":1.7,"rotation":20,"chroma":0.4,"seed":52,"gradient":[[0,"#60d0c0"],[1,"#8080ff"]],"params":{"sides":6,"roundness":0.25,"count":6,"range":1.6,"size_random":0.6,"bright_random":0.6,"hue_random":0.6,"softness":0.03,"fill":0.4,"edge":0.8,"outline":0.6,"outline_width":0.02}},
{"type":"hoop","name":"端の虹","brightness":0.1,"size":1.7,"position":2.4,"spectrum":1,"arc":110,"arc_feather":100,"align":true,"seed":6,"params":{"width_in":0.05,"width_out":0.12,"density":500,"contrast":0.5,"length_random":0.6}}
]})JSON" },
{ "レンズ", R"JSON({"schema":1,"name":"曇ったレンズ","tags":["ほこり","傷","かぶり","白"],"global":{"saturation":0.8,"contrast":0.95},"elements":[
{"type":"glow","name":"かぶり","brightness":0.55,"size":3.4,"gradient":[[0,"#fff8ec"],[0.5,"#a8a8b0"],[1,"#404858"]],"params":{"core":0.16,"falloff":0.75}},
{"type":"glow","name":"芯","brightness":4,"size":0.7,"gradient":[[0,"#ffffff"],[1,"#fff0e0"]],"params":{"core":0.09,"falloff":1.4}},
{"type":"shimmer","name":"拭き跡の筋","brightness":0.6,"size":1.8,"rotation":30,"seed":61,"gradient":[[0,"#ffffff"],[1,"#c8d0e0"]],"params":{"core":0.1,"falloff":1,"density":9,"contrast":0.9,"detail":0.8,"length_random":0.8}},
{"type":"lens_texture","name":"ほこりと傷","brightness":0.35,"seed":77,"gradient":[[0,"#fff4e8"]],"params":{"dust":1.8,"scratch":1.6,"smudge":1.5,"reach":0.6}},
{"type":"orbs","name":"水滴","brightness":0.1,"size":2.6,"seed":65,"gradient":[[0,"#ffffff"],[1,"#c0d8ff"]],"params":{"count":40,"orb_size":0.12,"reach":0.6,"softness":0.05,"edge":0.8,"outline":0.8}}
]})JSON" },
{ "レンズ", R"JSON({"schema":1,"name":"動きで変わる絞り","tags":["絞り","ゴースト","トリガー","動き"],"global":{"chroma":0.2},"elements":[
{"type":"glow","name":"芯","brightness":5,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#d8ecff"]],"params":{"core":0.07,"falloff":1.6}},
{"type":"glow","name":"広い光","brightness":0.16,"size":2.2,"gradient":[[0,"#eef4ff"],[1,"#405088"]],"params":{"core":0.12,"falloff":0.95}},
{"type":"glint","name":"光条","brightness":1.2,"size":0.9,"rotation":14,"gradient":[[0,"#ffffff"],[1,"#c8dcff"]],"params":{"count":7,"thickness":0.01,"taper":1.5,"falloff":4.6,"length_random":0.1,"bright_random":0.1,"angle_random":0}},
{"type":"iris","name":"中心で開く絞り","brightness":0.1,"size":0.22,"position":1.6,"chroma":0.3,"gradient":[[0,"#80c8ff"],[1,"#a0ffe0"]],"params":{"sides":7,"roundness":0.2,"softness":0.04,"fill":0.5,"edge":0.6,"outline":0.6},"trigger":{"type":"center","from":"light","width":0.05,"outer":0.75,"brightness":1.6,"size":3,"rotation":40}},
{"type":"iris","name":"大きな絞りの枠","brightness":0.06,"size":0.34,"position":2,"chroma":0.4,"gradient":[[0,"#a090ff"],[1,"#ffa0d8"]],"params":{"sides":7,"roundness":0.2,"softness":0.03,"fill":0.25,"edge":0.9,"outline":0.9,"outline_width":0.02},"trigger":{"type":"center","from":"light","width":0.05,"outer":0.75,"brightness":1.5,"size":2.6,"rotation":-40}},
{"type":"multi_iris","name":"離れると消える列","brightness":0.12,"size":0.12,"position":1,"chroma":0.25,"seed":35,"gradient":[[0,"#c0e0ff"],[1,"#ffd0a0"]],"params":{"sides":7,"roundness":0.2,"count":9,"range":1.8,"size_random":0.7,"bright_random":0.5,"hue_random":0.6,"softness":0.06,"fill":0.7,"edge":0.4,"outline":0.4},"trigger":{"type":"light","width":0.1,"outer":0.7,"brightness":0,"invert":true}}
]})JSON" },
{ "レンズ", R"JSON({"schema":1,"name":"光を追う傷","tags":["傷","ほこり","放射","レンズ"],"global":{"chroma":0.1},"elements":[
{"type":"glow","name":"芯","brightness":5,"size":0.55,"gradient":[[0,"#ffffff"],[1,"#ffe0b8"]],"params":{"core":0.08,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.2,"size":2.6,"gradient":[[0,"#fff0dc"],[1,"#506090"]],"params":{"core":0.13,"falloff":0.9}},
{"type":"lens_texture","name":"光を追う筋","brightness":0.26,"size":1.2,"seed":31,"align":true,"gradient":[[0,"#fff0d8"],[0.5,"#ffd8b0"],[1,"#8098d8"]],"params":{"dust":0,"scratch":0,"smudge":0,"rays":1,"reach":0.5,"falloff":1.6}},
{"type":"lens_texture","name":"ほこりと糸くず","brightness":0.22,"seed":32,"gradient":[[0,"#ffe8cc"]],"params":{"dust":1,"scratch":1,"smudge":0.6,"fiber":0.7,"reach":0.45}},
{"type":"iris","name":"反対側のゴースト","brightness":0.07,"size":0.24,"position":1.8,"chroma":0.3,"gradient":[[0,"#ffd0a0"],[1,"#ff9060"]],"params":{"sides":8,"roundness":0.5,"softness":0.05,"fill":0.5,"edge":0.6,"outline":0.4}}
]})JSON" },
{ "宇宙とSF", R"JSON({"schema":1,"name":"宇宙の恒星","tags":["青","星","十字"],"global":{"contrast":1.15},"knob_names":["十字の長さ","きらめきの広がり","輪の大きさ",""],"elements":[
{"type":"glow","name":"広い光","brightness":0.25,"size":2,"gradient":[[0,"#a8c8ff"],[0.5,"#3050d0"],[1,"#200a60"]],"params":{"core":0.1,"falloff":1}},
{"type":"glow","name":"芯","brightness":7,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#90b8ff"]],"params":{"core":0.07,"falloff":1.7}},
{"type":"glint","name":"十字","brightness":2.2,"size":1.5,"gradient":[[0,"#ffffff"],[1,"#90b0ff"]],"params":{"count":4,"thickness":0.006,"taper":1.4,"falloff":4.5,"length_random":0,"bright_random":0,"angle_random":0},"links":[{"knob":"A","item":"size","to":3.6}]},
{"type":"glint","name":"斜めの光条","brightness":0.8,"size":0.6,"rotation":45,"gradient":[[0,"#ffffff"],[1,"#80a0ff"]],"params":{"count":4,"thickness":0.010,"taper":1.4,"falloff":4,"length_random":0,"bright_random":0,"angle_random":0},"links":[{"knob":"A","item":"size","to":1.4}]},
{"type":"spike_ball","name":"光条","brightness":0.3,"size":0.55,"seed":17,"gradient":[[0,"#f0f4ff"],[1,"#7090ff"]],"params":{"count":300,"thickness":0.005,"falloff":3,"length_random":0.8,"bright_random":0.85}},
{"type":"sparkle","name":"きらめき","brightness":1.6,"size":1.1,"seed":3,"spectrum":0.4,"gradient":[[0,"#d8e4ff"]],"params":{"count":260,"inner":0.12,"length":0.025,"thickness":0.0022,"falloff":2.6},"links":[{"knob":"B","item":"size","to":2.2}]},
{"type":"ring","name":"輪","brightness":0.06,"size":0.62,"spectrum":0.8,"gradient":[[0,"#c0d0ff"]],"params":{"thickness":0.005,"soft_in":0.05,"soft_out":0.03},"links":[{"knob":"C","item":"size","to":1.4}]},
{"type":"multi_iris","name":"ゴースト","brightness":0.05,"size":0.2,"position":1.4,"chroma":0.3,"seed":8,"gradient":[[0,"#7090ff"],[1,"#a060ff"]],"params":{"roundness":1,"count":9,"range":2,"size_random":0.8,"bright_random":0.7,"hue_random":0.3,"edge":0.8,"outline":0.6}}
]})JSON" },
{ "宇宙とSF", R"JSON({"schema":1,"name":"SFのコア","tags":["緑","六角","エネルギー"],"global":{"contrast":1.05},"knob_names":["枠の回転","枠の大きさ","横線の長さ",""],"elements":[
{"type":"glow","name":"芯","brightness":5,"size":0.4,"gradient":[[0,"#ffffff"],[1,"#60ffe0"]],"params":{"core":0.09,"falloff":1.7}},
{"type":"glow","name":"広い光","brightness":0.22,"size":1.8,"gradient":[[0,"#60ffe0"],[1,"#0060a0"]],"params":{"core":0.13,"falloff":1}},
{"type":"polygon","name":"六角の枠","brightness":0.5,"size":0.55,"rotation":30,"gradient":[[0,"#40ffe0"]],"params":{"sides":6,"outline":1,"outline_width":0.008},"links":[{"knob":"A","item":"rotation","to":210},{"knob":"B","item":"size","to":1.2}]},
{"type":"polygon","name":"内側の枠","brightness":0.35,"size":0.38,"gradient":[[0,"#80fff0"]],"params":{"sides":6,"outline":1,"outline_width":0.012},"links":[{"knob":"A","item":"rotation","to":-180},{"knob":"B","item":"size","to":0.85}]},
{"type":"ring","name":"欠けた輪","brightness":0.5,"size":0.8,"arc":230,"arc_feather":20,"arc_rotation":60,"gradient":[[0,"#40e0ff"]],"params":{"thickness":0.006,"soft_in":0.006,"soft_out":0.006},"links":[{"knob":"A","item":"arc_rotation","to":420},{"knob":"B","item":"size","to":1.7}]},
{"type":"stripe","name":"走査線","brightness":0.10,"size":2.4,"aspect":3,"gradient":[[0,"#60fff0"],[1,"#0080ff"]],"params":{"count":15,"thickness":0.012,"spacing":0.05,"soft_end":0.9,"soft_side":0.9}},
{"type":"streak","name":"横線","brightness":1.6,"size":3,"gradient":[[0,"#ffffff"],[0.15,"#80fff0"],[1,"#0080ff"]],"params":{"thickness":0.002,"taper":0.3,"falloff":3.4},"links":[{"knob":"C","item":"size","to":6}]},
{"type":"multi_glint","name":"小さな星","brightness":0.9,"size":0.9,"seed":19,"gradient":[[0,"#e0fffa"],[1,"#40d0ff"]],"params":{"points":22,"count":4,"thickness":0.05,"size_random":0.8}}
]})JSON" },
{ "宇宙とSF", R"JSON({"schema":1,"name":"ワープ","tags":["青","放射","速い","エネルギー"],"global":{"chroma":0.3,"contrast":1.1},"knob_names":["線の長さ","衝撃の輪の大きさ","",""],"elements":[
{"type":"glow","name":"芯","brightness":6,"size":0.45,"gradient":[[0,"#ffffff"],[1,"#80c0ff"]],"params":{"core":0.08,"falloff":1.6}},
{"type":"glow","name":"広い光","brightness":0.25,"size":2.4,"gradient":[[0,"#70a0ff"],[1,"#180858"]],"params":{"core":0.12,"falloff":0.95}},
{"type":"spike_ball","name":"飛び出す線","brightness":0.8,"size":2.2,"seed":71,"gradient":[[0,"#ffffff"],[0.4,"#80b8ff"],[1,"#6030ff"]],"params":{"count":260,"thickness":0.0035,"taper":0.9,"falloff":2,"length_random":0.9,"bright_random":0.9},"links":[{"knob":"A","item":"size","to":5}]},
{"type":"sparkle","name":"流れる星","brightness":2.2,"size":2.2,"seed":72,"gradient":[[0,"#d8e8ff"],[1,"#a080ff"]],"params":{"count":320,"inner":0.15,"length":0.06,"thickness":0.0016,"falloff":1.6},"links":[{"knob":"A","item":"size","to":5}]},
{"type":"ring","name":"衝撃の輪","brightness":0.18,"size":0.9,"spectrum":0.4,"gradient":[[0,"#80b0ff"]],"params":{"thickness":0.006,"soft_in":0.12,"soft_out":0.02},"links":[{"knob":"B","item":"size","to":3.2}]}
]})JSON" },
{ "宇宙とSF", R"JSON({"schema":1,"name":"エネルギー砲","tags":["紫","横線","玉","エネルギー"],"global":{"contrast":1.1},"knob_names":["放電の大きさ","横線の長さ","火花の広がり",""],"elements":[
{"type":"glow","name":"芯","brightness":7,"size":0.6,"gradient":[[0,"#ffffff"],[0.4,"#e0a0ff"],[1,"#8020ff"]],"params":{"core":0.1,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.35,"size":2.2,"gradient":[[0,"#b060ff"],[1,"#200050"]],"params":{"core":0.13,"falloff":0.95}},
{"type":"shimmer","name":"放電","brightness":1.2,"size":1,"seed":81,"gradient":[[0,"#ffffff"],[1,"#a040ff"]],"params":{"core":0.1,"falloff":1.2,"density":34,"contrast":1,"detail":1,"length_random":0.9},"links":[{"knob":"A","item":"size","to":2.4}]},
{"type":"hoop","name":"電気の輪","brightness":0.25,"size":0.75,"seed":82,"gradient":[[0,"#ff90ff"],[1,"#7030ff"]],"params":{"width_in":0.2,"width_out":0.25,"density":140,"contrast":1,"length_random":1},"links":[{"knob":"A","item":"size","to":1.7}]},
{"type":"streak","name":"横線","brightness":1.6,"size":2.8,"gradient":[[0,"#ffffff"],[0.15,"#e090ff"],[1,"#5010ff"]],"params":{"thickness":0.003,"taper":0.4,"falloff":3.2},"links":[{"knob":"B","item":"size","to":6}]},
{"type":"multi_glint","name":"火花","brightness":1.2,"size":1.1,"seed":83,"gradient":[[0,"#ffffff"],[1,"#c080ff"]],"params":{"points":26,"count":4,"thickness":0.05,"size_random":0.85},"links":[{"knob":"C","item":"size","to":2.4}]}
]})JSON" },
{ "ステージと夜", R"JSON({"schema":1,"name":"ステージのライト","tags":["紫","照明","玉ボケ"],"knob_names":["光の筋の長さ","横線の長さ","玉ボケの明るさ",""],"elements":[
{"type":"glow","name":"もや","brightness":0.3,"size":2.2,"gradient":[[0,"#ffc8f0"],[0.4,"#d050c0"],[1,"#401070"]],"params":{"core":0.12,"falloff":0.95}},
{"type":"glow","name":"芯","brightness":5,"size":0.55,"gradient":[[0,"#ffffff"],[1,"#ff90e0"]],"params":{"core":0.09,"falloff":1.6}},
{"type":"shimmer","name":"光の筋","brightness":0.9,"size":1.4,"seed":6,"gradient":[[0,"#ffe0f8"],[1,"#c040ff"]],"params":{"core":0.13,"falloff":1,"density":14,"contrast":0.85,"detail":0.45,"length_random":0.6},"links":[{"knob":"A","item":"size","to":3.2}]},
{"type":"streak","name":"横線","brightness":0.9,"size":2.8,"gradient":[[0,"#ffffff"],[0.2,"#ff90e8"],[1,"#6020ff"]],"params":{"thickness":0.0025,"taper":0.4,"falloff":4},"links":[{"knob":"B","item":"size","to":6}]},
{"type":"orbs","name":"玉ボケ","brightness":0.16,"size":2.6,"seed":14,"gradient":[[0,"#ff90e0"],[1,"#a060ff"]],"params":{"sides":6,"roundness":0.4,"count":120,"orb_size":0.11,"hue_random":0.5,"reach":0.5,"softness":0.08},"links":[{"knob":"C","item":"brightness","to":0.5}]},
{"type":"multi_iris","name":"ゴースト","brightness":0.08,"size":0.26,"position":1.4,"chroma":0.2,"seed":33,"gradient":[[0,"#c060ff"],[1,"#ff60c0"]],"params":{"sides":6,"roundness":0.3,"count":10,"range":2.2,"hue_random":0.35}}
]})JSON" },
{ "ステージと夜", R"JSON({"schema":1,"name":"車のヘッドライト","tags":["白","夜","横線","車"],"global":{"chroma":0.15},"elements":[
{"type":"glow","name":"芯","brightness":7,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#d8e8ff"]],"params":{"core":0.09,"falloff":1.6}},
{"type":"glow","name":"広い光","brightness":0.24,"size":2,"gradient":[[0,"#e0ecff"],[1,"#203058"]],"params":{"core":0.13,"falloff":0.95}},
{"type":"streak","name":"横線","brightness":1.2,"size":2.6,"gradient":[[0,"#ffffff"],[1,"#80a8ff"]],"params":{"thickness":0.005,"taper":0.6,"falloff":4}},
{"type":"glint","name":"斜めの光条","brightness":0.9,"size":0.8,"rotation":28,"gradient":[[0,"#ffffff"],[1,"#b0c8ff"]],"params":{"count":4,"thickness":0.014,"taper":1.4,"falloff":4.4,"length_random":0.15,"bright_random":0.2,"angle_random":0.1}},
{"type":"iris","name":"ゴースト","brightness":0.08,"size":0.18,"position":2,"chroma":0.3,"gradient":[[0,"#80a0ff"],[1,"#c0ffe0"]],"params":{"roundness":1,"softness":0.06,"fill":0.5,"edge":0.6,"outline":0.4}},
{"type":"iris","name":"中ほどのゴースト","brightness":0.07,"size":0.09,"position":1.4,"chroma":0.3,"gradient":[[0,"#ffd0a0"]],"params":{"roundness":1,"softness":0.08,"fill":0.6,"edge":0.5,"outline":0.3}}
]})JSON" },
{ "ステージと夜", R"JSON({"schema":1,"name":"街の灯り","tags":["暖色","夜","玉ボケ","街"],"global":{"saturation":1.1},"elements":[
{"type":"orbs","name":"大きな玉ボケ","brightness":0.35,"size":3,"seed":91,"gradient":[[0,"#ffb060"],[1,"#ff6080"]],"params":{"count":70,"orb_size":0.18,"hue_random":0.5,"reach":0.7,"softness":0.06,"edge":0.6,"outline":0.4}},
{"type":"orbs","name":"小さな玉ボケ","brightness":0.3,"size":3,"seed":92,"gradient":[[0,"#ffe0a0"],[1,"#80a0ff"]],"params":{"count":110,"orb_size":0.07,"hue_random":0.6,"reach":0.75,"softness":0.08}},
{"type":"glow","name":"芯","brightness":3,"size":0.45,"gradient":[[0,"#fff8e8"],[1,"#ffb060"]],"params":{"core":0.1,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.25,"size":2.2,"gradient":[[0,"#ffb060"],[1,"#401838"]],"params":{"core":0.14,"falloff":0.9}},
{"type":"glint","name":"光条","brightness":0.9,"size":0.7,"rotation":15,"gradient":[[0,"#fff4e0"],[1,"#ffb070"]],"params":{"count":6,"thickness":0.012,"taper":1.5,"falloff":4.4,"length_random":0,"bright_random":0,"angle_random":0}}
]})JSON" },
{ "ステージと夜", R"JSON({"schema":1,"name":"ネオン","tags":["桃色","水色","夜","帯"],"global":{"chroma":0.08,"saturation":1.15},"knob_names":["管の大きさ","横線の長さ","",""],"elements":[
{"type":"glow","name":"桃色の光","brightness":0.5,"size":1.8,"offset":[-0.06,0],"gradient":[[0,"#ff60c0"],[1,"#400040"]],"params":{"core":0.13,"falloff":1}},
{"type":"glow","name":"水色の光","brightness":0.45,"size":1.8,"offset":[0.06,0],"gradient":[[0,"#40e0ff"],[1,"#002050"]],"params":{"core":0.13,"falloff":1}},
{"type":"ring","name":"ネオン管","brightness":1.3,"size":0.6,"gradient":[[0,"#ff90e0"]],"params":{"thickness":0.02,"soft_in":0.03,"soft_out":0.03},"links":[{"knob":"A","item":"size","to":1.2}]},
{"type":"ring","name":"外側のネオン管","brightness":0.8,"size":0.78,"arc":250,"arc_feather":10,"arc_rotation":120,"gradient":[[0,"#60f0ff"]],"params":{"thickness":0.012,"soft_in":0.02,"soft_out":0.02},"links":[{"knob":"A","item":"size","to":1.56}]},
{"type":"streak","name":"横線","brightness":0.9,"size":2.8,"gradient":[[0,"#ffffff"],[0.2,"#ff70d0"],[1,"#40c0ff"]],"params":{"thickness":0.003,"taper":0.4,"falloff":3.4},"links":[{"knob":"B","item":"size","to":6}]},
{"type":"multi_iris","name":"ゴースト","brightness":0.08,"size":0.24,"position":1.4,"seed":94,"gradient":[[0,"#ff60c0"],[1,"#40d0ff"]],"params":{"sides":4,"roundness":0.15,"count":9,"range":2.2,"size_random":0.8,"bright_random":0.7,"hue_random":0.5,"edge":0.7,"outline":0.8}}
]})JSON" },
{ "虹ときらめき", R"JSON({"schema":1,"name":"虹のプリズム","tags":["虹","プリズム"],"knob_names":["虹の大きさ","光条の長さ","",""],"elements":[
{"type":"glow","name":"芯","brightness":4,"size":0.6,"gradient":[[0,"#ffffff"],[1,"#ffe8d0"]],"params":{"core":0.07,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.16,"size":2.4,"gradient":[[0,"#fff4e8"],[1,"#c0a0ff"]],"params":{"core":0.14,"falloff":0.9}},
{"type":"hoop","name":"大きな虹","brightness":0.35,"size":1.15,"spectrum":1,"seed":5,"params":{"width_in":0.04,"width_out":0.45,"density":600,"contrast":0.75,"length_random":0.85},"links":[{"knob":"A","item":"size","to":2.2}]},
{"type":"glint","name":"虹の光条","brightness":0.8,"size":1.2,"spectrum":0.85,"seed":10,"params":{"count":26,"thickness":0.018,"taper":1.2,"falloff":2.6,"length_random":0.6,"bright_random":0.6,"angle_random":0.8},"links":[{"knob":"B","item":"size","to":2.6}]},
{"type":"caustic","name":"虹の火線","brightness":0.25,"size":0.55,"position":2,"align":true,"spectrum":0.8,"chroma":0.4,"params":{"curve":0.6,"focus":0.5,"sharpness":0.7,"spread":0.25,"detail":0.3}},
{"type":"iris","name":"虹のゴースト","brightness":0.12,"size":0.3,"position":1.4,"chroma":0.8,"params":{"roundness":1,"softness":0.03,"fill":0.3,"edge":0.8,"outline":0.8}}
]})JSON" },
{ "虹ときらめき", R"JSON({"schema":1,"name":"星のきらめき","tags":["白","十字","軽い"],"elements":[
{"type":"glint","name":"十字","brightness":2.6,"size":1.1,"gradient":[[0,"#ffffff"],[1,"#cfe0ff"]],"params":{"count":4,"thickness":0.012,"taper":1.6,"falloff":5,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glint","name":"斜めの光条","brightness":1.2,"size":0.45,"rotation":45,"gradient":[[0,"#ffffff"],[1,"#c0d4ff"]],"params":{"count":4,"thickness":0.018,"taper":1.6,"falloff":4,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glow","name":"芯","brightness":4,"size":0.35,"gradient":[[0,"#ffffff"],[1,"#a8c4ff"]],"params":{"core":0.07,"falloff":1.7}}
]})JSON" },
{ "虹ときらめき", R"JSON({"schema":1,"name":"やわらかい光","tags":["白","暖色","軽い"],"elements":[
{"type":"glow","name":"光","brightness":2.4,"size":1.1,"gradient":[[0,"#ffffff"],[0.6,"#fff0d8"],[1,"#ffd8a8"]],"params":{"core":0.09,"falloff":1.3}},
{"type":"glow","name":"広がり","brightness":0.12,"size":2.8,"gradient":[[0,"#fff4e4"],[1,"#ffd0a0"]],"params":{"core":0.2,"falloff":0.9}}
]})JSON" },
{ "虹ときらめき", R"JSON({"schema":1,"name":"金の粉","tags":["金","粉","祝い","暖色"],"elements":[
{"type":"glow","name":"芯","brightness":3.5,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#ffd070"]],"params":{"core":0.08,"falloff":1.5}},
{"type":"glow","name":"広い光","brightness":0.25,"size":2.2,"gradient":[[0,"#ffd880"],[1,"#603008"]],"params":{"core":0.13,"falloff":0.95}},
{"type":"multi_glint","name":"大きな粒","brightness":1.6,"size":2,"seed":101,"gradient":[[0,"#fffbe0"],[1,"#ffc040"]],"params":{"points":60,"count":4,"thickness":0.05,"size_random":0.9,"bright_random":0.8}},
{"type":"sparkle","name":"細かい粉","brightness":1.8,"size":1.9,"seed":102,"gradient":[[0,"#fff0b0"],[1,"#ffb030"]],"params":{"count":420,"inner":0.05,"length":0.012,"thickness":0.0026,"falloff":1.8}},
{"type":"orbs","name":"ぼけた粒","brightness":0.14,"size":2.4,"seed":103,"gradient":[[0,"#ffe090"]],"params":{"count":60,"orb_size":0.05,"reach":0.5,"softness":0.15}}
]})JSON" },
{ "虹ときらめき", R"JSON({"schema":1,"name":"魔法のきらめき","tags":["桃色","水色","星","虹"],"elements":[
{"type":"glint","name":"長い十字","brightness":2.4,"size":1.4,"gradient":[[0,"#ffffff"],[1,"#ffb0f0"]],"params":{"count":4,"thickness":0.007,"taper":1.5,"falloff":4.6,"length_random":0,"bright_random":0,"angle_random":0}},
{"type":"glint","name":"虹の光条","brightness":0.7,"size":0.7,"rotation":45,"spectrum":0.7,"params":{"count":8,"thickness":0.014,"taper":1.4,"falloff":3.6,"length_random":0.2,"bright_random":0.2,"angle_random":0}},
{"type":"glow","name":"芯","brightness":4,"size":0.45,"gradient":[[0,"#ffffff"],[1,"#ffa0e8"]],"params":{"core":0.07,"falloff":1.6}},
{"type":"glow","name":"広い光","brightness":0.24,"size":1.9,"gradient":[[0,"#ffb0f0"],[0.5,"#80a0ff"],[1,"#201050"]],"params":{"core":0.13,"falloff":0.95}},
{"type":"multi_glint","name":"小さな星","brightness":1.4,"size":1.5,"seed":111,"gradient":[[0,"#ffffff"],[1,"#a0f0ff"]],"params":{"points":34,"count":4,"thickness":0.045,"size_random":0.85,"hue_random":0.5}},
{"type":"ring","name":"淡い虹の輪","brightness":0.035,"size":0.85,"spectrum":1,"params":{"thickness":0.02,"soft_in":0.08,"soft_out":0.08}}
]})JSON" },
{ "本物のレンズ", R"JSON({"schema":1,"name":"逆光のポートレート","tags":["レンズ","ゴースト","標準","暖色","逆光"],"global":{"chroma":0.1},"elements":[
{"type":"glow","name":"広い光","brightness":0.28,"size":2.8,"gradient":[[0,"#fff0dc"],[0.45,"#ffb878"],[1,"#7a3c28"]],"params":{"core":0.14,"falloff":0.85}},
{"type":"glow","name":"芯","brightness":5,"size":0.7,"gradient":[[0,"#ffffff"],[1,"#ffe4c0"]],"params":{"core":0.07,"falloff":1.5}},
{"type":"shimmer","name":"筋","brightness":0.45,"size":1.3,"seed":12,"gradient":[[0,"#fff4e4"],[1,"#ffb070"]],"params":{"core":0.12,"falloff":1,"density":26,"contrast":0.55,"detail":0.6,"length_random":0.5}},
{"type":"lens_ghosts","name":"標準レンズのゴースト","brightness":0.32,"chroma":0.2,"rotation":9,"seed":1,"gradient":[[0,"#ffe8cc"],[1,"#fff6ea"]],"params":{"lens":0,"stop":5.6,"count":18,"sides":9,"roundness":0.55,"even":0.45}}
]})JSON" },
{ "本物のレンズ", R"JSON({"schema":1,"name":"広角の太陽","tags":["レンズ","ゴースト","広角","太陽","青空"],"global":{"chroma":0.1},"knob_names":["光条の長さ","絞りを開く","",""],"elements":[
{"type":"glow","name":"広い光","brightness":0.24,"size":2,"gradient":[[0,"#ffffff"],[0.5,"#d0e4ff"],[1,"#3c68b8"]],"params":{"core":0.1,"falloff":0.95}},
{"type":"glow","name":"芯","brightness":7,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#fff4dc"]],"params":{"core":0.06,"falloff":1.6}},
{"type":"glint","name":"絞りの光条","brightness":1.7,"size":1,"rotation":5,"gradient":[[0,"#ffffff"],[1,"#fff0d8"]],"params":{"count":18,"thickness":0.011,"taper":1.5,"falloff":4.4,"length_random":0.12,"bright_random":0.12,"angle_random":0},"links":[{"knob":"A","item":"size","to":2.2}]},
{"type":"lens_ghosts","name":"広角レンズのゴースト","brightness":0.55,"chroma":0.3,"rotation":5,"seed":4,"params":{"lens":1,"stop":11,"count":34,"sides":9,"roundness":0.2,"even":0.55,"outline":0.6,"spread":1.15},"links":[{"knob":"B","item":"params.stop","to":2.8}]}
]})JSON" },
{ "本物のレンズ", R"JSON({"schema":1,"name":"望遠の夕日","tags":["レンズ","ゴースト","望遠","夕方","赤"],"global":{"chroma":0.12},"elements":[
{"type":"glow","name":"夕焼けの広がり","brightness":0.4,"size":3,"gradient":[[0,"#ffd090"],[0.4,"#ff7030"],[1,"#601830"]],"params":{"core":0.14,"falloff":0.8}},
{"type":"glow","name":"芯","brightness":5,"size":0.9,"gradient":[[0,"#fffce8"],[0.4,"#ffd080"],[1,"#ff7028"]],"params":{"core":0.09,"falloff":1.5}},
{"type":"lens_ghosts","name":"望遠レンズのゴースト","brightness":0.3,"chroma":0.2,"rotation":14,"seed":2,"gradient":[[0,"#ffe0b8"],[1,"#fff0dc"]],"params":{"lens":2,"stop":5.6,"count":16,"sides":8,"roundness":0.5,"even":0.45,"softness":0.06}}
]})JSON" },
{ "本物のレンズ", R"JSON({"schema":1,"name":"ズームレンズの舞台照明","tags":["レンズ","ゴースト","ズーム","青","舞台"],"global":{"chroma":0.1},"elements":[
{"type":"glow","name":"広い光","brightness":0.2,"size":2,"gradient":[[0,"#eaf2ff"],[0.5,"#7098f0"],[1,"#182860"]],"params":{"core":0.11,"falloff":0.95}},
{"type":"glow","name":"芯","brightness":6,"size":0.5,"gradient":[[0,"#ffffff"],[1,"#c8dcff"]],"params":{"core":0.07,"falloff":1.6}},
{"type":"glint","name":"光条","brightness":1.2,"size":0.9,"rotation":20,"gradient":[[0,"#ffffff"],[1,"#a8c4ff"]],"params":{"count":8,"thickness":0.012,"taper":1.5,"falloff":4.6,"length_random":0.05,"bright_random":0.05,"angle_random":0}},
{"type":"lens_ghosts","name":"ズームレンズのゴースト","brightness":0.2,"chroma":0.3,"rotation":20,"seed":5,"params":{"lens":3,"stop":4,"count":45,"sides":8,"roundness":0.15,"even":0.6,"outline":0.55}}
]})JSON" },
{ "本物のレンズ", R"JSON({"schema":1,"name":"コーティングの無い古いレンズ","tags":["レンズ","ゴースト","オールド","レトロ","暖色"],"global":{"saturation":0.9},"elements":[
{"type":"glow","name":"白っぽいもや","brightness":0.34,"size":3.4,"gradient":[[0,"#fff4dc"],[0.5,"#d8a070"],[1,"#5a4438"]],"params":{"core":0.18,"falloff":0.75}},
{"type":"glow","name":"芯","brightness":4,"size":0.7,"gradient":[[0,"#ffffff"],[1,"#ffe0b0"]],"params":{"core":0.1,"falloff":1.4}},
{"type":"ring","name":"虹の輪","brightness":0.025,"size":1.15,"spectrum":0.8,"gradient":[[0,"#ffe8c8"]],"params":{"thickness":0.02,"soft_in":0.05,"soft_out":0.06}},
{"type":"lens_ghosts","name":"古いレンズのゴースト","brightness":0.3,"chroma":0.25,"rotation":18,"seed":3,"gradient":[[0,"#ffe0b0"],[0.8,"#ffd8a8"],[1,"#ffc0d8"]],"params":{"lens":4,"stop":6.3,"count":14,"coating":0.25,"sides":5,"roundness":0.6,"even":0.5,"softness":0.08,"texture":0.25}}
]})JSON" }
};

std::vector<BuiltinPreset> make() {
	std::vector<BuiltinPreset> list;
	for (const Source& src : kSources) {
		FlareDef def;
		if (load_flare(src.json, &def).ok) list.push_back({ def.name, src.category, save_flare(def) });
	}
	return list;
}

} // namespace

const std::vector<BuiltinPreset>& builtin_presets() {
	static const std::vector<BuiltinPreset> list = make();
	return list;
}

} // namespace flare
