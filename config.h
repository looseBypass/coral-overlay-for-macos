#pragma once
#include <string>

namespace Config {
    enum Stat {
        Level, Winstreak, Fkdr, WinRate, FinalKills, Wins, MaxWinstreak, Kd,
        Kills, Deaths, FinalDeaths, Losses, Played, BedsBroken, Rank,
        StatCount
    };

    struct StatInfo {
        const char* id;
        const char* label;
        const char* header;
        bool defaultShown;
        int bandCount;
        int scale;
        int step;
        bool percent = false;
        bool HasAuto() const { return bandCount > 0; }
        int MaxThreshold() const { return percent ? 100 : 99999; }
    };
    const StatInfo& Info(int stat);

    enum Element { Background, Accent, Header, Name, Disguise, ElementCount };
    struct ElementInfo { const char* id; const char* label; const char* hint; };
    const ElementInfo& ElementInfoOf(int element);

    struct Band { int from; unsigned color; };
    constexpr int kMaxBands = 9;

    struct StatStyle {
        bool shown;
        bool autoColor;
        unsigned color;
        Band bands[kMaxBands];
    };
    unsigned BandColor(int stat, double value);

    constexpr int kMinSize = 70, kMaxSize = 150;

    struct Settings {
        int key;
        int x, y;
        int size;
        StatStyle stats[StatCount];
        unsigned colors[ElementCount];
    };

    Settings Defaults();
    Settings& Get();

    std::string Serialize(const Settings& s);
    void Parse(const std::string& text, Settings& s);

    void Load();
    void Save();

    bool IsValidKey(int vk);
    std::string KeyName(int vk);
}
