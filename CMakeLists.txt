cmake_minimum_required(VERSION 3.21)
project(LuminousFlare LANGUAGES CXX)

# 出力: LuminousFlare.aux2(汎用プラグイン)
add_library(LuminousFlare SHARED
	src/plugin_main.cpp
	src/core/log.cpp
	src/editor/document.cpp
	src/editor/library.cpp
	src/flare/animate.cpp
	src/flare/react.cpp
	src/flare/sound.cpp
	src/host/audio.cpp
	src/flare/color.cpp
	src/flare/blur.cpp
	src/flare/entrance.cpp
	src/flare/json.cpp
	src/flare/layout.cpp
	src/flare/lens.cpp
	src/flare/model.cpp
	src/flare/presets.cpp
	src/flare/camera.cpp
	src/flare/source.cpp
	src/gpu/flare_renderer.cpp
	src/gpu/gpu_meter.cpp
	src/gpu/grid_sampler.cpp
	src/gpu/media.cpp
	src/gpu/scene_light.cpp
	src/gpu/state_guard.cpp
	src/host/capture.cpp
	src/host/edit.cpp
	src/host/filters.cpp
	src/host/lights.cpp
	src/host/media_cache.cpp
	src/window/browser.cpp
	src/window/dialogs.cpp
	src/window/editor.cpp
	src/window/graphics.cpp
	src/window/lens_view.cpp
	src/window/load_panel.cpp
	src/window/main_window.cpp
	src/window/theme.cpp
	src/window/widgets.cpp
)

# 編集ウィンドウの画面: Dear ImGui(third_party/imgui、MIT)。設定は src/window/imgui_config.h
add_library(imgui STATIC
	third_party/imgui/imgui.cpp
	third_party/imgui/imgui_draw.cpp
	third_party/imgui/imgui_tables.cpp
	third_party/imgui/imgui_widgets.cpp
	third_party/imgui/backends/imgui_impl_dx11.cpp
	third_party/imgui/backends/imgui_impl_win32.cpp
)
set_target_properties(imgui PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_features(imgui PUBLIC cxx_std_17)
target_include_directories(imgui SYSTEM PUBLIC third_party/imgui)
target_include_directories(imgui PRIVATE src)
target_compile_definitions(imgui PUBLIC "IMGUI_USER_CONFIG=\"window/imgui_config.h\"" PRIVATE UNICODE _UNICODE)
target_compile_options(imgui PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(imgui PUBLIC d3d11 d3dcompiler dwmapi imm32 user32 gdi32)

set_target_properties(LuminousFlare PROPERTIES
	OUTPUT_NAME "LuminousFlare"
	SUFFIX ".aux2"
	PREFIX ""
	# LuminousGlow と同じく CRT は静的リンク(配布時に VC++ ランタイムを要らなくする)
	MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

target_compile_features(LuminousFlare PRIVATE cxx_std_17)
target_include_directories(LuminousFlare PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/third_party/aviutl2_sdk/include/aviutl2_sdk
	${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_definitions(LuminousFlare PRIVATE UNICODE _UNICODE NOMINMAX)

if(MSVC)
	target_compile_options(LuminousFlare PRIVATE /utf-8 /W4 /permissive- /EHsc /Zi)
	target_link_options(LuminousFlare PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

target_link_libraries(LuminousFlare PRIVATE imgui d3d11 dxgi d3dcompiler ole32 shell32 uuid user32 gdi32 comdlg32)

# 試験(cmake -DFLARE_BUILD_TESTS=ON)。プラグインの利用には要らない
option(FLARE_BUILD_TESTS "試験プログラムを作る" OFF)
if(FLARE_BUILD_TESTS)
	enable_testing()
	set(FLARE_CORE src/flare/animate.cpp src/flare/blur.cpp src/flare/camera.cpp src/flare/color.cpp src/flare/entrance.cpp src/flare/json.cpp src/flare/layout.cpp src/flare/lens.cpp src/flare/model.cpp src/flare/presets.cpp src/flare/react.cpp src/flare/sound.cpp src/flare/source.cpp)
	add_executable(core_tests tests/core_tests.cpp ${FLARE_CORE} src/editor/document.cpp src/editor/library.cpp)
	add_executable(render_tests tests/render_tests.cpp ${FLARE_CORE} src/core/log.cpp src/gpu/flare_renderer.cpp src/gpu/gpu_meter.cpp src/gpu/grid_sampler.cpp src/gpu/media.cpp src/gpu/scene_light.cpp src/gpu/state_guard.cpp)
	foreach(t core_tests render_tests)
		target_compile_features(${t} PRIVATE cxx_std_17)
		target_include_directories(${t} PRIVATE src tests third_party/aviutl2_sdk/include/aviutl2_sdk)
		target_compile_definitions(${t} PRIVATE UNICODE _UNICODE NOMINMAX)
		target_compile_options(${t} PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
		target_link_libraries(${t} PRIVATE d3d11 dxgi d3dcompiler ole32 uuid user32)
		add_test(NAME ${t} COMMAND ${t})
	endforeach()
	add_executable(host_tests tests/host_tests.cpp ${FLARE_CORE})
	target_compile_features(host_tests PRIVATE cxx_std_17)
	target_include_directories(host_tests PRIVATE src tests third_party/aviutl2_sdk/include/aviutl2_sdk)
	target_compile_definitions(host_tests PRIVATE UNICODE _UNICODE NOMINMAX)
	target_compile_options(host_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
	target_link_libraries(host_tests PRIVATE d3d11 dxgi uuid user32 gdi32)
	add_test(NAME host_tests COMMAND host_tests $<TARGET_FILE:LuminousFlare>)
endif()
