#pragma once
#include <cstddef>
#include <string>

namespace Http {
    struct Response {
        int status = 0;
        std::string body;
        std::string error;
    };

    bool Request(const std::string& url, Response& out, size_t maxBytes, const char* header = nullptr);
    bool Get(const std::string& url, std::string& body, size_t maxBytes);
    std::string Sha1Hex(const std::string& data);
}
