#pragma once
#include <vector>
#include "platform.h"

namespace Input {
    enum class Mode {
        Ignore,
        Game,
        Menu,
    };
    void Attach(NativeWindow window);
    bool Detach();
    bool Busy();
    void SetMode(Mode mode, int overlayKey, bool capturing);

    struct State {
        float x = 0, y = 0;
        bool down = false;
        bool pressed = false;
        bool released = false;
        std::vector<int> keys;
    };
    State Take();
    void SyncMouse(NativeWindow window);
#ifdef __APPLE__
    void UpdateSurfaceSize(NativeWindow view, float boundsW, float boundsH, int fbW, int fbH);
#endif
}
