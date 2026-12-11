// ncp_safe_sprintf.h -- force-included into every translation unit (see
// proxy_d3d9.vcxproj ForcedIncludeFiles).
//
// WHY: this UCRT's sprintf_s FAILS FAST (0xC0000409) on overflow instead of
// truncating. That bug class has crashed every launch of the mod at least six
// times (2026-09-05, 09-13/14 x2, 09-16, 09-30, 10-01), each time because a
// log line's buffer was sized by eye and later outgrew itself. Widening the
// buffer again is not a fix -- it just resets the clock.
//
// STRUCTURAL FIX: every sprintf_s(buf, fmt, ...) call in this project (all 835
// use the array-template form) is redirected to a version that TRUNCATES
// (_TRUNCATE) and always NUL-terminates. A too-small buffer now loses the tail
// of a log line instead of killing the game.
#pragma once
#include <stdio.h>
#include <stdarg.h>

#ifdef __cplusplus
#include <stddef.h>
#include <string.h>

inline int ncp_vsprintf_trunc(char* buf, size_t n, const char* fmt, va_list ap)
{
    if (!buf || n == 0) return -1;
    _vsnprintf_s(buf, n, _TRUNCATE, fmt, ap); // -1 on truncation; buf still NUL-terminated
    return static_cast<int>(strlen(buf));
}

// Array form: sprintf_s(buf, fmt, ...) -- buffer size deduced at compile time.
template <size_t N>
inline int ncp_sprintf_s(char (&buf)[N], const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = ncp_vsprintf_trunc(buf, N, fmt, ap);
    va_end(ap);
    return r;
}

// Explicit-size form: sprintf_s(buf, size, fmt, ...).
inline int ncp_sprintf_s(char* buf, size_t n, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = ncp_vsprintf_trunc(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

// 2026-12-11: strcpy_s / strcat_s fail fast the same way on overflow (invalid-parameter handler, then abort), so
// they get the same treatment: truncate and always NUL-terminate. Return value is 0 or STRUNCATE (80).
template <size_t N>
inline int ncp_strcpy_s(char (&dst)[N], const char* src) { return strncpy_s(dst, N, src, _TRUNCATE); }
inline int ncp_strcpy_s(char* dst, size_t n, const char* src) { return strncpy_s(dst, n, src, _TRUNCATE); }
template <size_t N>
inline int ncp_strcat_s(char (&dst)[N], const char* src) { return strncat_s(dst, N, src, _TRUNCATE); }
inline int ncp_strcat_s(char* dst, size_t n, const char* src) { return strncat_s(dst, n, src, _TRUNCATE); }

#define sprintf_s ncp_sprintf_s
#define strcpy_s ncp_strcpy_s
#define strcat_s ncp_strcat_s
#endif
