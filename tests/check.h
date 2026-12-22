#pragma once
#include <cmath>
#include <cstdio>

inline int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failed++; std::printf("NG %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_NEAR(a, b, eps) do { g_checks++; const double va = (a), vb = (b); if (!(std::fabs(va - vb) <= (eps))) { g_failed++; std::printf("NG %s:%d  %s=%g  %s=%g\n", __FILE__, __LINE__, #a, va, #b, vb); } } while (0)
inline int finish(const char* name) { std::printf("%s: %d checks, %d failed\n", name, g_checks, g_failed); return g_failed ? 1 : 0; }
