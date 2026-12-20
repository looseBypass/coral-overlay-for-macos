#pragma once
#include <jni.h>
#include "input.h"

namespace Menu {
    void OnOpened();
    void OnClosed();

    bool IsCapturingKey();
    bool OnKey(int vk);

    bool UnloadRequested();
    void Reset();

    void Draw(JNIEnv* env, const Input::State& input);
}
