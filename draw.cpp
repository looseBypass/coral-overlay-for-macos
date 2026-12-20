#ifdef _WIN32
#include <windows.h>
#include <GL/gl.h>
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "gdi32.lib")
#elif defined(__APPLE__)
#define GL_SILENCE_DEPRECATION 1
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#ifndef APIENTRY
#define APIENTRY
#endif
#endif
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <list>
#include <vector>
#include "draw.h"
#include "discord_logo.h"
#include "logger.h"

namespace Draw {
    namespace {
        constexpr GLenum kClampToEdge = 0x812F, kTexture0 = 0x84C0, kActiveTexture = 0x84E0;
        constexpr GLenum kCurrentProgram = 0x8B8D, kFramebuffer = 0x8D40, kFramebufferBinding = 0x8CA6;
        constexpr GLenum kPixelUnpackBuffer = 0x88EC, kPixelUnpackBinding = 0x88EF;
        constexpr GLenum kContextProfileMask = 0x9126, kFramebufferSrgb = 0x8DB9;
        constexpr GLint kCoreProfileBit = 1;
        constexpr GLenum kDrawFramebuffer = 0x8CA9, kVertexArrayBinding = 0x85B5, kArrayBuffer = 0x8892, kArrayBufferBinding = 0x8894;
        constexpr GLenum kStreamDraw = 0x88E0, kSamplerBinding = 0x8919, kFuncAdd = 0x8006;
        constexpr GLenum kBlendSrcRgb = 0x80C9, kBlendDstRgb = 0x80C8, kBlendSrcAlpha = 0x80CB, kBlendDstAlpha = 0x80CA;
        constexpr GLenum kBlendEquationRgb = 0x8009, kBlendEquationAlpha = 0x883D, kRasterizerDiscard = 0x8C89;
        constexpr GLenum kVertexShader = 0x8B31, kFragmentShader = 0x8B30, kCompileStatus = 0x8B81, kLinkStatus = 0x8B82;
        constexpr GLenum kR8 = 0x8229;

        using ActiveTextureFn = void(APIENTRY*)(GLenum);
        using UseProgramFn = void(APIENTRY*)(GLuint);
        using BindFn = void(APIENTRY*)(GLenum, GLuint);
        ActiveTextureFn glActiveTexture_ = nullptr;
        UseProgramFn glUseProgram_ = nullptr;
        BindFn glBindFramebuffer_ = nullptr, glBindBuffer_ = nullptr, glBindSampler_ = nullptr;

        struct CoreGl {
            GLuint(APIENTRY* CreateShader)(GLenum);
            void(APIENTRY* ShaderSource)(GLuint, GLsizei, const char* const*, const GLint*);
            void(APIENTRY* CompileShader)(GLuint);
            void(APIENTRY* GetShaderiv)(GLuint, GLenum, GLint*);
            void(APIENTRY* GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, char*);
            GLuint(APIENTRY* CreateProgram)();
            void(APIENTRY* AttachShader)(GLuint, GLuint);
            void(APIENTRY* BindAttribLocation)(GLuint, GLuint, const char*);
            void(APIENTRY* LinkProgram)(GLuint);
            void(APIENTRY* GetProgramiv)(GLuint, GLenum, GLint*);
            void(APIENTRY* DeleteShader)(GLuint);
            void(APIENTRY* DeleteProgram)(GLuint);
            GLint(APIENTRY* GetUniformLocation)(GLuint, const char*);
            void(APIENTRY* Uniform1i)(GLint, GLint);
            void(APIENTRY* Uniform2f)(GLint, float, float);
            void(APIENTRY* GenVertexArrays)(GLsizei, GLuint*);
            void(APIENTRY* BindVertexArray)(GLuint);
            void(APIENTRY* DeleteVertexArrays)(GLsizei, const GLuint*);
            void(APIENTRY* GenBuffers)(GLsizei, GLuint*);
            void(APIENTRY* DeleteBuffers)(GLsizei, const GLuint*);
            void(APIENTRY* BufferData)(GLenum, ptrdiff_t, const void*, GLenum);
            void(APIENTRY* VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
            void(APIENTRY* EnableVertexAttribArray)(GLuint);
            void(APIENTRY* BlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
            void(APIENTRY* BlendEquationSeparate)(GLenum, GLenum);
        } gl_{};
        GLuint g_program = 0, g_vao = 0, g_vbo = 0;
        GLint g_screenUniform = -1, g_texturedUniform = -1, g_atlasUniform = -1;

#ifdef _WIN32
        using GlContext = HGLRC;
        GlContext CurrentGlContext() { return wglGetCurrentContext(); }

        template <class F> void LoadGl(F& out, const char* name) {
            const PROC p = wglGetProcAddress(name);
            const auto v = reinterpret_cast<INT_PTR>(p);
            out = v >= -1 && v <= 3 ? nullptr : reinterpret_cast<F>(p);
        }
#define GL_BASE(fn) gl##fn
#else
        struct BaseGl {
            void(APIENTRY* GetIntegerv)(GLenum, GLint*);
            void(APIENTRY* GetBooleanv)(GLenum, GLboolean*);
            GLboolean(APIENTRY* IsEnabled)(GLenum);
            GLenum(APIENTRY* GetError)();
            const GLubyte*(APIENTRY* GetString)(GLenum);
            void(APIENTRY* Enable)(GLenum);
            void(APIENTRY* Disable)(GLenum);
            void(APIENTRY* Viewport)(GLint, GLint, GLsizei, GLsizei);
            void(APIENTRY* ColorMask)(GLboolean, GLboolean, GLboolean, GLboolean);
            void(APIENTRY* PixelStorei)(GLenum, GLint);
            void(APIENTRY* GenTextures)(GLsizei, GLuint*);
            void(APIENTRY* DeleteTextures)(GLsizei, const GLuint*);
            void(APIENTRY* BindTexture)(GLenum, GLuint);
            void(APIENTRY* TexParameteri)(GLenum, GLenum, GLint);
            void(APIENTRY* TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
            void(APIENTRY* DrawArrays)(GLenum, GLint, GLsizei);
        } bgl_{};

        void* g_glLib = nullptr;
        bool g_usingGla = false;

        void* FindGlaLib() {
            const uint32_t count = _dyld_image_count();
            for (uint32_t i = 0; i < count; ++i) {
                const char* name = _dyld_get_image_name(i);
                if (name && std::strstr(name, "libgla")) {
                    if (void* h = dlopen(name, RTLD_NOLOAD | RTLD_LAZY)) return h;
                }
            }
            return nullptr;
        }

        void* ActiveGlLib() {
            if (g_glLib) return g_glLib;
            if (void* gla = FindGlaLib()) {
                g_glLib = gla;
                g_usingGla = true;
                Log("[draw] rilevata libgla.dylib (OpenGL su Metal)");
                return g_glLib;
            }
            g_glLib = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY | RTLD_LOCAL);
            return g_glLib;
        }

        template <class F> void LoadGl(F& out, const char* name) {
            void* lib = ActiveGlLib();
            void* sym = lib ? dlsym(lib, name) : nullptr;
            if (!sym) sym = dlsym(RTLD_DEFAULT, name);
            out = reinterpret_cast<F>(sym);
        }

        bool EnsureBaseGl() {
            if (bgl_.GetIntegerv) return true;
            ActiveGlLib();
            bool ok = true;
            auto load = [&](auto& out, const char* name) { LoadGl(out, name); ok &= (out != nullptr); };
            load(bgl_.GetIntegerv, "glGetIntegerv");
            load(bgl_.GetBooleanv, "glGetBooleanv");
            load(bgl_.IsEnabled, "glIsEnabled");
            load(bgl_.GetError, "glGetError");
            load(bgl_.GetString, "glGetString");
            load(bgl_.Enable, "glEnable");
            load(bgl_.Disable, "glDisable");
            load(bgl_.Viewport, "glViewport");
            load(bgl_.ColorMask, "glColorMask");
            load(bgl_.PixelStorei, "glPixelStorei");
            load(bgl_.GenTextures, "glGenTextures");
            load(bgl_.DeleteTextures, "glDeleteTextures");
            load(bgl_.BindTexture, "glBindTexture");
            load(bgl_.TexParameteri, "glTexParameteri");
            load(bgl_.TexImage2D, "glTexImage2D");
            load(bgl_.DrawArrays, "glDrawArrays");
            if (!ok) Log("[draw] impossibile risolvere le funzioni base OpenGL");
            return ok;
        }

        using GlContext = void*;
        GlContext CurrentGlContext() {
            if (!EnsureBaseGl()) return nullptr;
            if (CGLContextObj ctx = CGLGetCurrentContext()) return static_cast<void*>(ctx);
            if (g_usingGla && bgl_.GetString && bgl_.GetString(GL_VERSION) != nullptr) {
                return reinterpret_cast<void*>(static_cast<uintptr_t>(1));
            }
            return nullptr;
        }
#define GL_BASE(fn) bgl_.fn
#endif

        constexpr int kSuper = 4, kFirst = 32, kLast = kDiscordLogo, kGlyphs = kLast - kFirst + 1;
        struct FontSpec { float size; int weight; };
        constexpr FontSpec kFonts[FontCount] = { { 13.0f, 400 }, { 14.5f, 400 }, { 14.5f, 600 }, { 21.0f, 600 } };

        constexpr float kLogoSize = 1.35f;

        struct Glyph { short x, y, w; };
        struct Face { Glyph glyphs[kGlyphs][kSuper]; float advance[kGlyphs]; int height; };
        struct Atlas { int key, size, shifts; GLuint texture; Face faces[FontCount]; };

        GlContext g_context = nullptr;
        bool g_compatible = false, g_core = false;
#ifdef __APPLE__
        int g_targetFbo = 0;
#endif
        std::list<Atlas> g_atlases;
        Atlas* g_atlas = nullptr;

        float g_w = 0, g_h = 0, g_ox = 0, g_oy = 0, g_scale = 1, g_alpha = 1;
        GLint g_savedProgram = 0, g_savedFramebuffer = 0;

        struct Vertex { float x, y, u, v; unsigned char r, g, b, a; };
        struct Rgba { unsigned char r, g, b, a; };
        std::vector<Vertex> g_batch;
        bool g_batchTextured = false;
        GLuint g_batchTexture = 0;
        Rgba g_color{};

        void Flush() {
            if (g_batch.empty()) return;
            if (g_core) {
                gl_.Uniform1i(g_texturedUniform, g_batchTextured ? 1 : 0);
                if (g_batchTextured) GL_BASE(BindTexture)(GL_TEXTURE_2D, g_batchTexture);
                gl_.BufferData(kArrayBuffer, static_cast<ptrdiff_t>(g_batch.size() * sizeof(Vertex)), g_batch.data(), kStreamDraw);
                GL_BASE(DrawArrays)(GL_TRIANGLES, 0, static_cast<GLsizei>(g_batch.size()));
            } else {
                if (g_batchTextured) {
                    glEnable(GL_TEXTURE_2D);
                    glBindTexture(GL_TEXTURE_2D, g_batchTexture);
                }
                glBegin(GL_TRIANGLES);
                for (const Vertex& v : g_batch) {
                    glColor4ub(v.r, v.g, v.b, v.a);
                    if (g_batchTextured) glTexCoord2f(v.u, v.v);
                    glVertex2f(v.x, v.y);
                }
                glEnd();
                if (g_batchTextured) glDisable(GL_TEXTURE_2D);
            }
            g_batch.clear();
        }

        void Use(bool textured, GLuint texture = 0) {
            if (!g_batch.empty() && (textured != g_batchTextured || (textured && texture != g_batchTexture))) Flush();
            g_batchTextured = textured;
            g_batchTexture = texture;
        }

        Vertex At(float x, float y, float u = 0, float v = 0) { return { x, y, u, v, g_color.r, g_color.g, g_color.b, g_color.a }; }
        void Triangle(const Vertex& a, const Vertex& b, const Vertex& c) { g_batch.push_back(a); g_batch.push_back(b); g_batch.push_back(c); }
        void Quad(const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d) { Triangle(a, b, c); Triangle(a, c, d); }

        int ScaleKey(float scale) { return (std::max)(1, static_cast<int>(std::lround(scale * 100))); }

#ifdef _WIN32
        void DrawLogo(HDC dc, int left, int top, float side) {
            std::vector<POINT> points;
            for (const LogoPoint& p : kLogoPoints)
                points.push_back({ left + std::lround(p.x * side / 2400), top + std::lround(p.y * side / 2400) });
            SelectObject(dc, GetStockObject(WHITE_BRUSH));
            SelectObject(dc, GetStockObject(NULL_PEN));
            PolyPolygon(dc, points.data(), kLogoParts, static_cast<int>(std::size(kLogoParts)));
        }
#else
        void DrawLogoCg(CGContextRef cg, int canvasH, int left, float top, float side) {
            CGContextBeginPath(cg);
            size_t idx = 0;
            for (int count : kLogoParts) {
                for (int i = 0; i < count; ++i, ++idx) {
                    const CGFloat px = static_cast<CGFloat>(left) + kLogoPoints[idx].x * side / 2400.0f;
                    const CGFloat py = static_cast<CGFloat>(canvasH) - (top + kLogoPoints[idx].y * side / 2400.0f);
                    if (i == 0) CGContextMoveToPoint(cg, px, py);
                    else CGContextAddLineToPoint(cg, px, py);
                }
                CGContextClosePath(cg);
            }
            CGContextEOFillPath(cg);
        }
#endif

        void Bake(Atlas& atlas, float scale) {
            atlas.size = scale > 1.2f ? 2048 : 1024;
            atlas.shifts = scale > 2 ? 1 : kSuper;
            std::vector<unsigned char> alpha(static_cast<size_t>(atlas.size) * atlas.size);

            const int canvasW = static_cast<int>(40 * scale + 8) * kSuper, canvasH = static_cast<int>(40 * scale + 8) * kSuper;
#ifdef _WIN32
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            info.bmiHeader.biWidth = canvasW;
            info.bmiHeader.biHeight = -canvasH;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            void* bits = nullptr;
            HDC dc = CreateCompatibleDC(nullptr);
            HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            HGDIOBJ oldBitmap = bitmap ? SelectObject(dc, bitmap) : nullptr;
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));

            int x = 1, y = 1;
            for (int f = 0; f < FontCount; ++f) {
                HFONT font = CreateFontW(-static_cast<int>(std::lround(kFonts[f].size * scale * kSuper)), 0, 0, 0,
                    kFonts[f].weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                    ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
                HGDIOBJ oldFont = SelectObject(dc, font);
                TEXTMETRICW metrics{};
                GetTextMetricsW(dc, &metrics);
                Face& face = atlas.faces[f];
                face.height = (std::min)(metrics.tmHeight / kSuper + 1, static_cast<LONG>(canvasH / kSuper));
                const int baseline = (metrics.tmAscent + kSuper / 2) / kSuper;
                const int top = baseline * kSuper - metrics.tmAscent;
                for (int c = 0; c < kGlyphs; ++c) {
                    const wchar_t ch = static_cast<wchar_t>(kFirst + c);
                    SIZE size{};
                    const float logo = kFonts[f].size * scale * kSuper * kLogoSize;
                    if (ch == kDiscordLogo) size.cx = std::lround(logo);
                    else GetTextExtentPoint32W(dc, &ch, 1, &size);
                    face.advance[c] = static_cast<float>(size.cx) / kSuper;
                    const int w = (std::min)(static_cast<int>(size.cx) / kSuper + 4, canvasW / kSuper);
                    for (int shift = 0; shift < kSuper; ++shift) {
                        Glyph& g = face.glyphs[c][shift];
                        if (shift >= atlas.shifts) { g = face.glyphs[c][0]; continue; }
                        if (x + w + 1 > atlas.size) { x = 1; y += face.height + 1; }
                        g = { static_cast<short>(x), static_cast<short>(y), static_cast<short>(w) };
                        if (!bits || y + face.height + 1 > atlas.size) { g.w = 0; continue; }
                        std::memset(bits, 0, static_cast<size_t>(canvasW) * canvasH * 4);
                        if (ch == kDiscordLogo) DrawLogo(dc, kSuper + shift, static_cast<int>(face.height * kSuper - logo) / 2, logo);
                        else TextOutW(dc, kSuper + shift, top, &ch, 1);
                        GdiFlush();
                        const auto* px = static_cast<const unsigned char*>(bits);
                        for (int gy = 0; gy < face.height; ++gy) {
                            for (int gx = 0; gx < w; ++gx) {
                                int sum = 0;
                                for (int sy = 0; sy < kSuper; ++sy)
                                    for (int sx = 0; sx < kSuper; ++sx)
                                        sum += px[((gy * kSuper + sy) * canvasW + gx * kSuper + sx) * 4 + 1];
                                alpha[static_cast<size_t>(y + gy) * atlas.size + x + gx] = static_cast<unsigned char>(
                                    std::lround(255.0 * std::pow(sum / (255.0 * kSuper * kSuper), 0.75)));
                            }
                        }
                        x += w + 1;
                    }
                }
                x = 1;
                y += face.height + 1;
                SelectObject(dc, oldFont);
                DeleteObject(font);
            }
            if (bitmap) {
                SelectObject(dc, oldBitmap);
                DeleteObject(bitmap);
            }
            DeleteDC(dc);
#else
            std::vector<unsigned char> canvas(static_cast<size_t>(canvasW) * canvasH, 0);
            CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceGray();
            CGContextRef cg = CGBitmapContextCreate(canvas.data(), canvasW, canvasH, 8, canvasW, colorSpace, kCGImageAlphaNone);
            CGColorSpaceRelease(colorSpace);
            if (cg) {
                CGContextSetAllowsAntialiasing(cg, true);
                CGContextSetShouldAntialias(cg, true);
                CGContextSetAllowsFontSmoothing(cg, false);
                CGContextSetShouldSmoothFonts(cg, false);
                CGContextSetAllowsFontSubpixelPositioning(cg, true);
                CGContextSetShouldSubpixelPositionFonts(cg, true);
            }

            int x = 1, y = 1;
            for (int f = 0; f < FontCount; ++f) {
                const CGFloat fontPx = static_cast<CGFloat>(kFonts[f].size * scale * kSuper);
                const CTFontUIFontType uiType = kFonts[f].weight >= 600 ? kCTFontUIFontEmphasizedSystem : kCTFontUIFontSystem;
                CTFontRef font = CTFontCreateUIFontForLanguage(uiType, fontPx, nullptr);
                if (!font) font = CTFontCreateWithName(CFSTR("Helvetica Neue"), fontPx, nullptr);

                const CGFloat ascent = font ? CTFontGetAscent(font) : fontPx * 0.8f;
                const CGFloat descent = font ? CTFontGetDescent(font) : fontPx * 0.2f;
                const int metricHeight = static_cast<int>(std::ceil(ascent + descent));
                Face& face = atlas.faces[f];
                face.height = (std::min)(metricHeight / kSuper + 1, canvasH / kSuper);
                const int baseline = (static_cast<int>(std::lround(ascent)) + kSuper / 2) / kSuper;
                const CGFloat cgBaselineY = static_cast<CGFloat>(canvasH - baseline * kSuper);

                for (int c = 0; c < kGlyphs; ++c) {
                    const UniChar ch = static_cast<UniChar>(kFirst + c);
                    const float logo = kFonts[f].size * scale * kSuper * kLogoSize;
                    CGGlyph cgGlyph = 0;
                    bool hasGlyph = false;
                    double advancePx = 0;
                    if (ch == static_cast<UniChar>(kDiscordLogo)) {
                        advancePx = std::lround(logo);
                    } else if (font) {
                        hasGlyph = CTFontGetGlyphsForCharacters(font, &ch, &cgGlyph, 1);
                        CGSize adv{};
                        if (hasGlyph) advancePx = CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &cgGlyph, &adv, 1);
                    }
                    face.advance[c] = static_cast<float>(advancePx) / kSuper;
                    const int w = (std::min)(static_cast<int>(std::ceil(advancePx)) / kSuper + 4, canvasW / kSuper);
                    for (int shift = 0; shift < kSuper; ++shift) {
                        Glyph& g = face.glyphs[c][shift];
                        if (shift >= atlas.shifts) { g = face.glyphs[c][0]; continue; }
                        if (x + w + 1 > atlas.size) { x = 1; y += face.height + 1; }
                        g = { static_cast<short>(x), static_cast<short>(y), static_cast<short>(w) };
                        if (!cg || y + face.height + 1 > atlas.size) { g.w = 0; continue; }
                        std::memset(canvas.data(), 0, static_cast<size_t>(face.height * kSuper) * canvasW);
                        CGContextSetGrayFillColor(cg, 1.0, 1.0);
                        if (ch == static_cast<UniChar>(kDiscordLogo)) {
                            DrawLogoCg(cg, canvasH, kSuper + shift, (face.height * kSuper - logo) * 0.5f, logo);
                        } else if (hasGlyph) {
                            const CGPoint pos = CGPointMake(static_cast<CGFloat>(kSuper + shift), cgBaselineY);
                            CTFontDrawGlyphs(font, &cgGlyph, &pos, 1, cg);
                        }
                        for (int gy = 0; gy < face.height; ++gy) {
                            for (int gx = 0; gx < w; ++gx) {
                                int sum = 0;
                                for (int sy = 0; sy < kSuper; ++sy)
                                    for (int sx = 0; sx < kSuper; ++sx)
                                        sum += canvas[(gy * kSuper + sy) * canvasW + gx * kSuper + sx];
                                alpha[static_cast<size_t>(y + gy) * atlas.size + x + gx] = static_cast<unsigned char>(
                                    std::lround(255.0 * std::pow(sum / (255.0 * kSuper * kSuper), 0.75)));
                            }
                        }
                        x += w + 1;
                    }
                }
                x = 1;
                y += face.height + 1;
                if (font) CFRelease(font);
            }
            if (cg) CGContextRelease(cg);
#endif

            Flush();
            GL_BASE(GenTextures)(1, &atlas.texture);
            GL_BASE(BindTexture)(GL_TEXTURE_2D, atlas.texture);
            GL_BASE(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            GL_BASE(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            GL_BASE(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kClampToEdge);
            GL_BASE(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kClampToEdge);
            GLint unpack = 0;
            if (glBindBuffer_) { GL_BASE(GetIntegerv)(kPixelUnpackBinding, &unpack); glBindBuffer_(kPixelUnpackBuffer, 0); }
            GL_BASE(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
            GL_BASE(PixelStorei)(GL_UNPACK_ROW_LENGTH, 0);
            GL_BASE(PixelStorei)(GL_UNPACK_SKIP_ROWS, 0);
            GL_BASE(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 0);
            if (g_core) GL_BASE(TexImage2D)(GL_TEXTURE_2D, 0, kR8, atlas.size, atlas.size, 0, GL_RED, GL_UNSIGNED_BYTE, alpha.data());
            else GL_BASE(TexImage2D)(GL_TEXTURE_2D, 0, GL_ALPHA, atlas.size, atlas.size, 0, GL_ALPHA, GL_UNSIGNED_BYTE, alpha.data());
            if (glBindBuffer_) glBindBuffer_(kPixelUnpackBuffer, static_cast<GLuint>(unpack));
        }

        void UseAtlas(float scale) {
            const int key = ScaleKey(scale);
            if (g_atlas && g_atlas->key == key) return;
            auto it = std::find_if(g_atlases.begin(), g_atlases.end(), [&](const Atlas& a) { return a.key == key; });
            if (it != g_atlases.end()) {
                g_atlases.splice(g_atlases.begin(), g_atlases, it);
            } else {
                Flush();
                while (g_atlases.size() >= 4) {
                    GL_BASE(DeleteTextures)(1, &g_atlases.back().texture);
                    g_atlases.pop_back();
                }
                g_atlases.emplace_front();
                g_atlases.front().key = key;
                Bake(g_atlases.front(), key / 100.0f);
            }
            g_atlas = &g_atlases.front();
        }

        int GlyphIndex(char c) { return c >= kFirst && c <= kLast ? c - kFirst : '?' - kFirst; }

        void SetColor(unsigned argb, float alpha = 1) {
            const float a = ((argb >> 24) & 0xFF) * g_alpha * alpha;
            g_color = { static_cast<unsigned char>((argb >> 16) & 0xFF), static_cast<unsigned char>((argb >> 8) & 0xFF),
                static_cast<unsigned char>(argb & 0xFF), static_cast<unsigned char>(std::lround((std::clamp)(a, 0.0f, 255.0f))) };
        }

        struct PathPoint { float cx, cy, dx, dy; };
        struct Path {
            std::vector<PathPoint> points;
            float radius;
            Draw::Vertex At(size_t i, float offset) const {
                const PathPoint& p = points[i % points.size()];
                const float r = radius + offset;
                return Draw::At(p.cx + p.dx * r, p.cy + p.dy * r);
            }
        };
        Path MakePath(float x, float y, float w, float h, float r) {
            x = g_ox + x * g_scale; y = g_oy + y * g_scale; w *= g_scale; h *= g_scale;
            r = (std::max)(0.5f, (std::min)(r * g_scale, (std::min)(w, h) / 2));
            const int steps = (std::max)(3, (std::min)(20, static_cast<int>(r * 0.7f) + 3));
            const float centers[4][2] = { { x + w - r, y + r }, { x + w - r, y + h - r }, { x + r, y + h - r }, { x + r, y + r } };
            Path path;
            path.radius = r;
            for (int c = 0; c < 4; ++c) {
                for (int i = 0; i <= steps; ++i) {
                    const float a = (c - 1 + static_cast<float>(i) / steps) * 1.57079633f;
                    path.points.push_back({ centers[c][0], centers[c][1], std::cos(a), std::sin(a) });
                }
            }
            return path;
        }
        void Ring(const Path& path, unsigned color, float inner, float innerAlpha, float outer, float outerAlpha) {
            Use(false);
            SetColor(color, innerAlpha); Vertex a = path.At(0, inner);
            SetColor(color, outerAlpha); Vertex b = path.At(0, outer);
            for (size_t i = 1; i <= path.points.size(); ++i) {
                SetColor(color, innerAlpha); const Vertex c = path.At(i, inner);
                SetColor(color, outerAlpha); const Vertex d = path.At(i, outer);
                Quad(a, b, d, c);
                a = c;
                b = d;
            }
        }

        struct CoreState {
            GLint program, vao, buffer, activeTexture, texture, sampler, framebuffer, viewport[4];
            GLint blend[6], unpack[5];
            GLboolean colorMask[4];
            GLboolean enabled[9];
        } g_saved{};
        constexpr GLenum kCoreCaps[9] = { GL_BLEND, GL_DEPTH_TEST, GL_CULL_FACE, GL_SCISSOR_TEST, GL_STENCIL_TEST,
            kFramebufferSrgb, GL_COLOR_LOGIC_OP, GL_POLYGON_OFFSET_FILL, kRasterizerDiscard };
        constexpr GLenum kUnpack[5] = { GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS,
            kPixelUnpackBinding };

        const char* const kVertexSource = R"(#version 150
in vec2 pos;
in vec2 uv;
in vec4 color;
uniform vec2 screen;
out vec2 vUv;
out vec4 vColor;
void main() {
    vUv = uv;
    vColor = color;
    gl_Position = vec4(pos.x / screen.x * 2.0 - 1.0, 1.0 - pos.y / screen.y * 2.0, 0.0, 1.0);
})";
        const char* const kFragmentSource = R"(#version 150
in vec2 vUv;
in vec4 vColor;
uniform sampler2D atlas;
uniform int textured;
out vec4 outColor;
void main() {
    float coverage = textured != 0 ? texture(atlas, vUv).r : 1.0;
    outColor = vec4(vColor.rgb, vColor.a * coverage);
})";

        template <class F> bool LoadAll(F& out, const char* name) { LoadGl(out, name); return out != nullptr; }

        bool LoadCore() {
            bool ok = true;
            ok &= LoadAll(gl_.CreateShader, "glCreateShader");
            ok &= LoadAll(gl_.ShaderSource, "glShaderSource");
            ok &= LoadAll(gl_.CompileShader, "glCompileShader");
            ok &= LoadAll(gl_.GetShaderiv, "glGetShaderiv");
            ok &= LoadAll(gl_.GetShaderInfoLog, "glGetShaderInfoLog");
            ok &= LoadAll(gl_.CreateProgram, "glCreateProgram");
            ok &= LoadAll(gl_.AttachShader, "glAttachShader");
            ok &= LoadAll(gl_.BindAttribLocation, "glBindAttribLocation");
            ok &= LoadAll(gl_.LinkProgram, "glLinkProgram");
            ok &= LoadAll(gl_.GetProgramiv, "glGetProgramiv");
            ok &= LoadAll(gl_.DeleteShader, "glDeleteShader");
            ok &= LoadAll(gl_.DeleteProgram, "glDeleteProgram");
            ok &= LoadAll(gl_.GetUniformLocation, "glGetUniformLocation");
            ok &= LoadAll(gl_.Uniform1i, "glUniform1i");
            ok &= LoadAll(gl_.Uniform2f, "glUniform2f");
            ok &= LoadAll(gl_.GenVertexArrays, "glGenVertexArrays");
            ok &= LoadAll(gl_.BindVertexArray, "glBindVertexArray");
            ok &= LoadAll(gl_.DeleteVertexArrays, "glDeleteVertexArrays");
            ok &= LoadAll(gl_.GenBuffers, "glGenBuffers");
            ok &= LoadAll(gl_.DeleteBuffers, "glDeleteBuffers");
            ok &= LoadAll(gl_.BufferData, "glBufferData");
            ok &= LoadAll(gl_.VertexAttribPointer, "glVertexAttribPointer");
            ok &= LoadAll(gl_.EnableVertexAttribArray, "glEnableVertexAttribArray");
            ok &= LoadAll(gl_.BlendFuncSeparate, "glBlendFuncSeparate");
            ok &= LoadAll(gl_.BlendEquationSeparate, "glBlendEquationSeparate");
            return ok && glActiveTexture_ && glUseProgram_ && glBindFramebuffer_ && glBindBuffer_;
        }

        GLuint Compile(GLenum type, const char* source) {
            const GLuint shader = gl_.CreateShader(type);
            gl_.ShaderSource(shader, 1, &source, nullptr);
            gl_.CompileShader(shader);
            GLint done = 0;
            gl_.GetShaderiv(shader, kCompileStatus, &done);
            if (!done) {
                char text[512] = {};
                gl_.GetShaderInfoLog(shader, sizeof(text) - 1, nullptr, text);
                Log(std::string("[draw] shader non compilato: ") + text);
                gl_.DeleteShader(shader);
                return 0;
            }
            return shader;
        }

        bool CreateCoreObjects() {
            const GLuint vs = Compile(kVertexShader, kVertexSource), fs = Compile(kFragmentShader, kFragmentSource);
            if (vs && fs) {
                g_program = gl_.CreateProgram();
                gl_.AttachShader(g_program, vs);
                gl_.AttachShader(g_program, fs);
                gl_.BindAttribLocation(g_program, 0, "pos");
                gl_.BindAttribLocation(g_program, 1, "uv");
                gl_.BindAttribLocation(g_program, 2, "color");
                gl_.LinkProgram(g_program);
                GLint linked = 0;
                gl_.GetProgramiv(g_program, kLinkStatus, &linked);
                if (!linked) {
                    Log("[draw] shader non collegato");
                    gl_.DeleteProgram(g_program);
                    g_program = 0;
                }
            }
            if (vs) gl_.DeleteShader(vs);
            if (fs) gl_.DeleteShader(fs);
            if (!g_program) return false;
            g_screenUniform = gl_.GetUniformLocation(g_program, "screen");
            g_texturedUniform = gl_.GetUniformLocation(g_program, "textured");
            g_atlasUniform = gl_.GetUniformLocation(g_program, "atlas");

            GLint vao = 0, buffer = 0;
            GL_BASE(GetIntegerv)(kVertexArrayBinding, &vao);
            GL_BASE(GetIntegerv)(kArrayBufferBinding, &buffer);
            gl_.GenVertexArrays(1, &g_vao);
            gl_.GenBuffers(1, &g_vbo);
            gl_.BindVertexArray(g_vao);
            glBindBuffer_(kArrayBuffer, g_vbo);
            gl_.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, x)));
            gl_.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, u)));
            gl_.VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, r)));
            for (GLuint i = 0; i < 3; ++i) gl_.EnableVertexAttribArray(i);
            gl_.BindVertexArray(static_cast<GLuint>(vao));
            glBindBuffer_(kArrayBuffer, static_cast<GLuint>(buffer));
            GL_BASE(GetError)();
            return true;
        }

        void BeginCore(int w, int h) {
            CoreState& s = g_saved;
            GL_BASE(GetIntegerv)(kCurrentProgram, &s.program);
            GL_BASE(GetIntegerv)(kVertexArrayBinding, &s.vao);
            GL_BASE(GetIntegerv)(kArrayBufferBinding, &s.buffer);
            GL_BASE(GetIntegerv)(kActiveTexture, &s.activeTexture);
            glActiveTexture_(kTexture0);
            GL_BASE(GetIntegerv)(GL_TEXTURE_BINDING_2D, &s.texture);
            s.sampler = 0;
            if (glBindSampler_) GL_BASE(GetIntegerv)(kSamplerBinding, &s.sampler);
            if (glBindFramebuffer_) {
                GL_BASE(GetIntegerv)(kFramebufferBinding, &s.framebuffer);
            }
            GL_BASE(GetIntegerv)(GL_VIEWPORT, s.viewport);
            const GLenum blend[6] = { kBlendSrcRgb, kBlendDstRgb, kBlendSrcAlpha, kBlendDstAlpha, kBlendEquationRgb, kBlendEquationAlpha };
            for (int i = 0; i < 6; ++i) GL_BASE(GetIntegerv)(blend[i], &s.blend[i]);
            for (int i = 0; i < 5; ++i) GL_BASE(GetIntegerv)(kUnpack[i], &s.unpack[i]);
            GL_BASE(GetBooleanv)(GL_COLOR_WRITEMASK, s.colorMask);
            for (int i = 0; i < 9; ++i) s.enabled[i] = GL_BASE(IsEnabled)(kCoreCaps[i]);

#ifdef __APPLE__
            if (g_targetFbo >= 0) glBindFramebuffer_(kDrawFramebuffer, static_cast<GLuint>(g_targetFbo));
#else
            glBindFramebuffer_(kDrawFramebuffer, 0);
#endif
            GL_BASE(Viewport)(0, 0, w, h);
            for (int i = 1; i < 9; ++i) GL_BASE(Disable)(kCoreCaps[i]);
            GL_BASE(Enable)(GL_BLEND);
            gl_.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            gl_.BlendEquationSeparate(kFuncAdd, kFuncAdd);
            GL_BASE(ColorMask)(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            if (glBindSampler_) glBindSampler_(0, 0);
            glUseProgram_(g_program);
            gl_.BindVertexArray(g_vao);
            glBindBuffer_(kArrayBuffer, g_vbo);
            gl_.Uniform2f(g_screenUniform, static_cast<float>(w), static_cast<float>(h));
            gl_.Uniform1i(g_atlasUniform, 0);
        }

        void EndCore() {
            const CoreState& s = g_saved;
            for (int i = 0; i < 9; ++i) (s.enabled[i] ? GL_BASE(Enable) : GL_BASE(Disable))(kCoreCaps[i]);
            gl_.BlendFuncSeparate(s.blend[0], s.blend[1], s.blend[2], s.blend[3]);
            gl_.BlendEquationSeparate(s.blend[4], s.blend[5]);
            GL_BASE(ColorMask)(s.colorMask[0], s.colorMask[1], s.colorMask[2], s.colorMask[3]);
            for (int i = 0; i < 4; ++i) GL_BASE(PixelStorei)(kUnpack[i], s.unpack[i]);
            glBindBuffer_(kPixelUnpackBuffer, static_cast<GLuint>(s.unpack[4]));
            GL_BASE(Viewport)(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
            glBindFramebuffer_(kDrawFramebuffer, static_cast<GLuint>(s.framebuffer));
            if (glBindSampler_) glBindSampler_(0, static_cast<GLuint>(s.sampler));
            GL_BASE(BindTexture)(GL_TEXTURE_2D, static_cast<GLuint>(s.texture));
            glActiveTexture_(static_cast<GLenum>(s.activeTexture));
            glBindBuffer_(kArrayBuffer, static_cast<GLuint>(s.buffer));
            gl_.BindVertexArray(static_cast<GLuint>(s.vao));
            glUseProgram_(static_cast<GLuint>(s.program));
        }
    }

    bool Begin(int w, int h) {
        const GlContext context = CurrentGlContext();
        if (!context) return false;
        if (context != g_context) {
            g_context = context;
            g_atlases.clear();
            g_atlas = nullptr;
            g_program = g_vao = g_vbo = 0;
            LoadGl(glActiveTexture_, "glActiveTexture");
            LoadGl(glUseProgram_, "glUseProgram");
            LoadGl(glBindFramebuffer_, "glBindFramebuffer");
            LoadGl(glBindBuffer_, "glBindBuffer");
            LoadGl(glBindSampler_, "glBindSampler");
            GLint profile = 0;
            GL_BASE(GetIntegerv)(kContextProfileMask, &profile);
            GL_BASE(GetError)();
            g_core = (profile & kCoreProfileBit) != 0;
#ifdef __APPLE__
            if (!g_core) {
                const GLubyte* ver = GL_BASE(GetString)(GL_VERSION);
                if (g_usingGla || (ver && ver[0] >= '3' && ver[0] <= '9')) g_core = true;
            }
#endif
            g_compatible = !g_core || (LoadCore() && CreateCoreObjects());
            if (g_core) Log(g_compatible ? "[draw] contesto OpenGL core: disegno con lo shader"
                : "[draw] contesto OpenGL core: impossibile preparare il disegno");
        }
        if (!g_compatible) return false;

        g_w = static_cast<float>(w);
        g_h = static_cast<float>(h);
        g_batch.clear();
        g_atlas = nullptr;
        SetTransform(0, 0, 1);
        SetAlpha(1);
        if (g_core) {
            BeginCore(w, h);
            return true;
        }
        if (glUseProgram_) { GL_BASE(GetIntegerv)(kCurrentProgram, &g_savedProgram); glUseProgram_(0); }
        if (glBindFramebuffer_) {
            GL_BASE(GetIntegerv)(kFramebufferBinding, &g_savedFramebuffer);
#ifdef __APPLE__
            if (g_targetFbo >= 0) glBindFramebuffer_(kFramebuffer, static_cast<GLuint>(g_targetFbo));
#else
            glBindFramebuffer_(kFramebuffer, 0);
#endif
        }
        glPushAttrib(GL_ALL_ATTRIB_BITS);
        glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);

        if (glActiveTexture_) {
            for (int unit = 3; unit >= 1; --unit) {
                glActiveTexture_(kTexture0 + unit);
                glDisable(GL_TEXTURE_2D);
            }
            glActiveTexture_(kTexture0);
        }
        glMatrixMode(GL_TEXTURE); glPushMatrix(); glLoadIdentity();
        glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
        glOrtho(0, w, h, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();

        glViewport(0, 0, w, h);
        for (GLenum cap : { GL_DEPTH_TEST, GL_CULL_FACE, GL_LIGHTING, GL_FOG, GL_ALPHA_TEST, GL_SCISSOR_TEST,
                GL_STENCIL_TEST, GL_COLOR_LOGIC_OP, GL_TEXTURE_2D, GL_TEXTURE_GEN_S, GL_TEXTURE_GEN_T,
                static_cast<int>(kFramebufferSrgb) }) glDisable(cap);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glShadeModel(GL_SMOOTH);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        return true;
    }

    void End() {
        Flush();
        if (g_core) {
            EndCore();
            GL_BASE(GetError)();
            return;
        }
        glMatrixMode(GL_MODELVIEW); glPopMatrix();
        glMatrixMode(GL_PROJECTION); glPopMatrix();
        glMatrixMode(GL_TEXTURE); glPopMatrix();
        glPopClientAttrib();
        glPopAttrib();
        if (glBindFramebuffer_) glBindFramebuffer_(kFramebuffer, static_cast<GLuint>(g_savedFramebuffer));
        if (glUseProgram_) glUseProgram_(static_cast<GLuint>(g_savedProgram));
        GL_BASE(GetError)();
    }

    void Release() {
        if (CurrentGlContext() == g_context && g_context) {
            for (const Atlas& a : g_atlases) GL_BASE(DeleteTextures)(1, &a.texture);
            if (g_program) gl_.DeleteProgram(g_program);
            if (g_vbo) gl_.DeleteBuffers(1, &g_vbo);
            if (g_vao) gl_.DeleteVertexArrays(1, &g_vao);
        }
        g_program = g_vao = g_vbo = 0;
        g_atlases.clear();
        g_atlas = nullptr;
        g_context = nullptr;
    }

#ifdef __APPLE__
    void SetTargetFramebuffer(int fbo) { g_targetFbo = fbo; }
#endif

    float ScreenW() { return g_w; }
    float ScreenH() { return g_h; }

    float UiScale() {
        const float s = (std::min)(g_w / 1480.0f, g_h / 830.0f);
        const float fit = (std::min)(g_w / 750.0f, g_h / 470.0f);
        return std::floor((std::min)((std::max)(0.85f, (std::min)(s, 3.0f)), fit) * 20) / 20;
    }

    void SetTransform(float originX, float originY, float scale) {
        g_ox = originX;
        g_oy = originY;
        g_scale = scale;
    }
    void SetAlpha(float alpha) { g_alpha = alpha; }

    void RoundRect(float x, float y, float w, float h, float r, unsigned color) {
        if (w <= 0 || h <= 0) return;
        const Path path = MakePath(x, y, w, h, r);
        Use(false);
        SetColor(color);
        const Vertex first = path.At(0, -0.5f);
        for (size_t i = 1; i + 1 < path.points.size(); ++i) Triangle(first, path.At(i, -0.5f), path.At(i + 1, -0.5f));
        Ring(path, color, -0.5f, 1, 0.5f, 0);
    }

    void RoundOutline(float x, float y, float w, float h, float r, float thickness, unsigned color) {
        const Path path = MakePath(x, y, w, h, r);
        const float t = (std::max)(1.0f, thickness * g_scale);
        Ring(path, color, -0.5f, 1, 0.5f, 0);
        if (t > 1) Ring(path, color, 0.5f - t, 1, -0.5f, 1);
        Ring(path, color, -0.5f - t, 0, 0.5f - t, 1);
    }

    void Shadow(float x, float y, float w, float h, float r, float size, unsigned color) {
        const Path path = MakePath(x, y, w, h, r);
        const float s = size * g_scale;
        Ring(path, color, 0, 1, s * 0.25f, 0.5f);
        Ring(path, color, s * 0.25f, 0.5f, s * 0.6f, 0.13f);
        Ring(path, color, s * 0.6f, 0.13f, s, 0);
    }

    void Gradient(float x, float y, float w, float h, unsigned tl, unsigned tr, unsigned br, unsigned bl) {
        const float x0 = g_ox + x * g_scale, y0 = g_oy + y * g_scale, x1 = x0 + w * g_scale, y1 = y0 + h * g_scale;
        Use(false);
        SetColor(tl); const Vertex a = At(x0, y0);
        SetColor(tr); const Vertex b = At(x1, y0);
        SetColor(br); const Vertex c = At(x1, y1);
        SetColor(bl); const Vertex d = At(x0, y1);
        Quad(a, b, c, d);
    }

    void Line(float x0, float y0, float x1, float y1, float thickness, unsigned color) {
        x0 = g_ox + x0 * g_scale; y0 = g_oy + y0 * g_scale; x1 = g_ox + x1 * g_scale; y1 = g_oy + y1 * g_scale;
        const float len = std::hypot(x1 - x0, y1 - y0);
        if (len <= 0) return;
        const float half = (std::max)(1.0f, thickness * g_scale) / 2;
        const float nx = -(y1 - y0) / len, ny = (x1 - x0) / len;
        const float offsets[4] = { -half - 0.5f, -half + 0.5f, half - 0.5f, half + 0.5f };
        Use(false);
        Vertex prev[2]{};
        for (int i = 0; i < 4; ++i) {
            SetColor(color, i == 0 || i == 3 ? 0.0f : 1.0f);
            const Vertex start = At(x0 + nx * offsets[i], y0 + ny * offsets[i]), end = At(x1 + nx * offsets[i], y1 + ny * offsets[i]);
            if (i > 0) Quad(prev[0], prev[1], end, start);
            prev[0] = start;
            prev[1] = end;
        }
    }

    void Text(Font font, const std::string& text, float x, float y, unsigned color, Align align) {
        UseAtlas(g_scale);
        const Face& face = g_atlas->faces[font];
        if (align != Left) x -= TextWidth(font, text) * (align == Center ? 0.5f : 1.0f);
        float px = g_ox + x * g_scale;
        const float py = std::round(g_oy + y * g_scale), size = static_cast<float>(g_atlas->size);

        Use(true, g_atlas->texture);
        SetColor(color);
        for (char ch : text) {
            const int index = GlyphIndex(ch);
            const int steps = (std::max)(0, static_cast<int>(std::lround(px * g_atlas->shifts)));
            const Glyph& g = face.glyphs[index][steps % g_atlas->shifts];
            const float gx = static_cast<float>(steps / g_atlas->shifts) - 1;
            const float u0 = g.x / size, v0 = g.y / size, u1 = (g.x + g.w) / size, v1 = (g.y + face.height) / size;
            Quad(At(gx, py, u0, v0), At(gx + g.w, py, u1, v0), At(gx + g.w, py + face.height, u1, v1),
                At(gx, py + face.height, u0, v1));
            px += face.advance[index];
        }
    }

    float TextWidth(Font font, const std::string& text) {
        UseAtlas(g_scale);
        float w = 0;
        for (char ch : text) w += g_atlas->faces[font].advance[GlyphIndex(ch)];
        return w / g_scale;
    }

    float TextHeight(Font font) {
        UseAtlas(g_scale);
        return g_atlas->faces[font].height / g_scale;
    }

    unsigned WithAlpha(unsigned color, unsigned alpha) { return (alpha << 24) | (color & 0xFFFFFFu); }

    unsigned Mix(unsigned a, unsigned b, float t) {
        unsigned out = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            const float ca = static_cast<float>((a >> shift) & 0xFF), cb = static_cast<float>((b >> shift) & 0xFF);
            out |= static_cast<unsigned>(std::lround(ca + (cb - ca) * t)) << shift;
        }
        return out;
    }
}
