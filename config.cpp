#include "config.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include "logger.h"
#include "platform.h"

namespace Config {
    namespace {
        const StatInfo kStats[StatCount] = {
            { "level",        "Livello",       "Livello",   true,  9, 1, 10 },
            { "winstreak",    "Winstreak",     "WS",        true,  0, 1, 1 },
            { "fkdr",         "FKDR",          "FKDR",      true,  5, 100, 10 },
            { "win_rate",     "% vittorie",    "Win %",     true,  5, 1, 1, true },
            { "final_kills",  "Final kill",    "Finals",    true,  0, 1, 1 },
            { "wins",         "Vittorie",      "Vittorie",  true,  0, 1, 1 },
            { "max_ws",       "Max winstreak", "Max WS",    false, 0, 1, 1 },
            { "kd",           "K/D",           "K/D",       false, 0, 1, 1 },
            { "kills",        "Kill",          "Kill",      false, 0, 1, 1 },
            { "deaths",       "Morti",         "Morti",     false, 0, 1, 1 },
            { "final_deaths", "Final morti",   "F. morti",  false, 0, 1, 1 },
            { "losses",       "Sconfitte",     "Sconfitte", false, 0, 1, 1 },
            { "played",       "Partite",       "Partite",   false, 0, 1, 1 },
            { "beds",         "Letti rotti",   "Letti",     false, 0, 1, 1 },
            { "rank",         "Rank",          "Rank",      false, 0, 1, 1 },
        };
        const ElementInfo kElements[ElementCount] = {
            { "background", "Sfondo",       "Colore e trasparenza della tabella" },
            { "accent",     "Accento",      "Titolo della tabella e dettagli del menu" },
            { "header",     "Intestazioni", "I nomi delle colonne" },
            { "name",       "Giocatori",    "I nomi a cui il gioco non da' un colore" },
            { "disguise",   "Disguise",     "Giocatori senza statistiche, di solito nick" },
        };

        constexpr unsigned kWhite = 0xFFF2F3F7, kGreen = 0xFF5CE08A, kYellow = 0xFFFFDC5E, kOrange = 0xFFFFA64D,
            kPink = 0xFFFFB3C7, kMagenta = 0xFFEA7BFF, kCyan = 0xFF5FE3F0, kBlue = 0xFF6C8CFF, kRed = 0xFFFF5F5F;
        constexpr Band kLevelBands[] = { { 0, kWhite }, { 100, kGreen }, { 200, kYellow }, { 300, kOrange },
            { 400, kPink }, { 500, kMagenta }, { 600, kCyan }, { 700, kBlue }, { 800, kRed } };
        constexpr Band kFkdrBands[] = { { 0, kWhite }, { 150, kGreen }, { 250, kYellow }, { 500, kOrange }, { 700, kRed } };
        constexpr Band kWinRateBands[] = { { 0, kWhite }, { 25, kGreen }, { 35, kYellow }, { 50, kOrange }, { 60, kRed } };

        Settings g_settings = Defaults();

        bool ReadFile(const std::string& path, std::string& out) {
            FILE* f = Platform::OpenFile(path.c_str(), "rb");
            if (!f) return false;
            char buf[1024];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < 64 * 1024) out.append(buf, n);
            fclose(f);
            return true;
        }

        bool ParseInt(const std::string& s, int& out) {
            char* end = nullptr;
            const long v = std::strtol(s.c_str(), &end, 10);
            if (end == s.c_str() || v < -100000 || v > 100000) return false;
            out = static_cast<int>(v);
            return true;
        }

        bool ParseColor(const std::string& s, unsigned& out) {
            if (s.size() != 8 || s.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
            out = static_cast<unsigned>(std::strtoul(s.c_str(), nullptr, 16));
            return true;
        }

        std::string Hex(unsigned argb) {
            char b[16];
            snprintf(b, sizeof(b), "%08X", argb);
            return b;
        }

        void ParseBands(const std::string& value, const StatInfo& info, StatStyle& out) {
            Band bands[kMaxBands];
            std::istringstream in(value);
            std::string item;
            int n = 0;
            while (std::getline(in, item, ',')) {
                const size_t colon = item.find(':');
                Band b{};
                if (n == info.bandCount || colon == std::string::npos || !ParseInt(item.substr(0, colon), b.from) ||
                    !ParseColor(item.substr(colon + 1), b.color) || b.from > info.MaxThreshold() ||
                    (n == 0 ? b.from != 0 : b.from <= bands[n - 1].from)) return;
                bands[n++] = b;
            }
            if (n == info.bandCount) std::copy(bands, bands + n, out.bands);
        }

        void ParseStat(const std::string& value, const StatInfo& info, StatStyle& out) {
            const size_t a = value.find(',');
            const size_t b = a == std::string::npos ? a : value.find(',', a + 1);
            if (b == std::string::npos) return;
            unsigned color;
            if (!ParseColor(value.substr(b + 1), color)) return;
            out.shown = value.substr(0, a) == "1";
            out.autoColor = info.HasAuto() && value.substr(a + 1, b - a - 1) == "auto";
            out.color = color;
        }
    }

    const StatInfo& Info(int stat) { return kStats[stat]; }
    const ElementInfo& ElementInfoOf(int element) { return kElements[element]; }

    Settings Defaults() {
        Settings s{};
        s.key = 0x75;
        s.x = 16;
        s.y = 16;
        s.size = 100;
        for (int i = 0; i < StatCount; ++i) s.stats[i] = { kStats[i].defaultShown, kStats[i].HasAuto(), 0xFFE6E7EC, {} };
        std::copy(std::begin(kLevelBands), std::end(kLevelBands), s.stats[Level].bands);
        std::copy(std::begin(kFkdrBands), std::end(kFkdrBands), s.stats[Fkdr].bands);
        std::copy(std::begin(kWinRateBands), std::end(kWinRateBands), s.stats[WinRate].bands);
        s.colors[Background] = 0xD6111217;
        s.colors[Accent] = 0xFFFF6A9C;
        s.colors[Header] = 0xFF8D909C;
        s.colors[Name] = 0xFFE6E7EC;
        s.colors[Disguise] = 0xFFFF5F5F;
        return s;
    }

    Settings& Get() { return g_settings; }

    unsigned BandColor(int stat, double value) {
        const StatStyle& style = g_settings.stats[stat];
        const long long v = std::llround(value * kStats[stat].scale);
        int band = 0;
        while (band + 1 < kStats[stat].bandCount && v >= style.bands[band + 1].from) ++band;
        return style.bands[band].color;
    }

    std::string Serialize(const Settings& s) {
        std::string out;
        out += "key=" + std::to_string(s.key) + "\n";
        out += "x=" + std::to_string(s.x) + "\n";
        out += "y=" + std::to_string(s.y) + "\n";
        out += "size=" + std::to_string(s.size) + "\n";
        for (int i = 0; i < ElementCount; ++i)
            out += std::string("color.") + kElements[i].id + "=" + Hex(s.colors[i]) + "\n";
        for (int i = 0; i < StatCount; ++i)
            out += std::string("stat.") + kStats[i].id + "=" + (s.stats[i].shown ? "1," : "0,") +
                (s.stats[i].autoColor ? "auto," : "fisso,") + Hex(s.stats[i].color) + "\n";
        for (int i = 0; i < StatCount; ++i) {
            if (!kStats[i].HasAuto()) continue;
            out += std::string("bands.") + kStats[i].id + "=";
            for (int b = 0; b < kStats[i].bandCount; ++b)
                out += (b ? "," : "") + std::to_string(s.stats[i].bands[b].from) + ":" + Hex(s.stats[i].bands[b].color);
            out += "\n";
        }
        return out;
    }

    void Parse(const std::string& text, Settings& s) {
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
            int n;
            if (key == "key") { if (ParseInt(value, n) && IsValidKey(n)) s.key = n; }
            else if (key == "x") { if (ParseInt(value, n)) s.x = n; }
            else if (key == "y") { if (ParseInt(value, n)) s.y = n; }
            else if (key == "size") { if (ParseInt(value, n)) s.size = (std::max)(kMinSize, (std::min)(n, kMaxSize)); }
            else if (key.rfind("color.", 0) == 0) {
                for (int i = 0; i < ElementCount; ++i)
                    if (key.compare(6, std::string::npos, kElements[i].id) == 0) ParseColor(value, s.colors[i]);
            }
            else if (key.rfind("stat.", 0) == 0) {
                for (int i = 0; i < StatCount; ++i)
                    if (key.compare(5, std::string::npos, kStats[i].id) == 0) ParseStat(value, kStats[i], s.stats[i]);
            }
            else if (key.rfind("bands.", 0) == 0) {
                for (int i = 0; i < StatCount; ++i)
                    if (kStats[i].HasAuto() && key.compare(6, std::string::npos, kStats[i].id) == 0)
                        ParseBands(value, kStats[i], s.stats[i]);
            }
        }
    }

    void Load() {
        g_settings = Defaults();
        std::string text;
        if (ReadFile(DataFile("config.txt"), text)) Parse(text, g_settings);
    }

    void Save() {
        FILE* f = Platform::OpenFile(DataFile("config.txt").c_str(), "wb");
        if (!f) {
            Log("[config] salvataggio fallito");
            return;
        }
        const std::string text = Serialize(g_settings);
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
    }

    bool IsValidKey(int vk) {
        return (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || (vk >= 0x70 && vk <= 0x7B);
    }

    std::string KeyName(int vk) {
        if (vk >= 0x70 && vk <= 0x7B) return "F" + std::to_string(vk - 0x70 + 1);
        return std::string(1, static_cast<char>(vk));
    }
}
