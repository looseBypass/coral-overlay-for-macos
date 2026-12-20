#pragma once
#include <string>

namespace CoralStats {
    struct Stats {
        std::string name;
        long long kills = 0, deaths = 0, finalKills = 0, finalDeaths = 0;
        long long wins = 0, losses = 0, played = 0, bedsBroken = 0;
        long long winstreak = 0, maxWinstreak = 0, level = 0, rank = 0;
        std::string clan;
        double kd = 0, fkdr = 0;
        double winRate = 0;
    };

    bool IsValidName(const std::string& name);

    bool FetchStats(const std::string& name, Stats& out, std::string& outError);
}
