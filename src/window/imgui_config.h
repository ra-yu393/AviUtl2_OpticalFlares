#pragma once
// Dear ImGui の設定(third_party/imgui のソースは変えずに、ここで指定する)
#define IMGUI_DISABLE_OBSOLETE_FUNCTIONS
#define IMGUI_DISABLE_DEMO_WINDOWS
#define IMGUI_IMPL_WIN32_DISABLE_GAMEPAD

// 画面の作りに誤りがあっても本体ごと止めず、ログに出して続ける
namespace flare::ui { void imgui_assert_failed(const char* expression, const char* file, int line); }
#define IM_ASSERT(_EXPR) do { if (!(_EXPR)) ::flare::ui::imgui_assert_failed(#_EXPR, __FILE__, __LINE__); } while (0)
