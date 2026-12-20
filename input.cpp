#include <windows.h>
#include <windowsx.h>
#include <atomic>
#include <mutex>
#include "input.h"
#include "logger.h"

namespace Input {
    namespace {
        HWND g_hwnd = nullptr;
        std::atomic<WNDPROC> g_original{ nullptr };
        bool g_unicode = true;

        std::atomic<Mode> g_mode{ Mode::Ignore };
        std::atomic<int> g_overlayKey{ 0 };
        std::atomic<bool> g_capturing{ false };

        std::mutex g_mutex;
        State g_state;

        UINT g_ping = 0;
        std::atomic<ULONGLONG> g_lastPong{ 0 };
        std::atomic<int> g_inside{ 0 };

        bool IsOurs(int vk) {
            switch (g_mode.load()) {
            case Mode::Game: return vk == VK_OEM_PERIOD || vk == VK_DECIMAL || vk == g_overlayKey.load();
            case Mode::Menu: return g_capturing.load() || vk == VK_OEM_PERIOD || vk == VK_DECIMAL;
            default:         return false;
            }
        }

        LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            if (msg == g_ping) {
                g_lastPong = GetTickCount64();
                return 0;
            }
            const bool menu = g_mode.load() == Mode::Menu;
            switch (msg) {
            case WM_KEYDOWN:
                if (IsOurs(static_cast<int>(wParam))) {
                    if (!(lParam & (1 << 30))) {
                        std::lock_guard<std::mutex> lock(g_mutex);
                        g_state.keys.push_back(static_cast<int>(wParam));
                    }
                    return 0;
                }
                break;
            case WM_MOUSEMOVE:
                if (menu) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_state.x = static_cast<float>(GET_X_LPARAM(lParam));
                    g_state.y = static_cast<float>(GET_Y_LPARAM(lParam));
                }
                break;
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                if (menu) {
                    SetCapture(hwnd);
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_state.x = static_cast<float>(GET_X_LPARAM(lParam));
                    g_state.y = static_cast<float>(GET_Y_LPARAM(lParam));
                    g_state.down = g_state.pressed = true;
                    return 0;
                }
                break;
            case WM_LBUTTONUP: {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_state.down) {
                    g_state.down = false;
                    g_state.released = true;
                    ReleaseCapture();
                }
                break;
            }
            case WM_RBUTTONDOWN:
            case WM_MBUTTONDOWN:
            case WM_MOUSEWHEEL:
                if (menu) return 0;
                break;
            }
            const WNDPROC original = g_original.load();
            if (!original) return DefWindowProcW(hwnd, msg, wParam, lParam);
            return g_unicode ? CallWindowProcW(original, hwnd, msg, wParam, lParam)
                : CallWindowProcA(original, hwnd, msg, wParam, lParam);
        }

        LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            ++g_inside;
            const LRESULT result = HandleMessage(hwnd, msg, wParam, lParam);
            --g_inside;
            return result;
        }

        void Hook(HWND hwnd) {
            g_unicode = IsWindowUnicode(hwnd) != FALSE;
            const LONG_PTR ours = reinterpret_cast<LONG_PTR>(&WindowProc);
            const LONG_PTR current = g_unicode ? GetWindowLongPtrW(hwnd, GWLP_WNDPROC) : GetWindowLongPtrA(hwnd, GWLP_WNDPROC);
            if (current == ours) return;
            g_original = reinterpret_cast<WNDPROC>(current);
            if (g_unicode) SetWindowLongPtrW(hwnd, GWLP_WNDPROC, ours);
            else SetWindowLongPtrA(hwnd, GWLP_WNDPROC, ours);
        }
    }

    void Attach(HWND hwnd) {
        const ULONGLONG now = GetTickCount64();
        static ULONGLONG lastPing = 0;
        if (hwnd != g_hwnd) {
            if (!g_ping) g_ping = RegisterWindowMessageA("CoralOverlayPing");
            Hook(hwnd);
            g_hwnd = hwnd;
            g_lastPong = now;
            lastPing = 0;
            Log("[input] finestra agganciata");
        } else if (now - g_lastPong > 5000) {
            Hook(hwnd);
            g_lastPong = now;
        }
        if (now - lastPing > 1000) {
            lastPing = now;
            PostMessageA(hwnd, g_ping, 0, 0);
        }
    }

    bool Detach() {
        g_mode = Mode::Ignore;
        if (GetCapture() == g_hwnd) ReleaseCapture();
        const HWND hwnd = g_hwnd;
        g_hwnd = nullptr;
        if (!hwnd || !IsWindow(hwnd)) return true;
        const LONG_PTR ours = reinterpret_cast<LONG_PTR>(&WindowProc), original = reinterpret_cast<LONG_PTR>(g_original.load());
        const LONG_PTR current = g_unicode ? GetWindowLongPtrW(hwnd, GWLP_WNDPROC) : GetWindowLongPtrA(hwnd, GWLP_WNDPROC);
        if (current != ours) return false;
        if (g_unicode) SetWindowLongPtrW(hwnd, GWLP_WNDPROC, original);
        else SetWindowLongPtrA(hwnd, GWLP_WNDPROC, original);
        return true;
    }

    bool Busy() { return g_inside.load() > 0; }

    void SetMode(Mode mode, int overlayKey, bool capturing) {
        g_overlayKey = overlayKey;
        g_capturing = capturing;
        g_mode = mode;
    }

    State Take() {
        std::lock_guard<std::mutex> lock(g_mutex);
        State out = g_state;
        g_state.pressed = g_state.released = false;
        g_state.keys.clear();
        return out;
    }

    void SyncMouse(HWND hwnd) {
        POINT p{};
        if (!GetCursorPos(&p) || !ScreenToClient(hwnd, &p)) return;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_state.x = static_cast<float>(p.x);
        g_state.y = static_cast<float>(p.y);
        g_state.down = g_state.pressed = g_state.released = false;
    }
}
