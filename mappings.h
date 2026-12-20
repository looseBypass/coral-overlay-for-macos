#pragma once
#include <string>
#include <vector>

namespace Mappings {
    enum class Runtime { Mojang, Official, Intermediary };

    void Reset();
    bool LoadMojang(const std::string& version, const std::vector<std::string>& owners, std::string& error);
    bool LoadIntermediary(const std::string& tiny);
    void SetRuntime(Runtime runtime);
    Runtime CurrentRuntime();

    std::string Class(const std::string& named);
    std::string Desc(const std::string& namedDesc);

    struct Member { std::string name, desc; };
    Member Method(const std::string& owner, const std::string& name, const std::string& namedDesc);
    Member Field(const std::string& owner, const std::string& name, const std::string& namedDesc);
}
