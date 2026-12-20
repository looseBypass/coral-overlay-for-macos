#pragma once
#include <jni.h>
#include <jvmti.h>

namespace Java {
    extern JavaVM* vm;
    extern jvmtiEnv* jvmti;

    JNIEnv* Attach();
    void Detach();
    void Release();

    JNIEnv* CurrentEnv();

    bool ClearException(JNIEnv* env);
}
