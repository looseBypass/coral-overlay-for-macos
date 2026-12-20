#include <windows.h>
#include "config.h"
#include "frame.h"
#include "game.h"
#include "input.h"
#include "java.h"
#include "logger.h"
#include "render_hook.h"

static DWORD WINAPI Worker(LPVOID module) {
    Log("[coral] Coral Overlay caricato");
    JNIEnv* env = Java::Attach();
    if (!env) return 0;

    Config::Load();
    Game::Status status;
    bool waiting = false;
    while ((status = Game::Init(env)) == Game::Status::NotLoaded) {
        if (!waiting) Log("[coral] il gioco non e' ancora pronto, aspetto");
        waiting = true;
        Sleep(2000);
    }
    Java::Detach();
    if (status == Game::Status::Unsupported) {
        Log("[coral] versione non supportata: funziona con 1.7.10, 1.8.9 e dalla 1.14.4 in poi");
        return 0;
    }

    do RenderHook::Install(); while (!Frame::WaitStopped(2000));

    const bool free = RenderHook::Uninstall() && Frame::WindowReleased();
    while (free && Input::Busy()) Sleep(50);
    if (!free) {
        Log("[coral] overlay spento, ma un altro programma usa i suoi agganci: la DLL resta caricata");
        return 0;
    }
    Log("[coral] overlay tolto");
    Sleep(200);
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        if (HANDLE thread = CreateThread(nullptr, 0, Worker, module, 0, nullptr)) CloseHandle(thread);
    }
    return TRUE;
}
