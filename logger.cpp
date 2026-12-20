#ifdef _WIN32
#include <windows.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include "logger.h"
#include "platform.h"

std::string DataFile(const char* name) {
#ifdef _WIN32
    const char* base = std::getenv("LOCALAPPDATA");
    const std::string dir = std::string(base ? base : ".") + "\\CoralOverlay";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\" + name;
#else
    const char* home = std::getenv("HOME");
    const std::string dir = (home && *home)
        ? std::string(home) + "/Library/Application Support/CoralOverlay"
        : std::string("./CoralOverlay");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir + "/" + name;
#endif
}

void Log(const std::string& line) {
#ifdef _WIN32
    OutputDebugStringA((line + "\n").c_str());
#endif
    FILE* f = Platform::OpenFile(DataFile("overlay.log").c_str(), "a");
    if (!f) return;
    fprintf(f, "%s\n", line.c_str());
    fclose(f);
}
