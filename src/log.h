#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <string>

// Appends to repatched_companion.log beside the game .exe; flushed per line so it survives crashes.
inline void Log(const char* fmt, ...) {
    static std::string path = [] {
        char p[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, p, MAX_PATH);
        std::string s = p;
        return s.substr(0, s.find_last_of("\\/") + 1) + "repatched_companion.log";
    }();
    FILE* f = std::fopen(path.c_str(), "a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    std::fprintf(f, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); std::vfprintf(f, fmt, a); va_end(a);
    std::fputc('\n', f);
    std::fclose(f);
}
