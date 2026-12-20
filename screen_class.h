#pragma once
#include <cstring>
#include <string>
#include <vector>

inline std::string ScreenClassBytes(const char* className, const std::string& superName, const std::string& ctorDesc,
        const std::vector<std::string>& pauseNames) {
    std::string b;
    auto u1 = [&](int v) { b += static_cast<char>(v); };
    auto u2 = [&](int v) { u1(v >> 8); u1(v); };
    auto u4 = [&](int v) { u2(v >> 16); u2(v); };
    auto utf = [&](const std::string& s) { u1(1); u2(static_cast<int>(s.size())); b += s; };
    const bool withTitle = ctorDesc != "()V";
    const int pauses = static_cast<int>(pauseNames.size());

    u4(static_cast<int>(0xCAFEBABE)); u2(0); u2(50);
    u2(11 + pauses);
    utf(className);
    u1(7); u2(1);
    utf(superName);
    u1(7); u2(3);
    utf("<init>"); utf(ctorDesc);
    utf("Code");
    u1(12); u2(5); u2(6);
    u1(10); u2(4); u2(8);
    utf("()Z");
    for (const std::string& n : pauseNames) utf(n);

    u2(0x0021); u2(2); u2(4); u2(0); u2(0);
    auto method = [&](int name, int desc, int stack, int locals, std::initializer_list<int> code) {
        u2(1); u2(name); u2(desc); u2(1);
        u2(7); u4(12 + static_cast<int>(code.size())); u2(stack); u2(locals);
        u4(static_cast<int>(code.size()));
        for (int c : code) u1(c);
        u2(0); u2(0);
    };
    u2(1 + pauses);
    if (withTitle) method(5, 6, 2, 2, { 0x2A, 0x2B, 0xB7, 0, 9, 0xB1 });
    else method(5, 6, 1, 1, { 0x2A, 0xB7, 0, 9, 0xB1 });
    for (int i = 0; i < pauses; ++i) method(11 + i, 10, 1, 1, { 0x03, 0xAC });
    u2(0);
    return b;
}
