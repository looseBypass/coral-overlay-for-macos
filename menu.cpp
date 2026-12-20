#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include "menu.h"
#include "config.h"
#include "discord.h"
#include "draw.h"
#include "game.h"
#include "overlay.h"
#include "platform.h"

namespace Menu {
    namespace {
        constexpr const char* kCredits = "by @9u70 on discord";

        constexpr unsigned kPanel = 0xFA131419, kSidebar = 0xFF0D0E12, kSurface = 0xFF1B1D24, kSurfaceHover = 0xFF242731;
        constexpr unsigned kText = 0xFFF2F3F7, kMuted = 0xFF8D909C, kFaint = 0xFF2E313C, kBorder = 0x16FFFFFF;
        constexpr unsigned kBlurple = 0xFF5865F2, kBlurpleHover = 0xFF6D78F5;

        struct Box {
            float x, y, w, h;
            bool Has(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
        };
        constexpr float kW = 740, kH = 460, kSideW = 184, kContentX = kSideW + 24, kContentW = kW - kContentX - 24;
        constexpr Box kHeaderBar{ 0, 0, kW, 72 };
        constexpr Box kCloseBtn{ kW - 46, 18, 28, 28 };
        constexpr float kListY = 92;

        constexpr float kPopW = 232, kPopPad = 16, kPickW = kPopW - 2 * kPopPad;
        constexpr Box kSv{ kPopPad, 46, kPickW, 116 };
        constexpr Box kHue{ kPopPad, 176, kPickW, 10 };
        constexpr Box kOpacity{ kPopPad, 200, kPickW, 10 };
        constexpr float kAutoRowH = 34, kBandRowH = 28;

        constexpr unsigned kChatColors[16] = {
            0xFFFFFF, 0xAAAAAA, 0x555555, 0x000000, 0xFF5555, 0xAA0000, 0xFFAA00, 0xFFFF55,
            0x55FF55, 0x00AA00, 0x55FFFF, 0x00AAAA, 0x5555FF, 0x0000AA, 0xFF55FF, 0xAA00AA,
        };

        enum Page { StatsPage, ColorsPage, GeneralPage, PageCount };
        constexpr const char* kPageNames[PageCount] = { "Statistiche", "Colori", "Generale" };
        constexpr const char* kPageHints[PageCount] = {
            "Scegli le colonne della tabella e il loro colore",
            "Clicca una voce per cambiarne il colore",
            "Trascina la tabella sullo schermo per spostarla",
        };

        enum class Drag { None, Panel, Table, Sv, Hue, Opacity, Size };

        int g_page = StatsPage;
        Drag g_drag = Drag::None;
        float g_grabX = 0, g_grabY = 0;
        float g_panelX = 0, g_panelY = 0;
        float g_screenW = 0, g_screenH = 0;
        bool g_capturingKey = false;
        bool g_unload = false;
        uint64_t g_openedAt = 0, g_lastFrame = 0;
        float g_switches[Config::StatCount + 1] = {};
        bool g_snapSwitches = true;

        int g_target = -1;
        int g_band = -1;
        Box g_popover{};
        int g_heldButton = -1;
        uint64_t g_repeatAt = 0;
        double g_hue = 0, g_sat = 0, g_val = 0;

        Input::State g_input;
        float g_mx = 0, g_my = 0, g_scale = 1, g_dt = 0;
        bool g_blocked = false;

        Config::Settings& Cfg() { return Config::Get(); }
        unsigned Accent() { return Draw::WithAlpha(Cfg().colors[Config::Accent], 0xFF); }
        bool Hover(const Box& b) { return !g_blocked && g_drag == Drag::None && b.Has(g_mx, g_my); }
        bool Clicked(const Box& b) { return g_input.pressed && Hover(b); }
        float Clamp(float v, float lo, float hi) { return (std::max)(lo, (std::min)(v, hi)); }

        bool IsStat(int target) { return target < Config::StatCount; }
        bool HasOpacity(int target) { return target - Config::StatCount == Config::Background; }
        bool HasAuto(int target) { return IsStat(target) && Config::Info(target).HasAuto(); }
        bool IsAuto(int target) { return HasAuto(target) && Cfg().stats[target].autoColor; }
        unsigned& ColorOf(int target) {
            return IsStat(target) ? Cfg().stats[target].color : Cfg().colors[target - Config::StatCount];
        }

        unsigned& EditedColor() { return g_band >= 0 ? Cfg().stats[g_target].bands[g_band].color : ColorOf(g_target); }

        unsigned HsvToRgb(double h, double s, double v) {
            auto channel = [&](double n) {
                const double k = std::fmod(n + h * 6.0, 6.0);
                const double f = v - v * s * (std::max)(0.0, (std::min)((std::min)(k, 4.0 - k), 1.0));
                return static_cast<unsigned>(std::lround(f * 255.0));
            };
            return 0xFF000000u | (channel(5) << 16) | (channel(3) << 8) | channel(1);
        }

        void RgbToHsv(unsigned c) {
            const double r = ((c >> 16) & 0xFF) / 255.0, g = ((c >> 8) & 0xFF) / 255.0, b = (c & 0xFF) / 255.0;
            const double mx = (std::max)(r, (std::max)(g, b)), d = mx - (std::min)(r, (std::min)(g, b));
            g_val = mx;
            g_sat = mx > 0 ? d / mx : 0;
            if (d <= 0) return;
            double h = mx == r ? (g - b) / d : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
            if (h < 0) h += 6;
            g_hue = h / 6;
        }

        void ApplyRgb(unsigned rgb) {
            unsigned& c = EditedColor();
            c = (c & 0xFF000000u) | (rgb & 0xFFFFFFu);
        }

        float BandsHeight(int target) { return 46 + kAutoRowH + Config::Info(target).bandCount * kBandRowH + 50; }
        float PopoverHeight() {
            if (g_band < 0 && IsAuto(g_target)) return BandsHeight(g_target);
            return 268.0f + (HasOpacity(g_target) ? 24 : 0) + (g_band < 0 && HasAuto(g_target) ? kAutoRowH : 0);
        }

        void OpenPicker(int target, const Box& swatch) {
            g_target = target;
            g_band = -1;
            RgbToHsv(ColorOf(target));
            const float h = PopoverHeight();
            const float tallest = HasAuto(target) ? (std::max)(268 + kAutoRowH, BandsHeight(target)) : h;
            g_popover = { swatch.x - kPopW - 10, Clamp(swatch.y - 30, 8, kH - tallest - 8), kPopW, h };
            if (g_popover.x < 8) g_popover.x = swatch.x + swatch.w + 10;
        }

        void StartDrag(Drag drag, float originX = 0, float originY = 0) {
            g_drag = drag;
            g_grabX = g_input.x - originX;
            g_grabY = g_input.y - originY;
        }

        void Switch(float x, float y, int index, bool on) {
            float& t = g_switches[index];
            const float target = on ? 1.0f : 0.0f;
            t = g_snapSwitches ? target : t + Clamp(target - t, -g_dt * 8, g_dt * 8);
            Draw::RoundRect(x, y, 34, 18, 9, Draw::Mix(kFaint, Accent(), t));
            Draw::RoundRect(x + 3 + 16 * t, y + 3, 12, 12, 6, Draw::Mix(0xFFA9ACB8, 0xFFFFFFFF, t));
        }

        void Swatch(const Box& b, int target, bool hover) {
            const float r = b.h / 2;
            if (hover || g_target == target) Draw::RoundOutline(b.x - 3, b.y - 3, b.w + 6, b.h + 6, r + 3, 1.5f, kText);
            if (IsAuto(target)) {
                const Config::Band* bands = Cfg().stats[target].bands;
                const unsigned s[3] = { bands[1].color, bands[2].color, bands[Config::Info(target).bandCount - 1].color };
                const float mid = b.x + b.w / 2, half = (b.w - 2 * r) / 2;
                Draw::RoundRect(b.x, b.y, 2 * r, b.h, r, s[0]);
                Draw::RoundRect(b.x + b.w - 2 * r, b.y, 2 * r, b.h, r, s[2]);
                Draw::Gradient(b.x + r, b.y, half, b.h, s[0], s[1], s[1], s[0]);
                Draw::Gradient(mid, b.y, half, b.h, s[1], s[2], s[2], s[1]);
            } else {
                Draw::RoundRect(b.x, b.y, b.w, b.h, r, Draw::WithAlpha(ColorOf(target), 0xFF));
                Draw::RoundOutline(b.x, b.y, b.w, b.h, r, 1, 0x30FFFFFF);
            }
        }

        bool Button(const Box& b, const std::string& label, bool active = false) {
            const bool hover = Hover(b);
            Draw::RoundRect(b.x, b.y, b.w, b.h, 7, active ? Accent() : hover ? 0xFF353945 : kFaint);
            Draw::Text(Draw::Bold, label, b.x + b.w / 2, b.y + (b.h - Draw::TextHeight(Draw::Bold)) / 2,
                active ? 0xFF16171C : kText, Draw::Center);
            return Clicked(b);
        }

        void Knob(float cx, float cy, float r, unsigned fill) {
            Draw::RoundRect(cx - r - 1, cy - r - 1, 2 * r + 2, 2 * r + 2, r + 1, 0x70000000);
            Draw::RoundRect(cx - r, cy - r, 2 * r, 2 * r, r, 0xFFFFFFFF);
            Draw::RoundRect(cx - r + 2.5f, cy - r + 2.5f, 2 * r - 5, 2 * r - 5, r - 2.5f, fill);
        }

        void DrawSidebar() {
            Draw::RoundRect(0, 0, kSideW, kH, 14, kSidebar);
            Draw::Gradient(kSideW - 14, 0, 14, kH, kSidebar, kSidebar, kSidebar, kSidebar);
            Draw::Text(Draw::Title, "Coral Overlay", 22, 20, kText);
            Draw::Text(Draw::Small, "Statistiche BedWars", 22, 48, kMuted);

            for (int i = 0; i < PageCount; ++i) {
                const Box b{ 12, kListY + i * 42, kSideW - 24, 36 };
                const bool selected = i == g_page;
                if (selected || Hover(b)) Draw::RoundRect(b.x, b.y, b.w, b.h, 8, selected ? kSurface : 0x0CFFFFFF);
                if (selected) Draw::RoundRect(b.x + 1, b.y + 10, 3, 16, 1.5f, Accent());
                Draw::Text(selected ? Draw::Bold : Draw::Body, kPageNames[i], b.x + 14,
                    b.y + (b.h - Draw::TextHeight(Draw::Body)) / 2, selected ? kText : kMuted);
                if (Clicked(b)) { g_page = i; g_capturingKey = false; }
            }
            const Box discord{ 12, kH - 84, kSideW - 24, 36 };
            Draw::RoundRect(discord.x, discord.y, discord.w, discord.h, 8, Hover(discord) ? kBlurpleHover : kBlurple);
            Draw::Text(Draw::Bold, std::string(1, Draw::kDiscordLogo) + "  Discord", discord.x + discord.w / 2,
                discord.y + (discord.h - Draw::TextHeight(Draw::Bold)) / 2, 0xFFFFFFFF, Draw::Center);
            if (Clicked(discord)) Discord::Open();
            Draw::Text(Draw::Small, kCredits, 22, kH - 34, kMuted);
        }

        void DrawStats() {
            constexpr float gap = 10, w = (kContentW - gap) / 2, h = 37, step = 42;
            for (int i = 0; i < Config::StatCount; ++i) {
                const Box row{ kContentX + (i / 8) * (w + gap), kListY - 4 + (i % 8) * step, w, h };
                const Box swatch{ row.x + w - 82, row.y + 10.5f, 26, 16 };
                const Box swatchHit{ swatch.x - 6, row.y, swatch.w + 12, h };
                Config::StatStyle& style = Cfg().stats[i];

                Draw::RoundRect(row.x, row.y, row.w, row.h, 8, Hover(row) ? kSurfaceHover : kSurface);
                Draw::Text(Draw::Body, Config::Info(i).label, row.x + 12, row.y + (h - Draw::TextHeight(Draw::Body)) / 2,
                    style.shown ? kText : kMuted);
                Swatch(swatch, i, Hover(swatchHit));
                Switch(row.x + w - 46, row.y + 9.5f, i, style.shown);

                if (Clicked(swatchHit)) OpenPicker(i, swatch);
                else if (Clicked(row)) style.shown = !style.shown;
            }
        }

        Box DrawRow(int i, const char* title, const char* hint, bool clickable) {
            const Box row{ kContentX, kListY + i * 62, kContentW, 54 };
            Draw::RoundRect(row.x, row.y, row.w, row.h, 10, clickable && Hover(row) ? kSurfaceHover : kSurface);
            Draw::Text(Draw::Bold, title, row.x + 16, row.y + 8, kText);
            Draw::Text(Draw::Small, hint, row.x + 16, row.y + 29, kMuted);
            return row;
        }

        void DrawColors() {
            for (int i = 0; i < Config::ElementCount; ++i) {
                const int target = Config::StatCount + i;
                const Box row = DrawRow(i, Config::ElementInfoOf(i).label, Config::ElementInfoOf(i).hint, true);
                const Box swatch{ row.x + row.w - 56, row.y + 15, 40, 24 };
                char hex[16];
                snprintf(hex, sizeof(hex), "#%06X", ColorOf(target) & 0xFFFFFFu);
                Draw::Text(Draw::Small, hex, swatch.x - 14, row.y + 18, kMuted, Draw::Right);
                Swatch(swatch, target, Hover(row));
                if (Clicked(row)) OpenPicker(target, swatch);
            }
        }

        void ResetToDefaults() {
            const int key = Cfg().key;
            Cfg() = Config::Defaults();
            Cfg().key = key;
        }

        void DrawGeneral(JNIEnv* env) {
            Box row = DrawRow(0, "Mostra la tabella", "Le statistiche dei giocatori durante la partita", true);
            Switch(row.x + row.w - 50, row.y + 18, Config::StatCount, Overlay::IsOpen());
            if (Clicked(row)) Overlay::Toggle(env);

            row = DrawRow(1, "Tasto della tabella", "Lettere, numeri oppure F1-F12", false);
            if (Button({ row.x + row.w - 146, row.y + 12, 130, 30 },
                    g_capturingKey ? "Premi un tasto" : Config::KeyName(Cfg().key), g_capturingKey)) g_capturingKey = !g_capturingKey;

            row = DrawRow(2, "Grandezza della tabella", "Dal 70% al 150%", false);
            const Box track{ row.x + row.w - 226, row.y + 25, 150, 4 };
            const float t = static_cast<float>(Cfg().size - Config::kMinSize) / (Config::kMaxSize - Config::kMinSize);
            Draw::RoundRect(track.x, track.y, track.w, track.h, 2, kFaint);
            Draw::RoundRect(track.x, track.y, (std::max)(4.0f, track.w * t), track.h, 2, Accent());
            Knob(track.x + track.w * t, track.y + 2, 8, Accent());
            Draw::Text(Draw::Bold, std::to_string(Cfg().size) + "%", row.x + row.w - 16, row.y + 17, kText, Draw::Right);
            if (Clicked({ track.x - 10, row.y, track.w + 20, row.h })) StartDrag(Drag::Size);
            if (g_drag == Drag::Size) {
                const float v = Clamp((g_mx - track.x) / track.w, 0, 1);
                Cfg().size = Config::kMinSize + static_cast<int>(std::lround(v * (Config::kMaxSize - Config::kMinSize) / 5)) * 5;
            }

            row = DrawRow(3, "Ripristina", "Colonne, colori, grandezza e posizione iniziali", false);
            if (Button({ row.x + row.w - 146, row.y + 12, 130, 30 }, "Ripristina")) ResetToDefaults();

            row = DrawRow(4, "Togli l'overlay", "Esce dal gioco; per riaverlo usa l'injector", false);
            if (Button({ row.x + row.w - 146, row.y + 12, 130, 30 }, "Togli")) g_unload = true;

            Draw::Text(Draw::Small, "Premi il punto (.) oppure ESC per chiudere il menu.", kContentX, kListY + 5 * 62 + 4, kMuted);
        }

        std::string ThresholdText(int from) {
            const int scale = Config::Info(g_target).scale;
            if (Config::Info(g_target).percent) return std::to_string(from) + "%";
            if (from == 0 || scale == 1) return std::to_string(from);
            char b[32];
            snprintf(b, sizeof(b), "%.2f", static_cast<double>(from) / scale);
            return b;
        }

        bool StepButton(const Box& b, int id, bool plus) {
            const bool hover = Hover(b);
            Draw::RoundRect(b.x, b.y, b.w, b.h, 6, hover ? 0xFF434754 : kFaint);
            const float cx = b.x + b.w / 2, cy = b.y + b.h / 2;
            Draw::Line(cx - 4, cy, cx + 4, cy, 1.5f, kText);
            if (plus) Draw::Line(cx, cy - 4, cx, cy + 4, 1.5f, kText);
            const uint64_t now = Platform::NowMs();
            if (Clicked(b)) {
                g_heldButton = id;
                g_repeatAt = now + 400;
                return true;
            }
            if (g_heldButton != id || !hover || now < g_repeatAt) return false;
            g_repeatAt = now + 45;
            return true;
        }

        void DrawBands(float x, float y) {
            const Config::StatInfo& info = Config::Info(g_target);
            Config::Band* bands = Cfg().stats[g_target].bands;
            for (int i = 0; i < info.bandCount; ++i, y += kBandRowH) {
                const Box swatch{ x + kPickW - 34, y + 5, 34, 18 }, hit{ swatch.x - 6, y, swatch.w + 10, kBandRowH };
                Draw::Text(Draw::Small, "da", x, y + 5, kMuted);
                Draw::Text(Draw::Bold, ThresholdText(bands[i].from), x + 20, y + 4, Draw::WithAlpha(bands[i].color, 0xFF));
                if (i > 0) {
                    const int low = bands[i - 1].from + 1;
                    const int high = i + 1 < info.bandCount ? bands[i + 1].from - 1 : info.MaxThreshold();
                    int moved = bands[i].from;
                    if (StepButton({ x + 100, y + 4, 22, 20 }, i * 2, false)) moved -= info.step;
                    if (StepButton({ x + 126, y + 4, 22, 20 }, i * 2 + 1, true)) moved += info.step;
                    if (moved >= low && moved <= high) bands[i].from = moved;
                }
                if (Hover(hit)) Draw::RoundOutline(swatch.x - 3, swatch.y - 3, swatch.w + 6, swatch.h + 6, 12, 1.5f, kText);
                Draw::RoundRect(swatch.x, swatch.y, swatch.w, swatch.h, 9, Draw::WithAlpha(bands[i].color, 0xFF));
                Draw::RoundOutline(swatch.x, swatch.y, swatch.w, swatch.h, 9, 1, 0x30FFFFFF);
                if (Clicked(hit)) {
                    g_band = i;
                    RgbToHsv(bands[i].color);
                }
            }
            if (Button({ x, y + 8, kPickW, 28 }, "Ripristina fasce")) {
                const Config::Settings initial = Config::Defaults();
                std::copy(std::begin(initial.stats[g_target].bands), std::end(initial.stats[g_target].bands), bands);
            }
        }

        void DrawPicker() {
            g_popover.h = PopoverHeight();
            const float ox = g_popover.x, oy = g_popover.y;
            const bool autoRow = g_band < 0 && HasAuto(g_target);
            const float shift = autoRow ? kAutoRowH : 0;
            auto at = [&](Box b) { b.x += ox; b.y += oy + shift; return b; };

            Draw::Shadow(ox, oy, g_popover.w, g_popover.h, 12, 22, 0x80000000);
            Draw::RoundRect(ox, oy, g_popover.w, g_popover.h, 12, 0xFF20222B);
            Draw::RoundOutline(ox, oy, g_popover.w, g_popover.h, 12, 1, 0x24FFFFFF);
            std::string title = IsStat(g_target) ? Config::Info(g_target).label
                : Config::ElementInfoOf(g_target - Config::StatCount).label;
            float titleX = ox + kPopPad;
            if (g_band >= 0) {
                const Box back{ ox + 8, oy + 8, 150, 28 };
                const unsigned color = Hover(back) ? kText : kMuted;
                Draw::Line(titleX + 5, oy + 17, titleX, oy + 22, 1.6f, color);
                Draw::Line(titleX, oy + 22, titleX + 5, oy + 27, 1.6f, color);
                titleX += 14;
                title += " da " + ThresholdText(Cfg().stats[g_target].bands[g_band].from);
                if (Clicked(back)) {
                    g_band = -1;
                    g_input.pressed = false;
                    return;
                }
            }
            Draw::Text(Draw::Bold, title, titleX, oy + 13, kText);
            if (autoRow) {
                bool& on = Cfg().stats[g_target].autoColor;
                const Box row{ ox + kPopPad, oy + 42, kPickW, 28 };
                Draw::Text(Draw::Body, "In base al valore", row.x, row.y + 4, on ? kText : kMuted);
                Draw::RoundRect(row.x + row.w - 34, row.y + 5, 34, 18, 9, on ? Accent() : kFaint);
                Draw::RoundRect(row.x + row.w - 34 + (on ? 19 : 3), row.y + 8, 12, 12, 6, on ? 0xFFFFFFFF : 0xFFA9ACB8);
                if (Clicked(row)) {
                    on = !on;
                    return;
                }
                if (on) {
                    DrawBands(ox + kPopPad, oy + 46 + kAutoRowH);
                    return;
                }
            }

            const unsigned current = EditedColor(), opaque = Draw::WithAlpha(current, 0xFF);
            char hex[16];
            snprintf(hex, sizeof(hex), "#%06X", current & 0xFFFFFFu);
            Draw::Text(Draw::Small, hex, ox + kPopW - kPopPad, oy + 15, kMuted, Draw::Right);

            const Box sv = at(kSv), hue = at(kHue), opacity = at(kOpacity);
            const unsigned pure = HsvToRgb(g_hue, 1, 1);
            Draw::Gradient(sv.x, sv.y, sv.w, sv.h, 0xFFFFFFFF, pure, pure, 0xFFFFFFFF);
            Draw::Gradient(sv.x, sv.y, sv.w, sv.h, 0, 0, 0xFF000000, 0xFF000000);
            for (int i = 0; i < 6; ++i) {
                const unsigned l = HsvToRgb(i / 6.0, 1, 1), r = HsvToRgb((i + 1) / 6.0, 1, 1);
                Draw::Gradient(hue.x + i * hue.w / 6, hue.y, hue.w / 6, hue.h, l, r, r, l);
            }
            Knob(sv.x + static_cast<float>(g_sat) * sv.w, sv.y + static_cast<float>(1 - g_val) * sv.h, 8, opaque);
            Knob(hue.x + static_cast<float>(g_hue) * hue.w, hue.y + hue.h / 2, 8, pure);

            float y = oy + shift + 204;
            if (HasOpacity(g_target)) {
                const float cell = opacity.h / 2;
                for (int i = 0; i < static_cast<int>(opacity.w / cell); ++i) {
                    for (int j = 0; j < 2; ++j) {
                        const unsigned c = (i + j) % 2 ? 0xFF5B5E69 : 0xFF8D909C;
                        Draw::Gradient(opacity.x + i * cell, opacity.y + j * cell, cell, cell, c, c, c, c);
                    }
                }
                const unsigned clear = Draw::WithAlpha(current, 0);
                Draw::Gradient(opacity.x, opacity.y, opacity.w, opacity.h, clear, opaque, opaque, clear);
                Knob(opacity.x + (current >> 24) / 255.0f * opacity.w, opacity.y + opacity.h / 2, 8, opaque);
                y += 24;
            }

            for (int i = 0; i < 16; ++i) {
                const Box b{ ox + kPopPad + (i % 8) * 26, y + (i / 8) * 26, 18, 18 };
                if (Hover(b)) Draw::RoundOutline(b.x - 3, b.y - 3, b.w + 6, b.h + 6, 12, 1.5f, kText);
                Draw::RoundRect(b.x, b.y, b.w, b.h, 9, 0xFF000000u | kChatColors[i]);
                Draw::RoundOutline(b.x, b.y, b.w, b.h, 9, 1, 0x30FFFFFF);
                if (Clicked(b)) { RgbToHsv(kChatColors[i]); ApplyRgb(kChatColors[i]); }
            }

            auto grab = [](Box b) { b.y -= 5; b.h += 10; return b; };
            if (Clicked(sv)) StartDrag(Drag::Sv);
            else if (Clicked(grab(hue))) StartDrag(Drag::Hue);
            else if (HasOpacity(g_target) && Clicked(grab(opacity))) StartDrag(Drag::Opacity);

            if (g_drag == Drag::Sv) {
                g_sat = Clamp((g_mx - sv.x) / sv.w, 0, 1);
                g_val = 1 - Clamp((g_my - sv.y) / sv.h, 0, 1);
                ApplyRgb(HsvToRgb(g_hue, g_sat, g_val));
            } else if (g_drag == Drag::Hue) {
                g_hue = Clamp((g_mx - hue.x) / hue.w, 0, 1);
                ApplyRgb(HsvToRgb(g_hue, g_sat, g_val));
            } else if (g_drag == Drag::Opacity) {
                unsigned& c = EditedColor();
                c = Draw::WithAlpha(c, static_cast<unsigned>(std::lround(Clamp((g_mx - opacity.x) / opacity.w, 0, 1) * 255)));
            }
        }

        void PlacePanel() {
            const float w = kW * g_scale, h = kH * g_scale;
            if (Draw::ScreenW() != g_screenW || Draw::ScreenH() != g_screenH) {
                g_screenW = Draw::ScreenW();
                g_screenH = Draw::ScreenH();
                g_panelX = g_screenW - w - 32 * g_scale;
                g_panelY = (g_screenH - h) / 2;
            }
            if (g_drag == Drag::Panel) {
                g_panelX = g_input.x - g_grabX;
                g_panelY = g_input.y - g_grabY;
            }
            g_panelX = std::round(Clamp(g_panelX, 0, (std::max)(0.0f, g_screenW - w)));
            g_panelY = std::round(Clamp(g_panelY, 0, (std::max)(0.0f, g_screenH - h)));
        }

        void MoveTable(const Overlay::Bounds& table) {
            const float x = Clamp(g_input.x - g_grabX, 0, (std::max)(0.0f, g_screenW - table.w));
            const float y = Clamp(g_input.y - g_grabY, 0, (std::max)(0.0f, g_screenH - table.h));
            Cfg().x = static_cast<int>(std::lround(x / g_scale));
            Cfg().y = static_cast<int>(std::lround(y / g_scale));
        }
    }

    void OnOpened() {
        g_openedAt = g_lastFrame = Platform::NowMs();
        g_drag = Drag::None;
        g_target = -1;
        g_capturingKey = false;
        g_snapSwitches = true;
    }

    void OnClosed() {
        g_drag = Drag::None;
        g_capturingKey = false;
        Config::Save();
    }

    bool UnloadRequested() { return g_unload; }
    void Reset() { g_unload = false; g_drag = Drag::None; g_target = -1; g_capturingKey = false; }

    bool IsCapturingKey() { return g_capturingKey; }

    bool OnKey(int vk) {
        if (!g_capturingKey) return false;
        if (Config::IsValidKey(vk)) Cfg().key = vk;
        if (Config::IsValidKey(vk) || vk == Platform::kKeyEscape) g_capturingKey = false;
        return true;
    }

    void Draw(JNIEnv* env, const Input::State& input) {
        const uint64_t now = Platform::NowMs();
        g_dt = (std::min)(0.1f, (now - g_lastFrame) / 1000.0f);
        g_lastFrame = now;
        g_input = input;
        g_scale = Draw::UiScale();

        Draw::SetAlpha(Clamp((now - g_openedAt) / 120.0f, 0, 1));
        Draw::SetTransform(0, 0, 1);
        Draw::Gradient(0, 0, Draw::ScreenW(), Draw::ScreenH(), 0x66000000, 0x66000000, 0x66000000, 0x66000000);

        PlacePanel();
        g_mx = (input.x - g_panelX) / g_scale;
        g_my = (input.y - g_panelY) / g_scale;
        const bool overPicker = g_target >= 0 && g_popover.Has(g_mx, g_my);
        const bool overPanel = overPicker || Box{ 0, 0, kW, kH }.Has(g_mx, g_my);

        if (g_target >= 0 && input.pressed && !overPicker) {
            g_target = -1;
            g_input.pressed = false;
        }

        const Overlay::Bounds table = Overlay::DrawTable(true);
        const bool overTable = !overPanel && table.Contains(input.x, input.y);
        if (g_drag == Drag::Table || (g_drag == Drag::None && overTable)) {
            Draw::SetTransform(table.x, table.y, g_scale);
            Draw::RoundOutline(0, 0, table.w / g_scale, table.h / g_scale, 10, 1.5f, Accent());
        }
        if (g_input.pressed && overTable) StartDrag(Drag::Table, table.x, table.y);
        if (g_drag == Drag::Table) MoveTable(table);

        Draw::SetTransform(g_panelX, g_panelY, g_scale);
        g_blocked = overPicker;
        Draw::Shadow(0, 0, kW, kH, 14, 34, 0x90000000);
        Draw::RoundRect(0, 0, kW, kH, 14, kPanel);
        DrawSidebar();
        Draw::RoundOutline(0, 0, kW, kH, 14, 1, kBorder);

        Draw::Text(Draw::Title, kPageNames[g_page], kContentX, 20, kText);
        Draw::Text(Draw::Small, kPageHints[g_page], kContentX, 48, kMuted);

        const bool overClose = Hover(kCloseBtn);
        if (overClose) Draw::RoundRect(kCloseBtn.x, kCloseBtn.y, kCloseBtn.w, kCloseBtn.h, 8, kSurfaceHover);
        const float cx = kCloseBtn.x + 14, cy = kCloseBtn.y + 14;
        Draw::Line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 1.6f, overClose ? kText : kMuted);
        Draw::Line(cx - 4.5f, cy + 4.5f, cx + 4.5f, cy - 4.5f, 1.6f, overClose ? kText : kMuted);

        if (g_page == StatsPage) DrawStats();
        else if (g_page == ColorsPage) DrawColors();
        else DrawGeneral(env);

        const bool close = Clicked(kCloseBtn);
        if (!close && Clicked(kHeaderBar)) StartDrag(Drag::Panel, g_panelX, g_panelY);

        g_blocked = false;
        if (g_target >= 0) {
            if (!overPicker) g_input.pressed = false;
            DrawPicker();
        }

        g_snapSwitches = false;
        if (!input.down || input.released) {
            g_drag = Drag::None;
            g_heldButton = -1;
        }
        if (close || g_unload) Game::CloseScreen(env);
    }
}
