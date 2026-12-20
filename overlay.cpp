#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "overlay.h"
#include "config.h"
#include "coral_stats.h"
#include "draw.h"
#include "game.h"
#include "logger.h"
#include "name_tag.h"
#include "platform.h"

namespace Overlay {
    namespace {
        constexpr float kPad = 14, kTitleH = 36, kHeaderH = 22, kRowH = 23, kColGap = 20;
        constexpr float kMinNameW = 120;
        constexpr int kMaxRows = 16, kParallel = 3, kCacheSeconds = 300;
        constexpr unsigned kMuted = 0xFF8D909C, kSeparator = 0x1CFFFFFF;

        struct Row {
            std::string name;
            NameTag tag;
            bool loading = true;
            bool found = false;
            bool disguised = false;
            CoralStats::Stats st;
        };
        struct Cached { bool found; bool disguised; CoralStats::Stats st; time_t at; };

        bool g_open = false;
        uint64_t g_lastRefresh = 0;
        std::string g_self;
        std::atomic<unsigned> g_gen{ 0 };

        std::mutex g_mx;
        std::vector<Row> g_rows;
        std::map<std::string, Cached> g_cache;

        std::string Lower(std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        const Cached* FindCached(const std::string& key) {
            const auto it = g_cache.find(key);
            return it != g_cache.end() && std::difftime(std::time(nullptr), it->second.at) < kCacheSeconds ? &it->second : nullptr;
        }

        void FetchInto(const std::string& name, unsigned gen) {
            const std::string key = Lower(name);
            Cached c{};
            bool cached = false;
            {
                std::lock_guard<std::mutex> lock(g_mx);
                if (const Cached* hit = FindCached(key)) { c = *hit; cached = true; }
            }
            if (!cached) {
                std::string err;
                for (int attempt = 0; attempt < 2; ++attempt) {
                    c.found = CoralStats::FetchStats(name, c.st, err);
                    if (c.found || err.find("Troppe richieste") == std::string::npos) break;
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                }
                c.disguised = !c.found && err == "Giocatore non trovato.";
                c.at = std::time(nullptr);
            }
            std::lock_guard<std::mutex> lock(g_mx);
            if (!cached && (c.found || c.disguised)) g_cache[key] = c;
            if (gen != g_gen.load()) return;
            for (Row& r : g_rows) {
                if (Lower(r.name) != key) continue;
                r.loading = false;
                r.found = c.found;
                r.disguised = c.disguised;
                r.st = c.st;
                break;
            }
        }

        void StartWorkers(std::vector<std::string> todo, unsigned gen) {
            auto shared = std::make_shared<std::vector<std::string>>(std::move(todo));
            auto next = std::make_shared<std::atomic<size_t>>(0);
            const int workers = (std::min)(kParallel, static_cast<int>(shared->size()));
            for (int w = 0; w < workers; ++w) {
                std::thread([shared, next, gen]() {
                    for (size_t i = (*next)++; i < shared->size(); i = (*next)++) {
                        if (gen != g_gen.load()) return;
                        FetchInto((*shared)[i], gen);
                    }
                }).detach();
            }
        }

        void LogStyle(const Game::Player& p) {
            static std::set<std::string> seen;
            if (seen.size() >= 40) return;
            std::string style = "tab \"" + p.tabText + "\" squadra \"" + p.teamText + "\"";
            for (size_t at; (at = style.find(p.name)) != std::string::npos;) style.replace(at, p.name.size(), "*");
            if (seen.insert(style).second) Log("[nomi] " + style);
        }

        void Refresh(JNIEnv* env) {
            std::vector<std::string> names;
            std::vector<NameTag> tags;
            for (const auto& p : Game::OnlinePlayers(env)) {
                if (!CoralStats::IsValidName(p.name) || Lower(p.name) == g_self) continue;
                LogStyle(p);
                names.push_back(p.name);
                tags.push_back(ReadNameTag(p.name, p.tabText, p.teamText));
            }

            std::vector<std::string> todo;
            {
                std::lock_guard<std::mutex> lock(g_mx);
                if (names.size() == g_rows.size() && std::equal(names.begin(), names.end(), g_rows.begin(),
                        [](const std::string& n, const Row& r) { return n == r.name; })) {
                    for (size_t i = 0; i < tags.size(); ++i) g_rows[i].tag = tags[i];
                    return;
                }
                std::vector<Row> rebuilt;
                rebuilt.reserve(names.size());
                for (size_t i = 0; i < names.size(); ++i) {
                    const std::string& name = names[i];
                    Row row;
                    row.name = name;
                    const auto existing = std::find_if(g_rows.begin(), g_rows.end(),
                        [&](const Row& r) { return r.name == name && !r.loading; });
                    if (const Cached* hit = FindCached(Lower(name))) {
                        row.loading = false;
                        row.found = hit->found;
                        row.disguised = hit->disguised;
                        row.st = hit->st;
                    } else if (existing != g_rows.end()) {
                        row = *existing;
                    } else {
                        todo.push_back(name);
                    }
                    row.tag = tags[i];
                    rebuilt.push_back(std::move(row));
                }
                g_rows.swap(rebuilt);
                ++g_gen;
            }
            if (!todo.empty()) StartWorkers(std::move(todo), g_gen.load());
        }

        std::string Fixed2(double v) { char b[32]; snprintf(b, sizeof(b), "%.2f", v); return b; }

        std::string StatText(int stat, const CoralStats::Stats& s) {
            switch (stat) {
            case Config::Level:        return std::to_string(s.level);
            case Config::Winstreak:    return std::to_string(s.winstreak);
            case Config::Fkdr:         return Fixed2(s.fkdr);
            case Config::WinRate:      return std::to_string(std::llround(s.winRate)) + "%";
            case Config::FinalKills:   return std::to_string(s.finalKills);
            case Config::Wins:         return std::to_string(s.wins);
            case Config::MaxWinstreak: return std::to_string(s.maxWinstreak);
            case Config::Kd:           return Fixed2(s.kd);
            case Config::Kills:        return std::to_string(s.kills);
            case Config::Deaths:       return std::to_string(s.deaths);
            case Config::FinalDeaths:  return std::to_string(s.finalDeaths);
            case Config::Losses:       return std::to_string(s.losses);
            case Config::Played:       return std::to_string(s.played);
            case Config::BedsBroken:   return std::to_string(s.bedsBroken);
            case Config::Rank:         return s.rank > 0 ? "#" + std::to_string(s.rank) : "-";
            }
            return {};
        }

        unsigned StatColor(int stat, const CoralStats::Stats& s) {
            const Config::StatStyle& style = Config::Get().stats[stat];
            if (style.autoColor) {
                if (stat == Config::Level) return Config::BandColor(stat, static_cast<double>(s.level));
                if (stat == Config::Fkdr) return Config::BandColor(stat, s.fkdr);
                if (stat == Config::WinRate) return Config::BandColor(stat, s.winRate);
            }
            return style.color;
        }

        float DrawName(const Row& r, float x, float y, unsigned color) {
            float w = 0;
            if (!r.tag.rank.empty()) {
                if (color) Draw::Text(Draw::Bold, r.tag.rank, x, y, color);
                w = Draw::TextWidth(Draw::Bold, r.tag.rank) + 5;
            }
            if (color) Draw::Text(Draw::Body, r.name, x + w, y, color);
            return w + Draw::TextWidth(Draw::Body, r.name);
        }

        Row SampleRow(const char* name, NameTag tag, long long level, long long streak, double fkdr, double winRate, long long wins) {
            Row r;
            r.name = name;
            r.tag = std::move(tag);
            r.loading = false;
            r.found = true;
            CoralStats::Stats& s = r.st;
            s.level = level; s.winstreak = streak; s.maxWinstreak = streak * 3; s.fkdr = fkdr; s.winRate = winRate;
            s.wins = wins; s.losses = static_cast<long long>(wins * (100 / winRate - 1)); s.played = s.wins + s.losses;
            s.finalDeaths = s.losses; s.finalKills = static_cast<long long>(s.finalDeaths * fkdr);
            s.kills = s.finalKills * 2; s.deaths = s.kills; s.kd = 1.0;
            s.bedsBroken = s.wins; s.rank = 100000 / level;
            return r;
        }

        const std::vector<Row>& SampleRows() {
            static const std::vector<Row> rows = [] {
                std::vector<Row> v{ SampleRow("Esempio1", { 0xFF55FF55, "VIP" }, 812, 12, 7.31, 62, 1840),
                    SampleRow("Esempio2", { 0xFF5555FF, "" }, 264, 4, 3.08, 43, 530),
                    SampleRow("Esempio3", { 0xFFFFFF55, "" }, 91, 0, 1.12, 22, 96) };
                Row nick;
                nick.name = "Esempio4";
                nick.loading = false;
                nick.disguised = true;
                v.push_back(nick);
                return v;
            }();
            return rows;
        }
    }

    bool IsOpen() { return g_open; }

    void Toggle(JNIEnv* env) {
        if (g_open) return Close();
        g_open = true;
        g_self = Lower(Game::SelfName(env));
        g_lastRefresh = 0;
    }

    void Close() {
        g_open = false;
        std::lock_guard<std::mutex> lock(g_mx);
        ++g_gen;
        g_rows.clear();
    }

    void Update(JNIEnv* env) {
        const uint64_t now = Platform::NowMs();
        if (!g_open || now - g_lastRefresh < 1500) return;
        g_lastRefresh = now;
        Refresh(env);
    }

    Bounds DrawTable(bool preview) {
        const Config::Settings& cfg = Config::Get();
        std::vector<Row> rows;
        if (g_open) {
            std::lock_guard<std::mutex> lock(g_mx);
            rows = g_rows;
        }
        const bool samples = preview && rows.empty();
        if (samples) rows = SampleRows();
        const size_t total = rows.size();
        if (total > kMaxRows) rows.resize(kMaxRows);

        std::vector<int> cols;
        for (int i = 0; i < Config::StatCount; ++i) if (cfg.stats[i].shown) cols.push_back(i);

        const float ui = Draw::UiScale();
        const float wanted = std::round(ui * cfg.size) / 100;
        Draw::SetTransform(0, 0, wanted);

        const std::string count = samples ? "anteprima" : std::to_string(total) + (total == 1 ? " giocatore" : " giocatori");
        float nameW = (std::max)(kMinNameW, Draw::TextWidth(Draw::Small, "Giocatore"));
        std::vector<float> colW;
        for (int col : cols) colW.push_back(Draw::TextWidth(Draw::Small, Config::Info(col).header));
        std::vector<std::vector<std::string>> cells(rows.size());
        for (size_t i = 0; i < rows.size(); ++i) {
            nameW = (std::max)(nameW, DrawName(rows[i], 0, 0, 0));
            if (!rows[i].found) continue;
            for (size_t k = 0; k < cols.size(); ++k) {
                cells[i].push_back(StatText(cols[k], rows[i].st));
                colW[k] = (std::max)(colW[k], Draw::TextWidth(Draw::Body, cells[i][k]));
            }
        }
        float statsW = 0;
        for (float w : colW) statsW += kColGap + w;
        if (!cols.empty()) statsW = (std::max)(statsW, kColGap + Draw::TextWidth(Draw::Body, "Disguise"));
        const char* empty = "Nessun giocatore: entra in una partita";
        const float titleW = Draw::TextWidth(Draw::Bold, "Coral Overlay") + kColGap + Draw::TextWidth(Draw::Small, count);
        float innerW = (std::max)(nameW + statsW, titleW);
        if (rows.empty()) innerW = (std::max)(innerW, Draw::TextWidth(Draw::Body, empty));
        const float w = innerW + 2 * kPad;
        const float h = kTitleH + kHeaderH + (std::max)(rows.size(), size_t(1)) * kRowH + kPad - 4;

        const float fit = (std::min)(Draw::ScreenW() / w, Draw::ScreenH() / h);
        const float scale = fit < wanted ? std::floor(fit * 100) / 100 : wanted;
        Bounds b{};
        b.w = w * scale;
        b.h = h * scale;
        b.x = std::round((std::max)(0.0f, (std::min)(cfg.x * ui, Draw::ScreenW() - b.w)));
        b.y = std::round((std::max)(0.0f, (std::min)(cfg.y * ui, Draw::ScreenH() - b.h)));
        Draw::SetTransform(b.x, b.y, scale);

        Draw::RoundRect(0, 0, w, h, 10, cfg.colors[Config::Background]);
        Draw::Text(Draw::Bold, "Coral Overlay", kPad, 9, cfg.colors[Config::Accent]);
        Draw::Text(Draw::Small, count, w - kPad, 11, kMuted, Draw::Right);

        std::vector<float> right(cols.size());
        float x = w - kPad;
        for (size_t k = cols.size(); k-- > 0;) {
            right[k] = x;
            x -= colW[k] + kColGap;
        }
        Draw::Text(Draw::Small, "Giocatore", kPad, kTitleH, cfg.colors[Config::Header]);
        for (size_t k = 0; k < cols.size(); ++k)
            Draw::Text(Draw::Small, Config::Info(cols[k]).header, right[k], kTitleH, cfg.colors[Config::Header], Draw::Right);
        Draw::Gradient(kPad, kTitleH + kHeaderH - 2, w - 2 * kPad, 1 / scale, kSeparator, kSeparator, kSeparator, kSeparator);

        float y = kTitleH + kHeaderH + 1;
        if (rows.empty()) Draw::Text(Draw::Body, empty, kPad, y + 1, kMuted);
        for (size_t i = 0; i < rows.size(); ++i, y += kRowH) {
            const Row& r = rows[i];
            const unsigned disguise = cfg.colors[Config::Disguise];
            if (r.disguised) Draw::RoundRect(kPad - 7, y, w - 2 * kPad + 14, kRowH - 2, 5, Draw::WithAlpha(disguise, 0x22));
            DrawName(r, kPad, y + 1, r.tag.color ? r.tag.color : r.disguised ? disguise : cfg.colors[Config::Name]);
            if (r.found) {
                for (size_t k = 0; k < cols.size(); ++k)
                    Draw::Text(Draw::Body, cells[i][k], right[k], y + 1, StatColor(cols[k], r.st), Draw::Right);
            } else if (!cols.empty()) {
                const char* status = r.loading ? "..." : r.disguised ? "Disguise" : "n/d";
                Draw::Text(Draw::Body, status, w - kPad, y + 1, r.disguised ? disguise : kMuted, Draw::Right);
            }
        }
        return b;
    }
}
