#pragma once
#include <string>

namespace Draw {
    enum Font { Small, Body, Bold, Title, FontCount };

    bool Begin(int w, int h);
    void End();
    void Release();
#ifdef __APPLE__
    // fbo >= 0: bind that draw framebuffer; fbo < 0: keep currently bound framebuffer.
    void SetTargetFramebuffer(int fbo);
#endif

    float ScreenW();
    float ScreenH();
    float UiScale();

    void SetTransform(float originX, float originY, float scale);
    void SetAlpha(float alpha);

    void RoundRect(float x, float y, float w, float h, float r, unsigned color);
    void RoundOutline(float x, float y, float w, float h, float r, float thickness, unsigned color);
    void Shadow(float x, float y, float w, float h, float r, float size, unsigned color);
    void Gradient(float x, float y, float w, float h, unsigned tl, unsigned tr, unsigned br, unsigned bl);
    void Line(float x0, float y0, float x1, float y1, float thickness, unsigned color);

    constexpr char kDiscordLogo = 127;

    enum Align { Left, Center, Right };
    void Text(Font font, const std::string& text, float x, float y, unsigned color, Align align = Left);
    float TextWidth(Font font, const std::string& text);
    float TextHeight(Font font);

    unsigned WithAlpha(unsigned color, unsigned alpha);
    unsigned Mix(unsigned a, unsigned b, float t);
}
