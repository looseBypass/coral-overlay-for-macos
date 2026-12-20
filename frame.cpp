#include "frame.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include "config.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "java.h"
#include "logger.h"
#include "menu.h"
#include "overlay.h"

namespace Frame {
    namespace {
        std::mutex g_stopMx;
        std::condition_variable g_stopCv;
        bool g_stopped = false;
        bool g_windowReleased = false;
        bool g_menuWasOpen = false;

        void Stop(JNIEnv* env) {
            Menu::OnClosed();
            Overlay::Close();
            Draw::Release();
            g_windowReleased = Input::Detach();
            Game::Release(env);
            Java::Release();
            {
                std::lock_guard<std::mutex> lock(g_stopMx);
                g_stopped = true;
            }
            g_stopCv.notify_all();
        }
    }

    bool WaitStopped(uint32_t ms) {
        std::unique_lock<std::mutex> lock(g_stopMx);
        if (ms == 0) return g_stopped;
        return g_stopCv.wait_for(lock, std::chrono::milliseconds(ms), [] { return g_stopped; });
    }

    bool WindowReleased() { return g_windowReleased; }

    void Reset() {
        {
            std::lock_guard<std::mutex> lock(g_stopMx);
            g_stopped = false;
            g_windowReleased = false;
        }
        g_menuWasOpen = false;
        Menu::Reset();
    }

    void OnFrame(NativeWindow window, int width, int height) {
        if (!window || width < 64 || height < 64 || WaitStopped(0)) return;
        JNIEnv* env = Java::CurrentEnv();
        if (!env || env->PushLocalFrame(32) != JNI_OK) return;

        Input::Attach(window);
        Game::Screen screen = Game::CurrentScreen(env);
        const Input::State input = Input::Take();

        for (int vk : input.keys) {
            if (screen == Game::Screen::Menu && Menu::OnKey(vk)) continue;
            if (vk == Platform::kKeyPeriod || vk == Platform::kKeyDecimal) {
                if (screen == Game::Screen::Menu) Game::CloseScreen(env);
                else if (screen == Game::Screen::None) Game::OpenMenu(env);
                screen = Game::CurrentScreen(env);
            } else if (vk == Config::Get().key && screen == Game::Screen::None) {
                Overlay::Toggle(env);
            }
        }

        const bool menuOpen = screen == Game::Screen::Menu;
        if (menuOpen && !g_menuWasOpen) {
            Input::SyncMouse(window);
            Menu::OnOpened();
        } else if (!menuOpen && g_menuWasOpen) {
            Menu::OnClosed();
        }

        Overlay::Update(env);

        const bool showTable = Overlay::IsOpen() && (screen == Game::Screen::None || screen == Game::Screen::Chat);
        if ((menuOpen || showTable) && Draw::Begin(width, height)) {
            if (menuOpen) Menu::Draw(env, g_menuWasOpen ? input : Input::State{});
            else Overlay::DrawTable();
            Draw::End();
        }
        g_menuWasOpen = menuOpen;

        if (Menu::UnloadRequested()) {
            Stop(env);
            Java::ClearException(env);
            env->PopLocalFrame(nullptr);
            return;
        }

        Input::SetMode(menuOpen ? Input::Mode::Menu : screen == Game::Screen::None ? Input::Mode::Game : Input::Mode::Ignore,
            Config::Get().key, menuOpen && Menu::IsCapturingKey());
        Java::ClearException(env);
        env->PopLocalFrame(nullptr);
    }
}
