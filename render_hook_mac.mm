#define GL_SILENCE_DEPRECATION 1
#import <Cocoa/Cocoa.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl.h>
#import <objc/runtime.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include "render_hook.h"
#include "draw.h"
#include "frame.h"
#include "input.h"
#include "java.h"
#include "logger.h"
#include "platform.h"
#include "slipstream_class.h"

namespace RenderHook {
    namespace {
        using FlushBufferFn = void(*)(NSOpenGLContext*, SEL);
        std::atomic<FlushBufferFn> g_original{ nullptr };
        std::atomic<FlushBufferFn> g_sdlOriginal{ nullptr };
        std::atomic<bool> g_installed{ false };
        std::atomic<int> g_inside{ 0 };
        std::atomic<bool> g_loggedFirst{ false };
        std::atomic<bool> g_loggedSlipstream{ false };

        // Cached surface metrics for off-main-thread render calls.
        std::atomic<void*> g_cachedView{ nullptr };
        std::atomic<bool> g_cachedVisible{ false };
        std::atomic<bool> g_cachedHasCtxView{ false };
        std::atomic<int> g_cachedFbW{ 0 }, g_cachedFbH{ 0 };
        std::atomic<uint64_t> g_lastMetricRefresh{ 0 };
        std::atomic<bool> g_refreshPending{ false };

        // Slipstream GlPresenter hook state (for OneClient GLA + Slipstream).
        std::mutex g_slipMutex;
        jclass g_slipPresClass = nullptr;
        jfieldID g_slipPresField = nullptr;
        jclass g_slipWrapperClass = nullptr;
        jobject g_slipOriginal = nullptr;
        jobject g_slipWrapper = nullptr;
        std::atomic<bool> g_slipHooked{ false };

        NSWindow* FindVisibleGameWindow() {
            NSWindow* win = [NSApp keyWindow] ?: [NSApp mainWindow];
            if (win && [win isVisible] && [win contentView]) return win;
            for (NSWindow* candidate in [NSApp windows]) {
                if (![candidate isVisible]) continue;
                NSView* cv = [candidate contentView];
                if (!cv) continue;
                const NSRect b = [cv bounds];
                if (b.size.width >= 64 && b.size.height >= 64) return candidate;
            }
            return nil;
        }

        bool QueryViewMetricsOnMain(NSOpenGLContext* ctx, void*& outView, int& outFbW, int& outFbH, bool& outHasCtxView) {
            NSView* ctxView = nil;
            if (ctx) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                ctxView = [ctx view];
#pragma clang diagnostic pop
            }
            outHasCtxView = ctxView != nil;
            NSView* view = ctxView;
            if (!view) {
                NSWindow* win = FindVisibleGameWindow();
                view = [win contentView];
            }
            NSWindow* win = [view window];
            if (!view || !win || ![win isVisible]) return false;

            const NSRect bounds = [view bounds];
            if (bounds.size.width < 64 || bounds.size.height < 64) return false;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            const BOOL hiRes = [view respondsToSelector:@selector(wantsBestResolutionOpenGLSurface)] &&
                               [view wantsBestResolutionOpenGLSurface];
#pragma clang diagnostic pop
            const NSRect surface = (outHasCtxView && !hiRes) ? bounds : [view convertRectToBacking:bounds];
            outFbW = static_cast<int>(std::lround(surface.size.width));
            outFbH = static_cast<int>(std::lround(surface.size.height));
            outView = (__bridge void*)view;
            Input::UpdateSurfaceSize(outView, static_cast<float>(bounds.size.width),
                static_cast<float>(bounds.size.height), outFbW, outFbH);
            return outFbW >= 64 && outFbH >= 64;
        }

        bool ResolveContextSurface(NSOpenGLContext* ctx, void*& outView, int& outFbW, int& outFbH, bool& outHasCtxView) {
            if ([NSThread isMainThread]) {
                return QueryViewMetricsOnMain(ctx, outView, outFbW, outFbH, outHasCtxView);
            }
            const uint64_t now = Platform::NowMs();
            if ((now - g_lastMetricRefresh.load() > 100 || !g_cachedView.load()) && !g_refreshPending.exchange(true)) {
                if (ctx) [ctx retain];
                dispatch_async(dispatch_get_main_queue(), ^{
                    void* v = nullptr;
                    int w = 0, h = 0;
                    bool hasCtxView = false;
                    const bool ok = QueryViewMetricsOnMain(ctx, v, w, h, hasCtxView);
                    g_cachedView = ok ? v : nullptr;
                    g_cachedVisible = ok;
                    g_cachedHasCtxView = hasCtxView;
                    g_cachedFbW = w;
                    g_cachedFbH = h;
                    g_lastMetricRefresh = Platform::NowMs();
                    g_refreshPending = false;
                    if (ctx) [ctx release];
                });
            }
            if (!g_cachedVisible.load()) return false;
            outView = g_cachedView.load();
            outFbW = g_cachedFbW.load();
            outFbH = g_cachedFbH.load();
            outHasCtxView = g_cachedHasCtxView.load();
            return outView && outFbW >= 64 && outFbH >= 64;
        }

        void RunOverlayHook(NSOpenGLContext* self) {
            static thread_local bool inside = false;
            if (inside || !g_installed.load()) return;
            inside = true;
            @autoreleasepool {
                const bool ctxMatch = self && CGLGetCurrentContext() == [self CGLContextObj];
                void* view = nullptr;
                int fbW = 0, fbH = 0;
                bool hasCtxView = false;
                const bool resolved = ctxMatch && ResolveContextSurface(self, view, fbW, fbH, hasCtxView);

                GLint vp[4] = {};
                GLint fbo = 0;
                if (ctxMatch) {
                    glGetIntegerv(GL_VIEWPORT, vp);
                    glGetIntegerv(0x8CA6 /* GL_FRAMEBUFFER_BINDING */, &fbo);
                }

                if (!g_loggedFirst.exchange(true)) {
                    Log("[render] primo flushBuffer: main=" + std::to_string([NSThread isMainThread] ? 1 : 0) +
                        " ctxMatch=" + std::to_string(ctxMatch ? 1 : 0) +
                        " resolved=" + std::to_string(resolved ? 1 : 0) +
                        " hasCtxView=" + std::to_string(hasCtxView ? 1 : 0) +
                        " fbo=" + std::to_string(fbo) +
                        " vp=" + std::to_string(vp[2]) + "x" + std::to_string(vp[3]) +
                        " fb=" + std::to_string(fbW) + "x" + std::to_string(fbH) +
                        " env=" + std::to_string(Java::CurrentEnv() != nullptr ? 1 : 0));
                }

                if (resolved) {
                    const bool preserveFbo = !hasCtxView && fbo != 0;
                    Draw::SetTargetFramebuffer(preserveFbo ? -1 : 0);
                    if (preserveFbo && vp[2] >= 64 && vp[3] >= 64) {
                        fbW = vp[2];
                        fbH = vp[3];
                        Input::UpdateSurfaceSize(view, 0, 0, fbW, fbH);
                    }
                    Frame::OnFrame(view, fbW, fbH);
                }
            }
            inside = false;
        }

        void HookedFlushBuffer(NSOpenGLContext* self, SEL _cmd) {
            ++g_inside;
            RunOverlayHook(self);
            const FlushBufferFn orig = g_original.load();
            if (orig) orig(self, _cmd);
            --g_inside;
        }

        void HookedSdlFlushBuffer(NSOpenGLContext* self, SEL _cmd) {
            ++g_inside;
            RunOverlayHook(self);
            const FlushBufferFn orig = g_sdlOriginal.load();
            if (orig) orig(self, _cmd);
            --g_inside;
        }

        void JNICALL OnSlipstreamPresent(JNIEnv*, jclass, jint fbo, jint w, jint h) {
            static thread_local bool inside = false;
            ++g_inside;
            if (!inside && g_installed.load() && w >= 64 && h >= 64) {
                inside = true;
                @autoreleasepool {
                    void* view = nullptr;
                    int dummyW = 0, dummyH = 0;
                    bool hasCtxView = false;
                    if (ResolveContextSurface(nil, view, dummyW, dummyH, hasCtxView) && view) {
                        if (!g_loggedSlipstream.exchange(true)) {
                            Log("[render] primo frame Slipstream: fbo=" + std::to_string(fbo) +
                                " size=" + std::to_string(w) + "x" + std::to_string(h));
                        }
                        Input::UpdateSurfaceSize(view, 0, 0, w, h);
                        Draw::SetTargetFramebuffer(static_cast<int>(fbo));
                        Frame::OnFrame(view, static_cast<int>(w), static_cast<int>(h));
                    }
                }
                inside = false;
            }
            --g_inside;
        }

        void TryHookSlipstream() {
            if (g_slipHooked.load() || !Java::vm || !Java::jvmti) return;
            JNIEnv* env = nullptr;
            bool attachedHere = false;
            const jint envRes = Java::vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
            if (envRes == JNI_EDETACHED) {
                if (Java::vm->AttachCurrentThreadAsDaemon(reinterpret_cast<void**>(&env), nullptr) != JNI_OK || !env) return;
                attachedHere = true;
            } else if (envRes != JNI_OK || !env) {
                return;
            }

            if (env->PushLocalFrame(32) == JNI_OK) {
                jint count = 0;
                jclass* classes = nullptr;
                jclass presClass = nullptr;
                jclass ifaceClass = nullptr;
                if (Java::jvmti->GetLoadedClasses(&count, &classes) == JVMTI_ERROR_NONE && classes) {
                    for (jint i = 0; i < count; ++i) {
                        char* sig = nullptr;
                        bool keep = false;
                        if (Java::jvmti->GetClassSignature(classes[i], &sig, nullptr) == JVMTI_ERROR_NONE && sig) {
                            if (!presClass && std::strncmp(sig, "Ldev/rdh/slipstream/", 20) == 0 &&
                                std::strstr(sig, "/Presentation;") != nullptr) {
                                presClass = classes[i];
                                keep = true;
                            } else if (!ifaceClass && std::strcmp(sig, "Ldev/rdh/slipstream/GlPresenter;") == 0) {
                                ifaceClass = classes[i];
                                keep = true;
                            }
                        }
                        if (sig) Java::jvmti->Deallocate(reinterpret_cast<unsigned char*>(sig));
                        if (!keep) env->DeleteLocalRef(classes[i]);
                    }
                    Java::jvmti->Deallocate(reinterpret_cast<unsigned char*>(classes));
                }

                if (presClass && ifaceClass) {
                    jfieldID field = env->GetStaticFieldID(presClass, "presenter", "Ldev/rdh/slipstream/GlPresenter;");
                    if (!Java::ClearException(env) && field) {
                        jobject current = env->GetStaticObjectField(presClass, field);
                        if (!Java::ClearException(env) && current) {
                            std::lock_guard<std::mutex> lock(g_slipMutex);
                            if (!g_slipHooked.load()) {
                                jclass classCls = env->FindClass("java/lang/Class");
                                jobject loader = env->CallObjectMethod(ifaceClass,
                                    env->GetMethodID(classCls, "getClassLoader", "()Ljava/lang/ClassLoader;"));
                                Java::ClearException(env);

                                jclass wrapperCls = g_slipWrapperClass;
                                if (!wrapperCls) {
                                    const std::string bytes = SlipstreamPresenterClassBytes();
                                    jclass defined = env->DefineClass("CoralSlipstreamPresenter", loader,
                                        reinterpret_cast<const jbyte*>(bytes.data()), static_cast<jsize>(bytes.size()));
                                    if (Java::ClearException(env) || !defined) {
                                        jmethodID forName = env->GetStaticMethodID(classCls, "forName",
                                            "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;");
                                        defined = static_cast<jclass>(env->CallStaticObjectMethod(classCls, forName,
                                            env->NewStringUTF("CoralSlipstreamPresenter"), JNI_TRUE, loader));
                                        if (Java::ClearException(env)) defined = nullptr;
                                    }
                                    if (defined) {
                                        JNINativeMethod nativeMethod{
                                            const_cast<char*>("onPresent"),
                                            const_cast<char*>("(III)V"),
                                            reinterpret_cast<void*>(&OnSlipstreamPresent)
                                        };
                                        if (env->RegisterNatives(defined, &nativeMethod, 1) == JNI_OK) {
                                            g_slipWrapperClass = static_cast<jclass>(env->NewGlobalRef(defined));
                                            wrapperCls = g_slipWrapperClass;
                                        }
                                        Java::ClearException(env);
                                    }
                                }

                                if (wrapperCls && !env->IsInstanceOf(current, wrapperCls)) {
                                    jmethodID ctor = env->GetMethodID(wrapperCls, "<init>", "(Ldev/rdh/slipstream/GlPresenter;)V");
                                    jobject wrapped = ctor ? env->NewObject(wrapperCls, ctor, current) : nullptr;
                                    if (!Java::ClearException(env) && wrapped) {
                                        g_slipPresClass = static_cast<jclass>(env->NewGlobalRef(presClass));
                                        g_slipPresField = field;
                                        g_slipOriginal = env->NewGlobalRef(current);
                                        g_slipWrapper = env->NewGlobalRef(wrapped);
                                        env->SetStaticObjectField(presClass, field, wrapped);
                                        Java::ClearException(env);
                                        g_loggedSlipstream = false;
                                        g_slipHooked = true;
                                        Log("[render] agganciato Slipstream GlPresenter");
                                    }
                                }
                            }
                        }
                    }
                }
                Java::ClearException(env);
                env->PopLocalFrame(nullptr);
            }

            if (attachedHere) Java::vm->DetachCurrentThread();
        }

        void UnhookSlipstream() {
            std::lock_guard<std::mutex> lock(g_slipMutex);
            if (!g_slipHooked.exchange(false)) return;
            JNIEnv* env = nullptr;
            bool attachedHere = false;
            if (Java::vm) {
                const jint envRes = Java::vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
                if (envRes == JNI_EDETACHED) {
                    if (Java::vm->AttachCurrentThreadAsDaemon(reinterpret_cast<void**>(&env), nullptr) == JNI_OK && env) {
                        attachedHere = true;
                    }
                }
            }
            if (env) {
                if (g_slipPresClass && g_slipPresField && g_slipOriginal && g_slipWrapper) {
                    jobject current = env->GetStaticObjectField(g_slipPresClass, g_slipPresField);
                    if (!Java::ClearException(env) && current && env->IsSameObject(current, g_slipWrapper)) {
                        env->SetStaticObjectField(g_slipPresClass, g_slipPresField, g_slipOriginal);
                    }
                    if (current) env->DeleteLocalRef(current);
                    Java::ClearException(env);
                }
                if (g_slipPresClass) { env->DeleteGlobalRef(g_slipPresClass); g_slipPresClass = nullptr; }
                if (g_slipOriginal) { env->DeleteGlobalRef(g_slipOriginal); g_slipOriginal = nullptr; }
                if (g_slipWrapper) { env->DeleteGlobalRef(g_slipWrapper); g_slipWrapper = nullptr; }
                g_slipPresField = nullptr;
            }
            if (attachedHere) Java::vm->DetachCurrentThread();
        }
    }

    bool Install() {
        SEL sel = sel_registerName("flushBuffer");
        Class baseCls = objc_getClass("NSOpenGLContext");
        Method baseMethod = baseCls ? class_getInstanceMethod(baseCls, sel) : nullptr;
        if (!baseMethod) return false;

        if (!g_installed.load()) {
            const IMP current = method_getImplementation(baseMethod);
            if (current != reinterpret_cast<IMP>(&HookedFlushBuffer)) {
                const IMP prev = method_setImplementation(baseMethod, reinterpret_cast<IMP>(&HookedFlushBuffer));
                if (!prev) return false;
                g_original = reinterpret_cast<FlushBufferFn>(prev);
                Log("[render] agganciato -[NSOpenGLContext flushBuffer]");
            }
            g_loggedFirst = false;
            g_installed = true;
        }

        // Also hook SDL3OpenGLContext if loaded (e.g. Pylon/SDL3), in case it overrides flushBuffer.
        if (!g_sdlOriginal.load()) {
            Class sdlCls = objc_getClass("SDL3OpenGLContext");
            Method sdlMethod = sdlCls ? class_getInstanceMethod(sdlCls, sel) : nullptr;
            if (sdlMethod && sdlMethod != baseMethod) {
                const IMP current = method_getImplementation(sdlMethod);
                if (current != reinterpret_cast<IMP>(&HookedSdlFlushBuffer) &&
                    current != reinterpret_cast<IMP>(&HookedFlushBuffer)) {
                    const IMP prev = method_setImplementation(sdlMethod, reinterpret_cast<IMP>(&HookedSdlFlushBuffer));
                    if (prev) {
                        g_sdlOriginal = reinterpret_cast<FlushBufferFn>(prev);
                        Log("[render] agganciato -[SDL3OpenGLContext flushBuffer]");
                    }
                }
            }
        }

        TryHookSlipstream();
        return true;
    }

    bool Uninstall() {
        g_installed = false;
        UnhookSlipstream();
        SEL sel = sel_registerName("flushBuffer");
        bool clean = true;
        if (Class sdlCls = objc_getClass("SDL3OpenGLContext")) {
            Method sdlMethod = class_getInstanceMethod(sdlCls, sel);
            const FlushBufferFn orig = g_sdlOriginal.exchange(nullptr);
            if (sdlMethod && orig) {
                if (method_getImplementation(sdlMethod) == reinterpret_cast<IMP>(&HookedSdlFlushBuffer)) {
                    method_setImplementation(sdlMethod, reinterpret_cast<IMP>(orig));
                } else {
                    clean = false;
                }
            }
        }
        if (Class baseCls = objc_getClass("NSOpenGLContext")) {
            Method baseMethod = class_getInstanceMethod(baseCls, sel);
            const FlushBufferFn orig = g_original.load();
            if (baseMethod && orig && method_getImplementation(baseMethod) == reinterpret_cast<IMP>(&HookedFlushBuffer)) {
                method_setImplementation(baseMethod, reinterpret_cast<IMP>(orig));
            } else {
                clean = false;
            }
        }
        while (g_inside.load() > 0) Platform::SleepMs(50);
        g_cachedView = nullptr;
        g_cachedVisible = false;
        return clean;
    }
}
