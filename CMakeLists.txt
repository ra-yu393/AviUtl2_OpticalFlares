cmake_minimum_required(VERSION 3.21)
project(FlareProto LANGUAGES CXX)

# 出力: FlareProto.aux2(汎用プラグイン)
add_library(FlareProto SHARED
	src/plugin_main.cpp
	src/core/log.cpp
	src/gpu/flare_renderer.cpp
	src/gpu/state_guard.cpp
	src/host/filters.cpp
	src/host/edit_tests.cpp
	src/window/drag_source.cpp
	src/window/main_window.cpp
	src/window/preview.cpp
)

set_target_properties(FlareProto PROPERTIES
	OUTPUT_NAME "FlareProto"
	SUFFIX ".aux2"
	PREFIX ""
	# LuminousGlow と同じく CRT は静的リンク(配布時に VC++ ランタイムを要らなくする)
	MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

target_compile_features(FlareProto PRIVATE cxx_std_17)
target_include_directories(FlareProto PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/third_party/aviutl2_sdk/include/aviutl2_sdk
	${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_definitions(FlareProto PRIVATE UNICODE _UNICODE NOMINMAX)

if(MSVC)
	target_compile_options(FlareProto PRIVATE /utf-8 /W4 /permissive- /EHsc /Zi)
	target_link_options(FlareProto PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

target_link_libraries(FlareProto PRIVATE d3d11 dxgi d3dcompiler ole32 shell32 uuid user32 gdi32)
