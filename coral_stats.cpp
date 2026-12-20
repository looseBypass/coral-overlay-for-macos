#include "coral_stats.h"
#include <string>
#include <cstdio>
#include <cstdlib>
#include "http.h"
#include "logger.h"

static const char* kApiBase = "https://www.coralmc.it/api/v1/stats/";

static bool IsJsonWhitespace(char c) {
    return c == ' ' || c == 9 || c == 10 || c == 13;
}

static size_t JsonObjectEnd(const std::string& text, size_t start) {
    size_t depth = 0;
    bool inString = false;
    bool escaped = false;
    for (size_t i = start; i < text.size(); ++i) {
        const char c = text[i];
        if (inString) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') inString = false;
        } else if (c == '"') {
            inString = true;
        } else if (c == '{' || c == '[') {
            ++depth;
        } else if (c == '}' || c == ']') {
            if (--depth == 0) return i + 1;
        }
    }
    return std::string::npos;
}

static size_t JsonFindValue(const std::string& object, const std::string& key) {
    size_t i = 0;
    while (i < object.size() && IsJsonWhitespace(object[i])) ++i;
    if (i >= object.size() || object[i] != '{') return std::string::npos;
    ++i;
    while (i < object.size()) {
        while (i < object.size() && (IsJsonWhitespace(object[i]) || object[i] == ',')) ++i;
        if (i >= object.size() || object[i] == '}') break;
        if (object[i] != '"') return std::string::npos;
        const size_t keyStart = ++i;
        while (i < object.size() && object[i] != '"') {
            if (object[i] == '\\' && i + 1 < object.size()) ++i;
            ++i;
        }
        if (i >= object.size()) return std::string::npos;
        const std::string foundKey = object.substr(keyStart, i - keyStart);
        ++i;
        while (i < object.size() && IsJsonWhitespace(object[i])) ++i;
        if (i >= object.size() || object[i++] != ':') return std::string::npos;
        while (i < object.size() && IsJsonWhitespace(object[i])) ++i;
        if (foundKey == key) return i;
        if (i < object.size() && object[i] == '"') {
            ++i;
            while (i < object.size()) {
                if (object[i] == '\\') i += 2;
                else if (object[i++] == '"') break;
            }
        } else if (i < object.size() && (object[i] == '{' || object[i] == '[')) {
            const size_t end = JsonObjectEnd(object, i);
            if (end == std::string::npos) return std::string::npos;
            i = end;
        } else {
            while (i < object.size() && object[i] != ',' && object[i] != '}') ++i;
        }
    }
    return std::string::npos;
}

static long long JsonNumber(const std::string& object, const std::string& key) {
    const size_t p = JsonFindValue(object, key);
    if (p == std::string::npos) return 0;
    char* end = nullptr;
    const long long value = std::strtoll(object.c_str() + p, &end, 10);
    return end == object.c_str() + p ? 0 : value;
}

static bool JsonRawString(const std::string& object, const std::string& key, std::string& out) {
    out.clear();
    size_t p = JsonFindValue(object, key);
    if (p == std::string::npos || object[p] != '"') return false;
    for (++p; p < object.size(); ++p) {
        const char c = object[p];
        if (c == '\\' && p + 1 < object.size()) { out += c; out += object[++p]; continue; }
        if (c == '"') return true;
        if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    out.clear();
    return false;
}

static bool ApiGet(const std::string& path, std::string& outBody, int& outStatus) {
    Http::Response resp;
    if (!Http::Request(std::string(kApiBase) + path, resp, 1024 * 1024, "Accept: application/json")) {
        outBody = resp.error;
        outStatus = 0;
        return false;
    }
    outStatus = resp.status;
    outBody = std::move(resp.body);
    return true;
}

namespace CoralStats {
    bool IsValidName(const std::string& name) {
        if (name.size() < 3 || name.size() > 16) return false;
        for (unsigned char c : name) {
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
                return false;
        }
        return true;
    }

    bool FetchStats(const std::string& name, Stats& out, std::string& outError) {
        out = Stats{};
        outError.clear();
        if (!IsValidName(name)) {
            outError = "Nome Minecraft non valido.";
            return false;
        }

        std::string body;
        int status = 0;
        if (!ApiGet("bedwars/" + name, body, status)) {
            char buf[320];
            snprintf(buf, sizeof(buf), "[coral] richiesta fallita per %s: %.200s", name.c_str(), body.c_str());
            Log(buf);
            outError = "Richiesta a CoralMC fallita: " + body;
            return false;
        }

        std::string message;
        if (JsonRawString(body, "message", message)) {
            if (status == 404 || message == "User not found") outError = "Giocatore non trovato.";
            else outError = "CoralMC: " + message;
            return false;
        }
        if (status == 429) { outError = "Troppe richieste a CoralMC, riprova tra poco."; return false; }
        if (status < 200 || status >= 300 || JsonFindValue(body, "id_player") == std::string::npos) {
            outError = "CoralMC ha restituito HTTP " + std::to_string(status) + ".";
            return false;
        }

        out.name = name;
        out.kills = JsonNumber(body, "kills");
        out.deaths = JsonNumber(body, "deaths");
        out.finalKills = JsonNumber(body, "final_kills");
        out.finalDeaths = JsonNumber(body, "final_deaths");
        out.wins = JsonNumber(body, "wins");
        out.losses = JsonNumber(body, "losses");
        out.played = JsonNumber(body, "played");
        out.bedsBroken = JsonNumber(body, "beds_broken");
        out.winstreak = JsonNumber(body, "winstreak");
        out.maxWinstreak = JsonNumber(body, "h_winstreak");
        out.level = JsonNumber(body, "level");
        out.rank = JsonNumber(body, "level_rank");
        out.kd = out.deaths == 0 ? static_cast<double>(out.kills) : static_cast<double>(out.kills) / out.deaths;
        out.fkdr = out.finalDeaths == 0 ? static_cast<double>(out.finalKills)
            : static_cast<double>(out.finalKills) / out.finalDeaths;
        const long long finished = out.wins + out.losses;
        out.winRate = finished > 0 ? 100.0 * out.wins / finished : 0;
        if (!JsonRawString(body, "clan_name", out.clan) || out.clan.size() > 200) out.clan.clear();
        return true;
    }
}
