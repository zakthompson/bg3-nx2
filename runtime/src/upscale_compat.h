// What the FidelityFX SDK uses of Microsoft's library; put before each of its files by tools/build_upscalers.sh
#pragma once
#include <cmath>
#include <codecvt>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <locale>
#include <string>
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#define sprintf_s snprintf
#define FFX_UNUSED(x) ((void)(x))
inline int wcscpy_s(wchar_t *to, size_t n, const wchar_t *from) {
    if (!n) return 1;
    wcsncpy(to, from, n - 1), to[n - 1] = 0;
    return 0;
}
inline int strcpy_s(char *to, size_t n, const char *from) { return snprintf(to, n, "%s", from) >= (int)n; }
template <size_t n> int wcscpy_s(wchar_t (&to)[n], const wchar_t *from) { return wcscpy_s(to, n, from); }
