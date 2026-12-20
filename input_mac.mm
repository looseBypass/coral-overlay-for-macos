#define GL_SILENCE_DEPRECATION 1
#import <Cocoa/Cocoa.h>
#include <atomic>
#include <cmath>
#include <mutex>
#include "input.h"
#include "logger.h"

namespace Input {
    namespace {
        std::atomic<void*> g_targetView{ nullptr };
        std::atomic<float> g_boundsW{ 0 }, g_boundsH{ 0 };
        std::atomic<int> g_fbW{ 0 }, g_fbH{ 0 };

        std::atomic<Mode> g_mode{ Mode::Ignore };
        std::atomic<int> g_overlayKey{ 0 };
        std::atomic<bool> g_capturing{ false };

        std::mutex g_mutex;
        State g_state;

        std::mutex g_monitorMutex;
        id g_monitor = nil;
        std::atomic<bool> g_attached{ false };
        std::atomic<bool> g_installing{ false };
        std::atomic<int> g_inside{ 0 };

        bool IsOurs(int vk) {
            if (!vk) return false;
            switch (g_mode.load()) {
            case Mode::Game: return vk == Platform::kKeyPeriod || vk == Platform::kKeyDecimal || vk == g_overlayKey.load();
            case Mode::Menu: return g_capturing.load() || vk == Platform::kKeyPeriod || vk == Platform::kKeyDecimal;
            default:         return false;
            }
        }

        NSView* FindInViewTree(NSView* root, const void* wanted) {
            if (!root) return nil;
            if ((__bridge const void*)root == wanted) return root;
            for (NSView* sub in [root subviews]) {
                if (NSView* hit = FindInViewTree(sub, wanted)) return hit;
            }
            return nil;
        }

        // Must be called on the Cocoa main thread.
        NSView* ResolveLiveView() {
            const void* wanted = g_targetView.load();
            if (wanted) {
                for (NSWindow* win in [NSApp windows]) {
                    if (NSView* hit = FindInViewTree([win contentView], wanted)) return hit;
                }
            }
            NSWindow* fallback = [NSApp keyWindow] ?: [NSApp mainWindow];
            return [fallback contentView];
        }

        bool MapPointInView(NSView* view, NSPoint windowPoint, float& outX, float& outY, bool& outInside) {
            if (!view) return false;
            const NSRect bounds = [view bounds];
            if (bounds.size.width <= 0 || bounds.size.height <= 0) return false;
            const NSPoint pt = [view convertPoint:windowPoint fromView:nil];
            outInside = NSPointInRect(pt, bounds) != NO;

            const float yPt = [view isFlipped] ? static_cast<float>(pt.y)
                                               : static_cast<float>(bounds.size.height - pt.y);
            int fbW = g_fbW.load();
            int fbH = g_fbH.load();
            if (fbW <= 0 || fbH <= 0) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                const BOOL hiRes = [view respondsToSelector:@selector(wantsBestResolutionOpenGLSurface)] &&
                                   [view wantsBestResolutionOpenGLSurface];
#pragma clang diagnostic pop
                const NSRect surface = hiRes ? [view convertRectToBacking:bounds] : bounds;
                fbW = static_cast<int>(std::lround(surface.size.width));
                fbH = static_cast<int>(std::lround(surface.size.height));
            }
            const float sx = static_cast<float>(fbW) / static_cast<float>(bounds.size.width);
            const float sy = static_cast<float>(fbH) / static_cast<float>(bounds.size.height);
            outX = static_cast<float>(pt.x) * sx;
            outY = yPt * sy;
            return true;
        }

        int TranslateKey(NSEvent* event) {
            switch ([event keyCode]) {
            case 0x35: return Platform::kKeyEscape;
            case 0x41: return Platform::kKeyDecimal;
            case 0x7A: return 0x70; // F1
            case 0x78: return 0x71; // F2
            case 0x63: return 0x72; // F3
            case 0x76: return 0x73; // F4
            case 0x60: return 0x74; // F5
            case 0x61: return 0x75; // F6
            case 0x62: return 0x76; // F7
            case 0x64: return 0x77; // F8
            case 0x65: return 0x78; // F9
            case 0x6D: return 0x79; // F10
            case 0x67: return 0x7A; // F11
            case 0x6F: return 0x7B; // F12
            default: break;
            }

            NSString* chars = [event characters];
            if (chars && [chars isEqualToString:@"."]) return Platform::kKeyPeriod;

            NSString* raw = [event charactersIgnoringModifiers];
            if (raw && [raw length] == 1) {
                const unichar ch = [raw characterAtIndex:0];
                if (ch >= 'a' && ch <= 'z') return 'A' + static_cast<int>(ch - 'a');
                if (ch >= 'A' && ch <= 'Z') return static_cast<int>(ch);
                if (ch >= '0' && ch <= '9') return static_cast<int>(ch);
            }
            if ([event keyCode] == 0x2F && (!chars || [chars length] == 0)) return Platform::kKeyPeriod;
            return 0;
        }

        NSEvent* HandleEvent(NSEvent* event) {
            const Mode mode = g_mode.load();
            if (mode == Mode::Ignore) return event;

            NSView* view = ResolveLiveView();
            NSWindow* gameWindow = [view window];
            const NSEventType type = [event type];

            if (type == NSEventTypeKeyDown || type == NSEventTypeKeyUp) {
                if (gameWindow && [NSApp keyWindow] && [NSApp keyWindow] != gameWindow) return event;
                const NSEventModifierFlags mods = [event modifierFlags];
                if (mods & (NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagOption)) {
                    return event;
                }
                const int vk = TranslateKey(event);
                if (IsOurs(vk)) {
                    if (type == NSEventTypeKeyDown && ![event isARepeat]) {
                        std::lock_guard<std::mutex> lock(g_mutex);
                        g_state.keys.push_back(vk);
                    }
                    return nil;
                }
                return event;
            }

            const bool menu = mode == Mode::Menu;
            if (!menu) return event;

            NSWindow* eventWin = [event window];
            float px = 0, py = 0;
            bool inClient = false;
            bool hasCoords = false;
            if (view && (!eventWin || eventWin == gameWindow)) {
                NSPoint winPt = eventWin ? [event locationInWindow]
                                         : [gameWindow convertPointFromScreen:[NSEvent mouseLocation]];
                hasCoords = MapPointInView(view, winPt, px, py, inClient);
            }

            switch (type) {
            case NSEventTypeMouseMoved:
                if (hasCoords) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_state.x = px;
                    g_state.y = py;
                }
                break;

            case NSEventTypeLeftMouseDragged:
                if (hasCoords) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_state.x = px;
                    g_state.y = py;
                    if (g_state.down || inClient) return nil;
                }
                break;

            case NSEventTypeLeftMouseDown:
                if (hasCoords && (!eventWin || eventWin == gameWindow) && inClient) {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_state.x = px;
                    g_state.y = py;
                    g_state.down = g_state.pressed = true;
                    return nil;
                }
                break;

            case NSEventTypeLeftMouseUp: {
                bool consumed = false;
                {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    if (g_state.down) {
                        if (hasCoords) {
                            g_state.x = px;
                            g_state.y = py;
                        }
                        g_state.down = false;
                        g_state.released = true;
                        consumed = true;
                    }
                }
                if (consumed || (hasCoords && inClient)) return nil;
                break;
            }

            case NSEventTypeRightMouseDown:
            case NSEventTypeRightMouseUp:
            case NSEventTypeRightMouseDragged:
            case NSEventTypeOtherMouseDown:
            case NSEventTypeOtherMouseUp:
            case NSEventTypeOtherMouseDragged:
            case NSEventTypeScrollWheel:
                if (hasCoords && inClient) return nil;
                break;

            default:
                break;
            }
            return event;
        }

        void InstallMonitorOnMain() {
            std::lock_guard<std::mutex> lock(g_monitorMutex);
            if (g_monitor) {
                g_installing = false;
                return;
            }
            id monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskAny
                                                               handler:^NSEvent*(NSEvent* event) {
                ++g_inside;
                NSEvent* result = HandleEvent(event);
                --g_inside;
                return result;
            }];
            if (monitor) {
                g_monitor = [monitor retain];
                g_attached = true;
                Log("[input] finestra agganciata (Cocoa NSEvent)");
            }
            g_installing = false;
        }

        void SyncMouseOnMain() {
            NSView* view = ResolveLiveView();
            NSWindow* win = [view window];
            if (!view || !win) return;
            const NSPoint winPt = [win convertPointFromScreen:[NSEvent mouseLocation]];
            float px = 0, py = 0;
            bool inside = false;
            if (!MapPointInView(view, winPt, px, py, inside)) return;
            std::lock_guard<std::mutex> lock(g_mutex);
            g_state.x = px;
            g_state.y = py;
            g_state.down = g_state.pressed = g_state.released = false;
        }
    }

    void UpdateSurfaceSize(NativeWindow view, float boundsW, float boundsH, int fbW, int fbH) {
        g_targetView = view;
        g_boundsW = boundsW;
        g_boundsH = boundsH;
        g_fbW = fbW;
        g_fbH = fbH;
    }

    void Attach(NativeWindow window) {
        g_targetView = window;
        if (g_attached.load() || g_installing.exchange(true)) return;
        if ([NSThread isMainThread]) {
            InstallMonitorOnMain();
        } else {
            dispatch_async(dispatch_get_main_queue(), ^{
                InstallMonitorOnMain();
            });
        }
    }

    bool Detach() {
        g_mode = Mode::Ignore;
        g_attached = false;
        g_targetView = nullptr;
        auto removeBlock = ^{
            std::lock_guard<std::mutex> lock(g_monitorMutex);
            if (g_monitor) {
                [NSEvent removeMonitor:g_monitor];
                [g_monitor release];
                g_monitor = nil;
            }
        };
        if ([NSThread isMainThread]) {
            removeBlock();
        } else {
            dispatch_async(dispatch_get_main_queue(), removeBlock);
        }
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

    void SyncMouse(NativeWindow window) {
        g_targetView = window;
        if ([NSThread isMainThread]) {
            SyncMouseOnMain();
        } else {
            dispatch_async(dispatch_get_main_queue(), ^{
                SyncMouseOnMain();
            });
        }
    }
}
