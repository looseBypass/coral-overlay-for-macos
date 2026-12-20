#include "discord.h"
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#elif defined(__APPLE__)
#include <ApplicationServices/ApplicationServices.h>
#endif
#include <cstring>
#include <string>
#include <thread>
#include "logger.h"

namespace Discord {
    void Open() {
        std::thread([] {
#ifdef _WIN32
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            const auto code = reinterpret_cast<INT_PTR>(
                ShellExecuteW(nullptr, L"open", L"https://discord.gg/FmuA6Gy36y", nullptr, nullptr, SW_SHOWNORMAL));
            if (code <= 32) Log("[discord] browser non avviato (errore " + std::to_string(code) + ")");
            if (SUCCEEDED(com)) CoUninitialize();
#elif defined(__APPLE__)
            constexpr const char* kUrl = "https://discord.gg/FmuA6Gy36y";
            CFURLRef url = CFURLCreateWithBytes(kCFAllocatorDefault,
                reinterpret_cast<const UInt8*>(kUrl), static_cast<CFIndex>(std::strlen(kUrl)),
                kCFStringEncodingUTF8, nullptr);
            if (!url) {
                Log("[discord] URL non valido");
                return;
            }
            const OSStatus status = LSOpenCFURLRef(url, nullptr);
            CFRelease(url);
            if (status != noErr) Log("[discord] browser non avviato (errore " + std::to_string(status) + ")");
#endif
        }).detach();
    }
}
