#include <windows.h>
#include <psapi.h>
#include <atomic>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "render_hook.h"
#include "frame.h"
#include "logger.h"

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace RenderHook {
    namespace {
        using SwapBuffersFn = BOOL(WINAPI*)(HDC);
        std::atomic<SwapBuffersFn> g_original{ nullptr };
        std::map<void**, HMODULE> g_patched;
        std::atomic<int> g_inside{ 0 };

        BOOL WINAPI HookedSwapBuffers(HDC dc) {
            static thread_local bool inside = false;
            ++g_inside;
            if (!inside) {
                inside = true;
                const HWND hwnd = WindowFromDC(dc);
                RECT rect{};
                if (hwnd && IsWindowVisible(hwnd) && GetClientRect(hwnd, &rect)) {
                    Frame::OnFrame(hwnd, rect.right, rect.bottom);
                }
                inside = false;
            }
            const BOOL result = g_original.load()(dc);
            --g_inside;
            return result;
        }

        void** FindImport(HMODULE module) {
            auto* base = reinterpret_cast<unsigned char*>(module);
            auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
            auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
            const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
            if (!dir.VirtualAddress) return nullptr;
            for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
                if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "gdi32.dll") != 0 || !d->OriginalFirstThunk) continue;
                auto* name = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
                auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
                for (; name->u1.AddressOfData; ++name, ++slot) {
                    if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
                    auto* import = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData);
                    if (std::strcmp(import->Name, "SwapBuffers") == 0) return reinterpret_cast<void**>(&slot->u1.Function);
                }
            }
            return nullptr;
        }

        bool Write(void** slot, SwapBuffersFn value) {
            DWORD old = 0;
            if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
            *slot = reinterpret_cast<void*>(value);
            VirtualProtect(slot, sizeof(void*), old, &old);
            return true;
        }

        bool Patch(void** slot) {
            const auto current = reinterpret_cast<SwapBuffersFn>(*slot);
            SwapBuffersFn original = g_original.load();
            if (!original) g_original.store(original = current);
            if (current != original) return false;
            return Write(slot, &HookedSwapBuffers);
        }
    }

    bool Uninstall() {
        bool clean = true;
        for (const auto& [slot, module] : g_patched) {
            if (*slot == reinterpret_cast<void*>(&HookedSwapBuffers) && Write(slot, g_original.load())) FreeLibrary(module);
            else clean = false;
        }
        if (!clean) return false;
        do Sleep(300); while (g_inside.load() > 0);
        return true;
    }

    bool Install() {
        std::vector<HMODULE> modules(1024);
        DWORD bytes = 0;
        if (!EnumProcessModules(GetCurrentProcess(), modules.data(),
                static_cast<DWORD>(modules.size() * sizeof(HMODULE)), &bytes)) return !g_patched.empty();
        modules.resize((std::min)(modules.size(), static_cast<size_t>(bytes / sizeof(HMODULE))));

        char windows[MAX_PATH] = {};
        GetWindowsDirectoryA(windows, MAX_PATH);
        HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<const char*>(&HookedSwapBuffers), &self);

        for (HMODULE m : modules) {
            char path[MAX_PATH] = {};
            HMODULE pinned = nullptr;
            if (m == self || !GetModuleFileNameA(m, path, MAX_PATH) ||
                _strnicmp(path, windows, std::strlen(windows)) == 0 ||
                !GetModuleHandleExA(0, path, &pinned)) continue;
            void** slot = pinned == m ? FindImport(m) : nullptr;
            if (slot && !g_patched.count(slot) && Patch(slot)) {
                g_patched[slot] = pinned;
                Log(std::string("[render] agganciata ") + path);
                continue;
            }
            FreeLibrary(pinned);
        }
        return !g_patched.empty();
    }
}
