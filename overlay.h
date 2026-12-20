#pragma once
#include <jni.h>

namespace Overlay {
    void Toggle(JNIEnv* env);
    bool IsOpen();
    void Close();
    void Update(JNIEnv* env);

    struct Bounds {
        float x, y, w, h;
        bool Contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    };
    Bounds DrawTable(bool preview = false);
}
