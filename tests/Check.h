#pragma once

// Minimal checks: each failure prints its line; finish() prints the total and gives the exit code.

#include <cstdio>

inline int g_checks = 0;
inline int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                        \
    } while (0)

inline int finish(const char* name) {
    std::printf("%s %s: %d checks, %d failed\n", g_failures ? "FAIL" : "PASS", name, g_checks, g_failures);
    return g_failures ? 1 : 0;
}
