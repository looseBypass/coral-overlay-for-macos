#include <cctype>
#include <cstdio>
#include <regex>
#include <unordered_map>
#include <unordered_set>
#include "http.h"
#include "logger.h"
#include "mappings.h"
#include "platform.h"

namespace Mappings {
    namespace {
        Runtime g_runtime = Runtime::Mojang;
        std::unordered_map<std::string, std::string> g_classes, g_members;
        std::unordered_map<std::string, std::string> g_interClasses, g_interMembers;
        std::unordered_set<std::string> g_owners;

        constexpr size_t kMaxMappings = 64u * 1024 * 1024;

        bool ReadFile(const std::string& path, std::string& out) {
            FILE* f = Platform::OpenFile(path.c_str(), "rb");
            if (!f) return false;
            out.clear();
            char buf[64 * 1024];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < kMaxMappings) out.append(buf, n);
            fclose(f);
            return !out.empty();
        }

        bool WriteFile(const std::string& path, const std::string& data) {
            const std::string temp = path + ".tmp";
            FILE* f = Platform::OpenFile(temp.c_str(), "wb");
            if (!f) return false;
            const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
            fclose(f);
            return ok && (std::remove(path.c_str()), std::rename(temp.c_str(), path.c_str()) == 0);
        }

        std::string JsonString(const std::string& text, const char* key) {
            std::smatch m;
            const std::regex pattern(std::string("\"") + key + "\"\\s*:\\s*\"([^\"]*)\"");
            return std::regex_search(text, m, pattern) ? m[1].str() : std::string();
        }

        std::string EnclosingObject(const std::string& text, size_t at) {
            const size_t open = text.rfind('{', at), close = text.find('}', at);
            return open == std::string::npos || close == std::string::npos ? std::string() : text.substr(open, close - open + 1);
        }

        bool Download(const std::string& version, std::string& out, std::string& error) {
            std::string manifest;
            if (!Http::Get("https://piston-meta.mojang.com/mc/game/version_manifest_v2.json", manifest, 8u * 1024 * 1024)) {
                error = "elenco delle versioni di Mojang non raggiungibile";
                return false;
            }
            const size_t at = manifest.find("\"id\": \"" + version + "\"");
            const size_t at2 = at != std::string::npos ? at : manifest.find("\"id\":\"" + version + "\"");
            const std::string entry = at2 == std::string::npos ? std::string() : EnclosingObject(manifest, at2);
            const std::string url = JsonString(entry, "url");
            if (url.rfind("https://", 0) != 0) {
                error = "versione " + version + " sconosciuta a Mojang";
                return false;
            }
            std::string details;
            if (!Http::Get(url, details, 4u * 1024 * 1024)) {
                error = "dettagli della versione non raggiungibili";
                return false;
            }
            const size_t key = details.find("\"client_mappings\"");
            const std::string file = key == std::string::npos ? std::string() : EnclosingObject(details, details.find('{', key) + 1);
            const std::string fileUrl = JsonString(file, "url"), sha1 = JsonString(file, "sha1");
            if (fileUrl.rfind("https://", 0) != 0 || sha1.size() != 40) {
                error = "Mojang non pubblica i nomi di questa versione";
                return false;
            }
            if (!Http::Get(fileUrl, out, kMaxMappings)) {
                error = "download dei nomi interrotto";
                return false;
            }
            if (Http::Sha1Hex(out) != sha1) {
                error = "il file dei nomi scaricato non corrisponde";
                return false;
            }
            return true;
        }

        std::string TypeDesc(std::string type) {
            std::string dims;
            while (type.size() > 2 && type.compare(type.size() - 2, 2, "[]") == 0) {
                dims += '[';
                type.resize(type.size() - 2);
            }
            static const std::unordered_map<std::string, std::string> primitives = {
                { "void", "V" }, { "boolean", "Z" }, { "byte", "B" }, { "char", "C" }, { "short", "S" },
                { "int", "I" }, { "long", "J" }, { "float", "F" }, { "double", "D" } };
            const auto p = primitives.find(type);
            if (p != primitives.end()) return dims + p->second;
            for (char& c : type) if (c == '.') c = '/';
            return dims + "L" + type + ";";
        }

        std::string Slashes(std::string s) {
            for (char& c : s) if (c == '.') c = '/';
            return s;
        }

        void ParseMojang(const std::string& text) {
            std::string owner;
            bool wanted = false;
            size_t pos = 0;
            while (pos < text.size()) {
                size_t end = text.find('\n', pos);
                if (end == std::string::npos) end = text.size();
                std::string line = text.substr(pos, end - pos);
                pos = end + 1;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty() || line[0] == '#') continue;
                const size_t arrow = line.find(" -> ");
                if (arrow == std::string::npos) continue;
                if (line[0] != ' ') {
                    owner = Slashes(line.substr(0, arrow));
                    std::string obf = line.substr(arrow + 4);
                    if (!obf.empty() && obf.back() == ':') obf.pop_back();
                    g_classes[owner] = Slashes(obf);
                    wanted = g_owners.count(owner) != 0;
                    continue;
                }
                if (!wanted) continue;
                std::string left = line.substr(0, arrow);
                const std::string obf = line.substr(arrow + 4);
                size_t start = left.find_first_not_of(' ');
                for (int k = 0; k < 2 && start != std::string::npos; ++k) {
                    const size_t colon = left.find(':', start);
                    if (colon == std::string::npos || left.find_first_not_of("0123456789", start) != colon) break;
                    start = colon + 1;
                }
                left = left.substr(start);
                const size_t space = left.find(' ');
                if (space == std::string::npos) continue;
                const std::string type = left.substr(0, space);
                std::string rest = left.substr(space + 1);
                const size_t paren = rest.find('(');
                if (paren == std::string::npos) {
                    g_members[owner + "." + rest + ":" + TypeDesc(type)] = obf;
                    continue;
                }
                const size_t close = rest.find(')', paren);
                if (close == std::string::npos) continue;
                std::string desc = "(";
                const std::string args = rest.substr(paren + 1, close - paren - 1);
                for (size_t a = 0; a < args.size();) {
                    size_t comma = args.find(',', a);
                    if (comma == std::string::npos) comma = args.size();
                    desc += TypeDesc(args.substr(a, comma - a));
                    a = comma + 1;
                }
                desc += ")" + TypeDesc(type);
                g_members[owner + "." + rest.substr(0, paren) + desc] = obf;
            }
        }

        std::string Translate(const std::string& desc, Runtime to) {
            if (to == Runtime::Mojang) return desc;
            std::string out;
            for (size_t i = 0; i < desc.size(); ++i) {
                if (desc[i] != 'L') { out += desc[i]; continue; }
                const size_t semi = desc.find(';', i);
                if (semi == std::string::npos) return desc;
                std::string cls = desc.substr(i + 1, semi - i - 1);
                const auto obf = g_classes.find(cls);
                if (obf != g_classes.end()) {
                    cls = obf->second;
                    if (to == Runtime::Intermediary) {
                        const auto inter = g_interClasses.find(cls);
                        if (inter != g_interClasses.end()) cls = inter->second;
                    }
                }
                out += "L" + cls + ";";
                i = semi;
            }
            return out;
        }

        Member Lookup(const std::string& owner, const std::string& name, const std::string& desc, bool method) {
            if (g_runtime == Runtime::Mojang) return { name, desc };
            const std::string key = owner + "." + name + (method ? "" : ":") + desc;
            const auto found = g_members.find(key);
            const std::string obf = found != g_members.end() ? found->second : name;
            if (g_runtime == Runtime::Official) return { obf, Translate(desc, Runtime::Official) };
            const auto cls = g_classes.find(owner);
            const std::string obfDesc = Translate(desc, Runtime::Official);
            const auto inter = cls == g_classes.end() ? g_interMembers.end()
                : g_interMembers.find(cls->second + "." + obf + (method ? "" : ":") + obfDesc);
            return { inter != g_interMembers.end() ? inter->second : obf, Translate(desc, Runtime::Intermediary) };
        }
    }

    void Reset() {
        g_runtime = Runtime::Mojang;
        g_classes.clear();
        g_members.clear();
        g_interClasses.clear();
        g_interMembers.clear();
        g_owners.clear();
    }

    bool LoadMojang(const std::string& version, const std::vector<std::string>& owners, std::string& error) {
        for (char c : version) {
            if (!isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') {
                error = "nome di versione strano: " + version;
                return false;
            }
        }
        const std::string path = DataFile(("nomi-" + version + ".txt").c_str());
        std::string text;
        if (!ReadFile(path, text)) {
            Log("[nomi] scarico i nomi di Minecraft " + version + " da Mojang, solo la prima volta");
            if (!Download(version, text, error)) return false;
            if (!WriteFile(path, text)) Log("[nomi] non riesco a salvarli, li riscarichero' la prossima volta");
        }
        g_classes.clear();
        g_members.clear();
        g_owners = std::unordered_set<std::string>(owners.begin(), owners.end());
        ParseMojang(text);
        if (g_classes.empty()) {
            std::remove(path.c_str());
            error = "file dei nomi illeggibile";
            return false;
        }
        return true;
    }

    bool LoadIntermediary(const std::string& tiny) {
        g_interClasses.clear();
        g_interMembers.clear();
        std::unordered_set<std::string> obfOwners;
        for (const std::string& o : g_owners) {
            const auto c = g_classes.find(o);
            if (c != g_classes.end()) obfOwners.insert(c->second);
        }
        const bool v2 = tiny.rfind("tiny\t2", 0) == 0;
        std::string owner;
        size_t pos = 0;
        while (pos < tiny.size()) {
            size_t end = tiny.find('\n', pos);
            if (end == std::string::npos) end = tiny.size();
            std::string line = tiny.substr(pos, end - pos);
            pos = end + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> f;
            for (size_t a = 0;;) {
                const size_t tab = line.find('\t', a);
                f.push_back(line.substr(a, tab == std::string::npos ? std::string::npos : tab - a));
                if (tab == std::string::npos) break;
                a = tab + 1;
            }
            if (v2) {
                if (f.size() == 3 && f[0] == "c") { owner = f[1]; g_interClasses[f[1]] = f[2]; }
                else if (f.size() == 5 && f[0].empty() && (f[1] == "m" || f[1] == "f") && obfOwners.count(owner))
                    g_interMembers[owner + "." + f[3] + (f[1] == "f" ? ":" : "") + f[2]] = f[4];
            } else {
                if (f.size() == 3 && f[0] == "CLASS") g_interClasses[f[1]] = f[2];
                else if (f.size() == 5 && (f[0] == "METHOD" || f[0] == "FIELD") && obfOwners.count(f[1]))
                    g_interMembers[f[1] + "." + f[3] + (f[0] == "FIELD" ? ":" : "") + f[2]] = f[4];
            }
        }
        return !g_interClasses.empty();
    }

    void SetRuntime(Runtime runtime) { g_runtime = runtime; }
    Runtime CurrentRuntime() { return g_runtime; }

    std::string Class(const std::string& named) {
        if (g_runtime == Runtime::Mojang) return named;
        const std::string desc = Translate("L" + named + ";", g_runtime);
        return desc.substr(1, desc.size() - 2);
    }

    std::string Desc(const std::string& namedDesc) { return Translate(namedDesc, g_runtime); }

    Member Method(const std::string& owner, const std::string& name, const std::string& namedDesc) {
        return Lookup(owner, name, namedDesc, true);
    }

    Member Field(const std::string& owner, const std::string& name, const std::string& namedDesc) {
        return Lookup(owner, name, namedDesc, false);
    }
}
