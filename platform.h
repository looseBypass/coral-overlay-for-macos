#pragma once
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>

#ifdef _WIN32
#include <windows.h>
using NativeWindow = HWND;
#else
using NativeWindow = void*;
#endif

namespace Platform {
    constexpr int kKeyEscape = 0x1B;
    constexpr int kKeyDecimal = 0x6E;
    constexpr int kKeyPeriod = 0xBE;

    inline uint64_t NowMs() {
        using namespace std::chrono;
        return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }

    inline void SleepMs(uint32_t ms) {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }

    inline FILE* OpenFile(const char* path, const char* mode) {
#ifdef _WIN32
        FILE* f = nullptr;
        return fopen_s(&f, path, mode) == 0 ? f : nullptr;
#else
        return std::fopen(path, mode);
#endif
    }
}
