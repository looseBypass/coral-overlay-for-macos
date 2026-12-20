#pragma once
#include <cstdint>
#include "platform.h"

namespace Frame {
    void OnFrame(NativeWindow window, int width, int height);

    bool WaitStopped(uint32_t ms);
    bool WindowReleased();
    void Reset();
}
