#include <algorithm>
#include <cctype>
#include <cstring>
#include <regex>
#include "http.h"
#include "java.h"
#include "logger.h"
#include "mappings.h"
#include "modern.h"
#include "name_tag.h"
#include "screen_class.h"

namespace Modern {
    namespace {
        constexpr const char* kMinecraft = "net/minecraft/client/Minecraft";
        constexpr const char* kScreen = "net/minecraft/client/gui/screens/Screen";
        constexpr const char* kChat = "net/minecraft/client/gui/screens/ChatScreen";
        constexpr const char* kConnection = "net/minecraft/client/multiplayer/ClientPacketListener";
        constexpr const char* kPlayerInfo = "net/minecraft/client/multiplayer/PlayerInfo";
        constexpr const char* kUser = "net/minecraft/client/User";
        constexpr const char* kTeam = "net/minecraft/world/scores/PlayerTeam";
        constexpr const char* kComponent = "net/minecraft/network/chat/Component";
        constexpr const char* kMutable = "net/minecraft/network/chat/MutableComponent";
        constexpr const char* kTextComponent = "net/minecraft/network/chat/TextComponent";
        constexpr const char* kStyle = "net/minecraft/network/chat/Style";
        constexpr const char* kTextColor = "net/minecraft/network/chat/TextColor";
        constexpr const char* kFormatting = "net/minecraft/ChatFormatting";
        constexpr const char* kIntermediaryMinecraft = "net/minecraft/class_310";
        constexpr const char* kProfile = "com/mojang/authlib/GameProfile";
        constexpr const char* kMenuClassName = "CoralOverlayScreen";
        constexpr jint kStatic = 0x0008;
        constexpr const char* kSection = "\xC2\xA7";

        const std::vector<std::string> kOwners = { kMinecraft, kScreen, kConnection, kPlayerInfo, kUser, kTeam,
            kComponent, kStyle, kTextColor };

        constexpr unsigned kPalette[16] = { 0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
            0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF };
        constexpr const char* kFormatNames[16] = { "BLACK", "DARK_BLUE", "DARK_GREEN", "DARK_AQUA", "DARK_RED",
            "DARK_PURPLE", "GOLD", "GRAY", "DARK_GRAY", "BLUE", "GREEN", "AQUA", "RED", "LIGHT_PURPLE", "YELLOW", "WHITE" };

        std::string g_version;
        bool g_failed = false, g_mappings = false, g_intermediary = false;

        jclass g_minecraft = nullptr, g_chat = nullptr, g_menu = nullptr;
        jobject g_styleEmpty = nullptr, g_title = nullptr;
        jfieldID g_instance = nullptr, g_screen = nullptr;
        jmethodID g_setScreen = nullptr, g_connection = nullptr, g_players = nullptr, g_user = nullptr, g_userName = nullptr;
        jmethodID g_menuCtor = nullptr, g_profile = nullptr, g_profileName = nullptr, g_tabName = nullptr, g_team = nullptr;
        jmethodID g_prefix = nullptr, g_suffix = nullptr, g_teamColor = nullptr;
        jmethodID g_coloredString = nullptr, g_string = nullptr, g_flat = nullptr, g_style = nullptr;
        jmethodID g_styleColor = nullptr, g_colorValue = nullptr;
        jmethodID g_toArray = nullptr, g_toString = nullptr, g_enumName = nullptr;

        std::string Ref(const std::string& cls) { return "L" + cls + ";"; }
        std::string Dotted(std::string s) { std::replace(s.begin(), s.end(), '/', '.'); return s; }

        template <class T> void Free(T* p) { if (p) Java::jvmti->Deallocate(reinterpret_cast<unsigned char*>(p)); }

        std::string Str(JNIEnv* env, jstring s) {
            if (!s) return {};
            const char* c = env->GetStringUTFChars(s, nullptr);
            std::string out = c ? c : "";
            if (c) env->ReleaseStringUTFChars(s, c);
            return out;
        }

        std::vector<jclass> FindLoaded(JNIEnv* env, const std::vector<std::string>& names) {
            std::vector<jclass> out(names.size(), nullptr);
            jint count = 0;
            jclass* classes = nullptr;
            if (Java::jvmti->GetLoadedClasses(&count, &classes) != JVMTI_ERROR_NONE) return out;
            for (jint i = 0; i < count; ++i) {
                char* sig = nullptr;
                bool kept = false;
                if (Java::jvmti->GetClassSignature(classes[i], &sig, nullptr) == JVMTI_ERROR_NONE && sig) {
                    for (size_t n = 0; n < names.size(); ++n) {
                        if (!out[n] && Ref(names[n]) == sig) { out[n] = classes[i]; kept = true; break; }
                    }
                }
                Free(sig);
                if (!kept) env->DeleteLocalRef(classes[i]);
            }
            Free(classes);
            return out;
        }

        jobject LoaderOf(JNIEnv* env, jclass cls) {
            if (!cls) return nullptr;
            jclass classClass = env->FindClass("java/lang/Class");
            jobject loader = env->CallObjectMethod(cls, env->GetMethodID(classClass, "getClassLoader", "()Ljava/lang/ClassLoader;"));
            return Java::ClearException(env) ? nullptr : loader;
        }

        jclass ForName(JNIEnv* env, const std::string& name, jobject loader) {
            jclass classClass = env->FindClass("java/lang/Class");
            jmethodID forName = env->GetStaticMethodID(classClass, "forName",
                "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;");
            jobject c = env->CallStaticObjectMethod(classClass, forName, env->NewStringUTF(Dotted(name).c_str()), JNI_FALSE, loader);
            return Java::ClearException(env) ? nullptr : static_cast<jclass>(c);
        }

        std::string ReadResource(JNIEnv* env, jobject loader, const char* name, size_t limit) {
            jclass loaderClass = env->FindClass("java/lang/ClassLoader");
            if (!loader) loader = env->CallStaticObjectMethod(loaderClass,
                env->GetStaticMethodID(loaderClass, "getSystemClassLoader", "()Ljava/lang/ClassLoader;"));
            if (Java::ClearException(env) || !loader) return {};
            jobject in = env->CallObjectMethod(loader, env->GetMethodID(loaderClass, "getResourceAsStream",
                "(Ljava/lang/String;)Ljava/io/InputStream;"), env->NewStringUTF(name));
            if (Java::ClearException(env) || !in) return {};
            jclass streamClass = env->FindClass("java/io/InputStream");
            jmethodID read = env->GetMethodID(streamClass, "read", "([BII)I");
            jbyteArray buffer = env->NewByteArray(64 * 1024);
            std::string out;
            char chunk[64 * 1024];
            while (buffer && out.size() <= limit) {
                const jint n = env->CallIntMethod(in, read, buffer, 0, 64 * 1024);
                if (Java::ClearException(env) || n < 0) break;
                env->GetByteArrayRegion(buffer, 0, n, reinterpret_cast<jbyte*>(chunk));
                out.append(chunk, n);
            }
            env->CallVoidMethod(in, env->GetMethodID(streamClass, "close", "()V"));
            Java::ClearException(env);
            env->DeleteLocalRef(buffer);
            env->DeleteLocalRef(in);
            return out.size() > limit ? std::string() : out;
        }

        std::string VersionIn(const std::string& json) {
            std::smatch m;
            if (std::regex_search(json, m, std::regex("\"name\"\\s*:\\s*\"([^\"]+)\""))) return m[1].str();
            if (std::regex_search(json, m, std::regex("\"id\"\\s*:\\s*\"([^\" /]+)"))) return m[1].str();
            return {};
        }

        std::string FabricVersion(JNIEnv* env, jobject loader) {
            jclass api = ForName(env, "net/fabricmc/loader/api/FabricLoader", loader);
            if (!api) return {};
            jobject fabric = env->CallStaticObjectMethod(api,
                env->GetStaticMethodID(api, "getInstance", "()Lnet/fabricmc/loader/api/FabricLoader;"));
            if (Java::ClearException(env) || !fabric) return {};
            jobject optional = env->CallObjectMethod(fabric, env->GetMethodID(api, "getModContainer",
                "(Ljava/lang/String;)Ljava/util/Optional;"), env->NewStringUTF("minecraft"));
            if (Java::ClearException(env) || !optional) return {};
            jclass optionalClass = env->FindClass("java/util/Optional");
            jobject container = env->CallObjectMethod(optional,
                env->GetMethodID(optionalClass, "orElse", "(Ljava/lang/Object;)Ljava/lang/Object;"), nullptr);
            if (Java::ClearException(env) || !container) return {};
            auto call = [&](jobject on, const char* name, const char* sig) -> jobject {
                if (!on) return nullptr;
                jmethodID m = env->GetMethodID(env->GetObjectClass(on), name, sig);
                jobject r = m ? env->CallObjectMethod(on, m) : nullptr;
                return Java::ClearException(env) ? nullptr : r;
            };
            jobject metadata = call(container, "getMetadata", "()Lnet/fabricmc/loader/api/metadata/ModMetadata;");
            jobject version = call(metadata, "getVersion", "()Lnet/fabricmc/loader/api/Version;");
            return Str(env, static_cast<jstring>(call(version, "getFriendlyString", "()Ljava/lang/String;")));
        }

        template <class Id, class Names, class Mods>
        Id Unique(const std::string& desc, bool isStatic, Id* list, jint count, Names names, Mods mods) {
            Id match = nullptr;
            int found = 0;
            for (jint i = 0; i < count; ++i) {
                char *name = nullptr, *sig = nullptr;
                jint m = 0;
                if (names(list[i], &name, &sig) && sig && name && desc == sig && std::strcmp(name, "<init>") != 0 &&
                    std::strcmp(name, "<clinit>") != 0 && mods(list[i], &m) && ((m & kStatic) != 0) == isStatic) {
                    match = list[i];
                    ++found;
                }
                Free(name);
                Free(sig);
            }
            Free(list);
            return found == 1 ? match : nullptr;
        }

        jmethodID UniqueMethod(jclass cls, const std::string& desc, bool isStatic) {
            jint count = 0;
            jmethodID* list = nullptr;
            if (Java::jvmti->GetClassMethods(cls, &count, &list) != JVMTI_ERROR_NONE) return nullptr;
            return Unique(desc, isStatic, list, count,
                [](jmethodID m, char** n, char** s) { return Java::jvmti->GetMethodName(m, n, s, nullptr) == JVMTI_ERROR_NONE; },
                [](jmethodID m, jint* mods) { return Java::jvmti->GetMethodModifiers(m, mods) == JVMTI_ERROR_NONE; });
        }

        jfieldID UniqueField(jclass cls, const std::string& desc, bool isStatic) {
            jint count = 0;
            jfieldID* list = nullptr;
            if (Java::jvmti->GetClassFields(cls, &count, &list) != JVMTI_ERROR_NONE) return nullptr;
            return Unique(desc, isStatic, list, count,
                [cls](jfieldID f, char** n, char** s) { return Java::jvmti->GetFieldName(cls, f, n, s, nullptr) == JVMTI_ERROR_NONE; },
                [cls](jfieldID f, jint* mods) { return Java::jvmti->GetFieldModifiers(cls, f, mods) == JVMTI_ERROR_NONE; });
        }

        jmethodID Method(JNIEnv* env, jclass cls, const char* owner, const char* name, const std::string& desc,
                bool isStatic = false, bool byType = true) {
            if (!cls) return nullptr;
            const Mappings::Member m = Mappings::Method(owner, name, desc);
            jmethodID id = isStatic ? env->GetStaticMethodID(cls, m.name.c_str(), m.desc.c_str())
                : env->GetMethodID(cls, m.name.c_str(), m.desc.c_str());
            if (Java::ClearException(env)) id = nullptr;
            return id || !byType ? id : UniqueMethod(cls, m.desc, isStatic);
        }

        jfieldID Field(JNIEnv* env, jclass cls, const char* owner, const char* name, const std::string& desc, bool isStatic) {
            if (!cls) return nullptr;
            const Mappings::Member m = Mappings::Field(owner, name, desc);
            jfieldID id = isStatic ? env->GetStaticFieldID(cls, m.name.c_str(), m.desc.c_str())
                : env->GetFieldID(cls, m.name.c_str(), m.desc.c_str());
            if (Java::ClearException(env)) id = nullptr;
            return id ? id : UniqueField(cls, m.desc, isStatic);
        }

        jobject Global(JNIEnv* env, jobject o) { return o ? env->NewGlobalRef(o) : nullptr; }

        bool LoadNames(JNIEnv* env, jclass intermediary) {
            if (!g_mappings) {
                std::string error;
                if (g_version.empty()) {
                    Log("[nomi] versione di Minecraft non riconosciuta");
                    return false;
                }
                if (!Mappings::LoadMojang(g_version, kOwners, error)) {
                    Log("[nomi] " + error + ". Con questa versione serve internet al primo avvio");
                    return false;
                }
                g_mappings = true;
            }
            if (intermediary && !g_intermediary) {
                std::string tiny = ReadResource(env, nullptr, "mappings/mappings.tiny", 64u * 1024 * 1024);
                if (tiny.empty()) tiny = ReadResource(env, LoaderOf(env, intermediary), "mappings/mappings.tiny", 64u * 1024 * 1024);
                if (tiny.empty()) {
                    Log("[nomi] scarico i nomi di Fabric per " + g_version);
                    Http::Get("https://raw.githubusercontent.com/FabricMC/intermediary/master/mappings/" + g_version + ".tiny",
                        tiny, 64u * 1024 * 1024);
                }
                if (!Mappings::LoadIntermediary(tiny)) {
                    Log("[nomi] nomi di Fabric non trovati per " + g_version);
                    return false;
                }
                g_intermediary = true;
            }
            return true;
        }

        Result Resolve(JNIEnv* env, jclass minecraft, const char* runtime) {
            g_instance = Field(env, minecraft, kMinecraft, "instance", Ref(kMinecraft), true);
            jobject mc = g_instance ? env->GetStaticObjectField(minecraft, g_instance) : nullptr;
            if (Java::ClearException(env) || !mc) return g_instance ? Result::NotLoaded : Result::Unsupported;

            bool ok = true;
            auto need = [&](auto value, const char* what) {
                Java::ClearException(env);
                if (!value) { Log(std::string("[game] non trovato: ") + what); ok = false; }
                return value;
            };
            jobject loader = LoaderOf(env, minecraft);
            auto load = [&](const char* named) { return ForName(env, Mappings::Class(named), loader); };

            jclass screen = need(load(kScreen), "Screen");
            jclass chat = need(load(kChat), "ChatScreen");
            jclass connection = need(load(kConnection), "ClientPacketListener");
            jclass info = need(load(kPlayerInfo), "PlayerInfo");
            jclass user = load(kUser);
            jclass component = need(load(kComponent), "Component");
            if (!ok) return Result::Unsupported;

            g_screen = need(Field(env, minecraft, kMinecraft, "screen", Ref(kScreen), false), "Minecraft.screen");
            g_setScreen = need(Method(env, minecraft, kMinecraft, "setScreen", "(" + Ref(kScreen) + ")V"), "setScreen");
            g_connection = need(Method(env, minecraft, kMinecraft, "getConnection", "()" + Ref(kConnection)), "getConnection");
            g_players = Method(env, connection, kConnection, "getListedOnlinePlayers", "()Ljava/util/Collection;", false, false);
            if (!g_players) g_players = Method(env, connection, kConnection, "getOnlinePlayers", "()Ljava/util/Collection;");
            need(g_players, "getOnlinePlayers");
            g_profile = need(Method(env, info, kPlayerInfo, "getProfile", "()" + Ref(kProfile)), "PlayerInfo.getProfile");
            g_tabName = Method(env, info, kPlayerInfo, "getTabListDisplayName", "()" + Ref(kComponent));
            g_team = Method(env, info, kPlayerInfo, "getTeam", "()" + Ref(kTeam));
            if (user) {
                g_user = Method(env, minecraft, kMinecraft, "getUser", "()" + Ref(kUser));
                g_userName = Method(env, user, kUser, "getName", "()Ljava/lang/String;");
            }
            if (jclass team = g_team ? load(kTeam) : nullptr) {
                g_prefix = Method(env, team, kTeam, "getPlayerPrefix", "()" + Ref(kComponent), false, false);
                g_suffix = Method(env, team, kTeam, "getPlayerSuffix", "()" + Ref(kComponent), false, false);
                g_teamColor = Method(env, team, kTeam, "getColor", "()" + Ref(kFormatting));
            }

            g_string = Method(env, component, kComponent, "getString", "()Ljava/lang/String;", false, false);
            if (!g_string) if (jclass message = ForName(env, "com/mojang/brigadier/Message", loader))
                g_string = env->GetMethodID(message, "getString", "()Ljava/lang/String;");
            g_coloredString = Method(env, component, kComponent, "getColoredString", "()Ljava/lang/String;", false, false);
            jclass style = g_coloredString ? nullptr : load(kStyle);
            if (style) {
                g_flat = Method(env, component, kComponent, "toFlatList", "(" + Ref(kStyle) + ")Ljava/util/List;", false, false);
                g_style = Method(env, component, kComponent, "getStyle", "()" + Ref(kStyle), false, false);
                g_styleColor = Method(env, style, kStyle, "getColor", "()" + Ref(kTextColor), false, false);
                if (jfieldID empty = Field(env, style, kStyle, "EMPTY", Ref(kStyle), true))
                    g_styleEmpty = Global(env, env->GetStaticObjectField(style, empty));
                if (jclass color = load(kTextColor)) g_colorValue = Method(env, color, kTextColor, "getValue", "()I", false, false);
            }
            Java::ClearException(env);

            jclass collection = env->FindClass("java/util/Collection");
            g_toArray = env->GetMethodID(collection, "toArray", "()[Ljava/lang/Object;");
            g_toString = env->GetMethodID(env->FindClass("java/lang/Object"), "toString", "()Ljava/lang/String;");
            g_enumName = env->GetMethodID(env->FindClass("java/lang/Enum"), "name", "()Ljava/lang/String;");

            jobject title = nullptr;
            jstring titleText = env->NewStringUTF("Coral Overlay");
            if (jmethodID literal = Method(env, component, kComponent, "literal", "(Ljava/lang/String;)" + Ref(kMutable), true, false))
                title = env->CallStaticObjectMethod(component, literal, titleText);
            Java::ClearException(env);
            if (!title) {
                jclass text = load(kTextComponent);
                jmethodID ctor = text ? env->GetMethodID(text, "<init>", "(Ljava/lang/String;)V") : nullptr;
                if (ctor) title = env->NewObject(text, ctor, titleText);
                Java::ClearException(env);
            }
            need(title, "titolo della schermata");
            if (!ok) return Result::Unsupported;

            const std::string ctorDesc = "(" + Ref(Mappings::Class(kComponent)) + ")V";
            const std::string pause = Mappings::Method(kScreen, "isPauseScreen", "()Z").name;
            std::vector<std::string> pauseNames = { pause };
            if (pause != "isPauseScreen") pauseNames.push_back("isPauseScreen");
            const std::string code = ScreenClassBytes(kMenuClassName, Mappings::Class(kScreen), ctorDesc, pauseNames);
            jclass menu = env->DefineClass(kMenuClassName, loader, reinterpret_cast<const jbyte*>(code.data()),
                static_cast<jsize>(code.size()));
            if (Java::ClearException(env) || !menu) menu = ForName(env, kMenuClassName, loader);
            need(menu, "schermata del menu");
            if (menu) g_menuCtor = need(env->GetMethodID(menu, "<init>", ctorDesc.c_str()), "costruttore della schermata");
            if (!ok) return Result::Unsupported;

            g_minecraft = static_cast<jclass>(Global(env, minecraft));
            g_chat = static_cast<jclass>(Global(env, chat));
            g_menu = static_cast<jclass>(Global(env, menu));
            g_title = Global(env, title);
            if (!g_tabName || !g_team || !g_prefix || !g_teamColor || (!g_coloredString && !(g_flat && g_style && g_styleColor &&
                    g_colorValue && g_styleEmpty))) Log("[game] gradi e colori dei nomi non disponibili del tutto");
            Log("[game] pronto: Minecraft " + (g_version.empty() ? std::string("(versione sconosciuta)") : g_version) +
                ", " + runtime);
            if (AtLeast(g_version, 26, 2, 0))
                Log("[game] se l'overlay non si vede: Opzioni video > API grafica > Preferisci OpenGL, poi riavvia il gioco");
            return Result::Ready;
        }

        Result TryInit(JNIEnv* env) {
            const std::vector<jclass> found = FindLoaded(env, { kMinecraft, kIntermediaryMinecraft });
            jclass named = found[0];
            const jclass intermediary = found[1];
            jobject namedLoader = LoaderOf(env, named);
            if (named && !ForName(env, kScreen, namedLoader)) named = nullptr;

            if (g_version.empty()) g_version = VersionIn(ReadResource(env, nullptr, "version.json", 1024 * 1024));
            if (g_version.empty() && named) g_version = VersionIn(ReadResource(env, namedLoader, "version.json", 1024 * 1024));
            if (g_version.empty() && intermediary) {
                jobject loader = LoaderOf(env, intermediary);
                g_version = VersionIn(ReadResource(env, loader, "version.json", 1024 * 1024));
                if (g_version.empty()) g_version = FabricVersion(env, loader);
            }
            if (!named && !intermediary && (g_version.empty() || !AtLeast(g_version, 1, 14, 4))) return Result::NotModern;

            if (named) {
                Mappings::SetRuntime(Mappings::Runtime::Mojang);
                return Resolve(env, named, "nomi Mojang");
            }
            if (!intermediary && AtLeast(g_version, 26, 1, 0)) return Result::NotLoaded;
            if (!LoadNames(env, intermediary)) return Result::Unsupported;
            if (intermediary) {
                Mappings::SetRuntime(Mappings::Runtime::Intermediary);
                return Resolve(env, intermediary, "Fabric");
            }
            Mappings::SetRuntime(Mappings::Runtime::Official);
            const jclass official = FindLoaded(env, { Mappings::Class(kMinecraft) })[0];
            return official ? Resolve(env, official, "vanilla") : Result::NotLoaded;
        }

        jobject Instance(JNIEnv* env) { return env->GetStaticObjectField(g_minecraft, g_instance); }

        jobject Call(JNIEnv* env, jobject on, jmethodID method, jobject arg = nullptr) {
            if (!on || !method) return nullptr;
            jobject r = env->CallObjectMethod(on, method, arg);
            return Java::ClearException(env) ? nullptr : r;
        }

        std::string CallString(JNIEnv* env, jobject on, jmethodID method) {
            jstring s = static_cast<jstring>(Call(env, on, method));
            std::string out = Str(env, s);
            if (s) env->DeleteLocalRef(s);
            return out;
        }

        std::string Legacy(JNIEnv* env, jobject component) {
            if (!component) return {};
            if (g_coloredString) return CallString(env, component, g_coloredString);
            if (!g_flat || !g_style || !g_styleColor || !g_colorValue || !g_styleEmpty) return CallString(env, component, g_string);
            jobject list = Call(env, component, g_flat, g_styleEmpty);
            jobjectArray parts = static_cast<jobjectArray>(Call(env, list, g_toArray));
            std::string out;
            const jsize count = parts ? env->GetArrayLength(parts) : 0;
            for (jsize i = 0; i < count; ++i) {
                jobject part = env->GetObjectArrayElement(parts, i);
                jobject style = Call(env, part, g_style);
                jobject color = Call(env, style, g_styleColor);
                int rgb = -1;
                if (color) {
                    rgb = env->CallIntMethod(color, g_colorValue);
                    if (Java::ClearException(env)) rgb = -1;
                }
                out += LegacyColor(rgb) + CallString(env, part, g_string);
                for (jobject o : { color, style, part }) if (o) env->DeleteLocalRef(o);
            }
            if (parts) env->DeleteLocalRef(parts);
            if (list) env->DeleteLocalRef(list);
            return out;
        }

        std::string FormatCode(JNIEnv* env, jobject format) {
            if (!format) return {};
            const std::string text = CallString(env, format, g_toString);
            if (text.size() == 3 && text.compare(0, 2, kSection) == 0) return text;
            const std::string name = CallString(env, format, g_enumName);
            for (int i = 0; i < 16; ++i) if (name == kFormatNames[i]) return std::string(kSection) + "0123456789abcdef"[i];
            return {};
        }

        std::string ProfileName(JNIEnv* env, jobject profile) {
            if (!profile) return {};
            if (!g_profileName) {
                jclass cls = env->GetObjectClass(profile);
                for (const char* name : { "getName", "name" }) {
                    g_profileName = env->GetMethodID(cls, name, "()Ljava/lang/String;");
                    if (!Java::ClearException(env) && g_profileName) break;
                    g_profileName = nullptr;
                }
                env->DeleteLocalRef(cls);
                if (!g_profileName) return {};
            }
            return CallString(env, profile, g_profileName);
        }

        void Display(JNIEnv* env, jobject screen) {
            jobject mc = Instance(env);
            if (!mc) return;
            env->CallVoidMethod(mc, g_setScreen, screen);
            if (Java::ClearException(env)) Log("[game] errore Java cambiando schermata");
            env->DeleteLocalRef(mc);
        }

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
    }

    std::string LegacyColor(int rgb) {
        if (rgb < 0) return std::string(kSection) + "r";
        int best = 0;
        long bestDistance = -1;
        for (int i = 0; i < 16; ++i) {
            const long dr = ((rgb >> 16) & 0xFF) - static_cast<long>((kPalette[i] >> 16) & 0xFF);
            const long dg = ((rgb >> 8) & 0xFF) - static_cast<long>((kPalette[i] >> 8) & 0xFF);
            const long db = (rgb & 0xFF) - static_cast<long>(kPalette[i] & 0xFF);
            const long d = dr * dr + dg * dg + db * db;
            if (bestDistance < 0 || d < bestDistance) { bestDistance = d; best = i; }
        }
        return std::string(kSection) + "0123456789abcdef"[best];
    }

    bool AtLeast(const std::string& version, int major, int minor, int patch) {
        int parts[3] = {};
        size_t i = 0;
        for (int p = 0; p < 3 && i < version.size() && std::isdigit(static_cast<unsigned char>(version[i])); ++p) {
            while (i < version.size() && std::isdigit(static_cast<unsigned char>(version[i])))
                parts[p] = parts[p] * 10 + (version[i++] - '0');
            if (i < version.size() && version[i] == '.') ++i;
            else break;
        }
        const int want[3] = { major, minor, patch };
        for (int p = 0; p < 3; ++p) if (parts[p] != want[p]) return parts[p] > want[p];
        return true;
    }

    Result Init(JNIEnv* env) {
        if (g_failed) return Result::Unsupported;
        if (env->PushLocalFrame(64) != JNI_OK) { env->ExceptionClear(); return Result::NotLoaded; }
        const Result result = TryInit(env);
        Java::ClearException(env);
        env->PopLocalFrame(nullptr);
        if (result == Result::Unsupported) g_failed = true;
        return result;
    }

    void Release(JNIEnv* env) {
        for (jobject* ref : { reinterpret_cast<jobject*>(&g_minecraft), reinterpret_cast<jobject*>(&g_chat),
                reinterpret_cast<jobject*>(&g_menu), &g_styleEmpty, &g_title }) {
            if (*ref) env->DeleteGlobalRef(*ref);
            *ref = nullptr;
        }
        Mappings::Reset();
        g_mappings = g_intermediary = false;
    }

    Game::Screen CurrentScreen(JNIEnv* env) {
        jobject mc = Instance(env);
        if (!mc) return Game::Screen::Other;
        jobject screen = env->GetObjectField(mc, g_screen);
        Game::Screen result = Game::Screen::None;
        if (screen) {
            result = env->IsInstanceOf(screen, g_menu) ? Game::Screen::Menu
                : env->IsInstanceOf(screen, g_chat) ? Game::Screen::Chat : Game::Screen::Other;
            env->DeleteLocalRef(screen);
        }
        env->DeleteLocalRef(mc);
        return result;
    }

    void OpenMenu(JNIEnv* env) {
        jobject screen = env->NewObject(g_menu, g_menuCtor, g_title);
        if (Java::ClearException(env) || !screen) {
            Log("[game] impossibile creare la schermata del menu");
            return;
        }
        Display(env, screen);
        env->DeleteLocalRef(screen);
    }

    void CloseScreen(JNIEnv* env) { Display(env, nullptr); }

    std::vector<Game::Player> OnlinePlayers(JNIEnv* env) {
        std::vector<Game::Player> online;
        if (env->PushLocalFrame(32) != JNI_OK) { env->ExceptionClear(); return online; }
        jobject mc = Instance(env);
        jobject connection = Call(env, mc, g_connection);
        jobject players = Call(env, connection, g_players);
        jobjectArray entries = static_cast<jobjectArray>(Call(env, players, g_toArray));
        const jsize count = entries ? env->GetArrayLength(entries) : 0;
        for (jsize i = 0; i < count; ++i) {
            if (env->PushLocalFrame(32) != JNI_OK) { env->ExceptionClear(); break; }
            jobject info = env->GetObjectArrayElement(entries, i);
            Game::Player player;
            player.name = ProfileName(env, Call(env, info, g_profile));
            if (!player.name.empty()) {
                player.tabText = Legacy(env, Call(env, info, g_tabName));
                if (jobject team = Call(env, info, g_team)) {
                    player.teamText = Legacy(env, Call(env, team, g_prefix)) + FormatCode(env, Call(env, team, g_teamColor)) +
                        player.name + Legacy(env, Call(env, team, g_suffix));
                }
                online.push_back(std::move(player));
            }
            env->PopLocalFrame(nullptr);
        }
        Java::ClearException(env);
        env->PopLocalFrame(nullptr);

        std::sort(online.begin(), online.end(),
            [](const Game::Player& a, const Game::Player& b) { return Lower(a.name) < Lower(b.name); });
        online.erase(std::unique(online.begin(), online.end(),
            [](const Game::Player& a, const Game::Player& b) { return a.name == b.name; }), online.end());
        return online;
    }

    std::string SelfName(JNIEnv* env) {
        if (env->PushLocalFrame(8) != JNI_OK) { env->ExceptionClear(); return {}; }
        jobject mc = Instance(env);
        const std::string name = CallString(env, Call(env, mc, g_user), g_userName);
        env->PopLocalFrame(nullptr);
        return name;
    }
}
