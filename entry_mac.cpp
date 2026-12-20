#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include "config.h"
#include "frame.h"
#include "game.h"
#include "input.h"
#include "java.h"
#include "logger.h"
#include "platform.h"
#include "render_hook.h"

namespace {
    std::atomic<bool> g_running{ false };

    void Worker() {
        Frame::Reset();
        Log("[coral] Coral Overlay caricato (macOS)");

        JNIEnv* env = nullptr;
        for (int attempt = 0; attempt < 60 && !(env = Java::Attach()); ++attempt) {
            Platform::SleepMs(500);
        }
        if (!env) {
            g_running = false;
            return;
        }

        Config::Load();
        Game::Status status;
        bool waiting = false;
        while ((status = Game::Init(env)) == Game::Status::NotLoaded) {
            if (!waiting) Log("[coral] il gioco non e' ancora pronto, aspetto");
            waiting = true;
            Platform::SleepMs(2000);
        }
        Java::Detach();
        if (status == Game::Status::Unsupported) {
            Log("[coral] versione non supportata: funziona con 1.7.10, 1.8.9 e dalla 1.14.4 in poi");
            g_running = false;
            return;
        }

        do RenderHook::Install(); while (!Frame::WaitStopped(2000));

        const bool free = RenderHook::Uninstall() && Frame::WindowReleased();
        while (free && Input::Busy()) Platform::SleepMs(50);
        if (!free) {
            Log("[coral] overlay spento, ma un altro programma usa i suoi agganci");
        } else {
            Log("[coral] overlay tolto");
        }
        g_running = false;
    }

    void StartWorkerOnce() {
        if (g_running.exchange(true)) {
            Log("[coral] Coral Overlay e' gia' attivo");
            return;
        }
        std::thread(Worker).detach();
    }

    void JNICALL OnVmInit(jvmtiEnv* jvmtiEnv, JNIEnv*, jthread) {
        if (jvmtiEnv) {
            jvmtiEnv->SetEventNotificationMode(JVMTI_DISABLE, JVMTI_EVENT_VM_INIT, nullptr);
            jvmtiEnv->DisposeEnvironment();
        }
        StartWorkerOnce();
    }
}

extern "C" JNIEXPORT jint JNICALL Agent_OnLoad(JavaVM* vm, char*, void*) {
    Java::vm = vm;
    jvmtiEnv* bootJvmti = nullptr;
    if (!vm || vm->GetEnv(reinterpret_cast<void**>(&bootJvmti), JVMTI_VERSION_1_2) != JNI_OK || !bootJvmti) {
        Log("[coral] Agent_OnLoad: JVMTI non disponibile");
        return JNI_OK;
    }

    jvmtiPhase phase = JVMTI_PHASE_ONLOAD;
    bootJvmti->GetPhase(&phase);
    if (phase == JVMTI_PHASE_LIVE) {
        bootJvmti->DisposeEnvironment();
        StartWorkerOnce();
        return JNI_OK;
    }

    jvmtiEventCallbacks callbacks{};
    callbacks.VMInit = &OnVmInit;
    if (bootJvmti->SetEventCallbacks(&callbacks, sizeof(callbacks)) == JVMTI_ERROR_NONE &&
        bootJvmti->SetEventNotificationMode(JVMTI_ENABLE, JVMTI_EVENT_VM_INIT, nullptr) == JVMTI_ERROR_NONE) {
        return JNI_OK;
    }

    bootJvmti->DisposeEnvironment();
    StartWorkerOnce();
    return JNI_OK;
}

extern "C" JNIEXPORT jint JNICALL Agent_OnAttach(JavaVM* vm, char*, void*) {
    Java::vm = vm;
    StartWorkerOnce();
    return JNI_OK;
}

extern "C" JNIEXPORT void JNICALL Agent_OnUnload(JavaVM*) {}

__attribute__((constructor))
static void OnDylibConstructor() {
    const char* inserted = std::getenv("DYLD_INSERT_LIBRARIES");
    if (!inserted) return;
    if (std::strstr(inserted, "CoralOverlay") || std::strstr(inserted, "coraloverlay")) {
        StartWorkerOnce();
    }
}
