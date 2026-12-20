#pragma once
#include <jni.h>
#include <string>
#include <vector>

namespace Game {
    enum class Status { Ready, NotLoaded, Unsupported };
    Status Init(JNIEnv* env);
    void Release(JNIEnv* env);

    enum class Screen { None, Chat, Menu, Other };
    Screen CurrentScreen(JNIEnv* env);

    void OpenMenu(JNIEnv* env);
    void CloseScreen(JNIEnv* env);

    struct Player {
        std::string name;
        std::string tabText, teamText;
    };
    std::vector<Player> OnlinePlayers(JNIEnv* env);
    std::string SelfName(JNIEnv* env);
}
