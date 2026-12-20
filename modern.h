#pragma once
#include <jni.h>
#include <string>
#include <vector>
#include "game.h"

namespace Modern {
    enum class Result { NotModern, NotLoaded, Ready, Unsupported };
    Result Init(JNIEnv* env);
    void Release(JNIEnv* env);

    Game::Screen CurrentScreen(JNIEnv* env);
    void OpenMenu(JNIEnv* env);
    void CloseScreen(JNIEnv* env);
    std::vector<Game::Player> OnlinePlayers(JNIEnv* env);
    std::string SelfName(JNIEnv* env);

    std::string LegacyColor(int rgb);
    bool AtLeast(const std::string& version, int major, int minor, int patch);
}
