#include "name_tag.h"

namespace {
    constexpr unsigned kColors[16] = {
        0xFF000000, 0xFF0000AA, 0xFF00AA00, 0xFF00AAAA, 0xFFAA0000, 0xFFAA00AA, 0xFFFFAA00, 0xFFAAAAAA,
        0xFF555555, 0xFF5555FF, 0xFF55FF55, 0xFF55FFFF, 0xFFFF5555, 0xFFFF55FF, 0xFFFFFF55, 0xFFFFFFFF,
    };
    constexpr unsigned kDarkGreen = kColors[0x2], kGreen = kColors[0xA];

    bool IsLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
    bool IsDigit(char c) { return c >= '0' && c <= '9'; }
    bool IsNameChar(char c) { return IsLetter(c) || IsDigit(c) || c == '_'; }

    char SmallCap(unsigned cp) {
        constexpr unsigned caps[26] = { 0x1D00, 0x0299, 0x1D04, 0x1D05, 0x1D07, 0xA730, 0x0262, 0x029C, 0x026A, 0x1D0A,
            0x1D0B, 0x029F, 0x1D0D, 0x0274, 0x1D0F, 0x1D18, 0x01EB, 0x0280, 0xA731, 0x1D1B, 0x1D1C, 0x1D20, 0x1D21,
            0, 0x028F, 0x1D22 };
        for (int i = 0; i < 26; ++i) if (caps[i] == cp) return static_cast<char>('A' + i);
        return 0;
    }

    struct Plain { std::string text; std::string colors; };
    constexpr char kNone = 16;

    Plain Decode(const std::string& s) {
        Plain out;
        char color = kNone;
        for (size_t i = 0; i < s.size();) {
            const auto c = static_cast<unsigned char>(s[i]);
            size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            if (i + len > s.size()) break;
            unsigned cp = len == 1 ? c : c & (0x7F >> len);
            for (size_t k = 1; k < len; ++k) cp = cp << 6 | (s[i + k] & 0x3F);
            i += len;
            if (cp == 0xA7) {
                if (i >= s.size()) break;
                const char code = s[i] >= 'A' && s[i] <= 'Z' ? static_cast<char>(s[i] + 32) : s[i];
                if (IsDigit(code)) color = static_cast<char>(code - '0');
                else if (code >= 'a' && code <= 'f') color = static_cast<char>(code - 'a' + 10);
                else if (code == 'r') color = kNone;
                ++i;
                continue;
            }
            const char small = SmallCap(cp);
            out.text += small ? small : cp >= 32 && cp < 127 ? static_cast<char>(cp) : ' ';
            out.colors += color;
        }
        return out;
    }

    std::string RankIn(const std::string& prefix) {
        std::string rank;
        for (size_t i = 0; i < prefix.size();) {
            if (prefix[i] == ' ') { ++i; continue; }
            size_t end = prefix.find(' ', i);
            if (end == std::string::npos) end = prefix.size();
            size_t first = i, last = end;
            while (first < last && !IsLetter(prefix[first]) && !IsDigit(prefix[first])) ++first;
            while (last > first && !IsLetter(prefix[last - 1]) && !IsDigit(prefix[last - 1]) && prefix[last - 1] != '+') --last;
            int letters = 0;
            for (size_t k = first; k < last; ++k) letters += IsLetter(prefix[k]);
            if (letters > 1) rank += (rank.empty() ? "" : " ") + prefix.substr(first, last - first);
            i = end;
        }
        return rank;
    }

    struct Found { unsigned color = 0; std::string prefix; };

    Found Read(const std::string& text, const std::string& name) {
        const Plain p = Decode(text);
        size_t best = p.text.rfind(name);
        for (size_t at = best; at != std::string::npos; at = at ? p.text.rfind(name, at - 1) : std::string::npos) {
            const size_t end = at + name.size();
            if ((at == 0 || !IsNameChar(p.text[at - 1])) && (end >= p.text.size() || !IsNameChar(p.text[end]))) {
                best = at;
                break;
            }
        }
        if (best == std::string::npos) return {};
        const char c = p.colors[best];
        return { c == kNone ? 0 : kColors[static_cast<int>(c)], p.text.substr(0, best) };
    }
}

NameTag ReadNameTag(const std::string& name, const std::string& tabText, const std::string& teamText) {
    if (name.empty()) return {};
    const Found tab = Read(tabText, name), team = Read(teamText, name);
    NameTag tag;
    tag.color = tab.color ? tab.color : team.color;
    if (tag.color == kGreen || tag.color == kDarkGreen) {
        tag.rank = RankIn(tab.prefix);
        if (tag.rank.empty()) tag.rank = RankIn(team.prefix);
    }
    return tag;
}

std::string NameInTabText(const std::string& tabText) {
    const std::string text = Decode(tabText).text;
    for (size_t end = text.find_last_not_of(' '); end != std::string::npos;) {
        const size_t space = text.rfind(' ', end);
        const size_t start = space == std::string::npos ? 0 : space + 1;
        const std::string word = text.substr(start, end - start + 1);
        bool valid = word.size() >= 3;
        for (char c : word) valid = valid && IsNameChar(c);
        if (valid) return word;
        if (start == 0) break;
        end = text.find_last_not_of(' ', start - 1);
    }
    return text;
}
