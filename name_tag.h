#pragma once
#include <string>

struct NameTag {
    unsigned color = 0;
    std::string rank;

    bool operator==(const NameTag&) const = default;
};

NameTag ReadNameTag(const std::string& name, const std::string& tabText, const std::string& teamText);

std::string NameInTabText(const std::string& tabText);
