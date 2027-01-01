#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// Aoko overlay UI — shared, renderer-agnostic ImGui draw layer.
//
// Header-only on purpose: both native bridges compile their own copy, and the
// whole surface is immediate-mode drawing with no ABI or deployment weight.
// If a third consumer ever appears, promote this file to a static library.
// ─────────────────────────────────────────────────────────────────────────────
#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace aoko {
namespace ui {

// ── Color helpers ───────────────────────────────────────────────────────────
inline ImU32 Col(int r, int g, int b, int a = 255) {
    return IM_COL32(r, g, b, a);
}

inline int AlphaOf(ImU32 c) {
    return (int)((c >> IM_COL32_A_SHIFT) & 0xFF);
}

inline ImU32 WithAlpha(ImU32 c, int a) {
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    return (c & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
}

inline ImU32 ScaleAlpha(ImU32 c, float mul) {
    if (mul <= 0.0f) return WithAlpha(c, 0);
    if (mul > 1.0f) mul = 1.0f;
    return WithAlpha(c, (int)(AlphaOf(c) * mul + 0.5f));
}

inline ImU32 Mix(ImU32 a, ImU32 b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    const int ar = (a >> IM_COL32_R_SHIFT) & 0xFF;
    const int ag = (a >> IM_COL32_G_SHIFT) & 0xFF;
    const int ab = (a >> IM_COL32_B_SHIFT) & 0xFF;
    const int aa = (a >> IM_COL32_A_SHIFT) & 0xFF;
    const int br = (b >> IM_COL32_R_SHIFT) & 0xFF;
    const int bg = (b >> IM_COL32_G_SHIFT) & 0xFF;
    const int bb = (b >> IM_COL32_B_SHIFT) & 0xFF;
    const int ba = (b >> IM_COL32_A_SHIFT) & 0xFF;
    return IM_COL32(
        (int)(ar + (br - ar) * t + 0.5f),
        (int)(ag + (bg - ag) * t + 0.5f),
        (int)(ab + (bb - ab) * t + 0.5f),
        (int)(aa + (ba - aa) * t + 0.5f));
}

inline ImU32 SemanticGood() { return IM_COL32(128, 216, 178, 255); }
inline ImU32 SemanticWarn() { return IM_COL32(236, 194, 112, 255); }
inline ImU32 SemanticBad()  { return IM_COL32(238, 112, 112, 255); }

inline ImU32 PingColor(int pingMs) {
    if (pingMs < 0) return IM_COL32(150, 164, 178, 230);
    if (pingMs < 70) return SemanticGood();
    if (pingMs < 130) return SemanticWarn();
    return SemanticBad();
}

inline ImU32 FpsColor(int fps) {
    if (fps <= 0) return IM_COL32(150, 164, 178, 230);
    if (fps >= 144) return SemanticGood();
    if (fps >= 60) return IM_COL32(226, 234, 242, 250);
    if (fps >= 30) return SemanticWarn();
    return SemanticBad();
}

inline ImU32 HealthColor(float pct) {
    pct = pct < 0.0f ? 0.0f : (pct > 1.0f ? 1.0f : pct);
    if (pct < 0.5f) return Mix(SemanticBad(), SemanticWarn(), pct * 2.0f);
    return Mix(SemanticWarn(), SemanticGood(), (pct - 0.5f) * 2.0f);
}

// Blue-family accents (Frost Night, Frost, Magic, Water, ...) carry the HUD
// state as theme glass instead of the semantic green bar.
struct Theme;
inline bool IsBlueFamilyAccent(ImU32 accent) {
    const int r = (accent >> IM_COL32_R_SHIFT) & 0xFF;
    const int g = (accent >> IM_COL32_G_SHIFT) & 0xFF;
    const int b = (accent >> IM_COL32_B_SHIFT) & 0xFF;
    return b >= 120 && b > r + 24 && b + 36 >= g;
}

inline ImU32 HealthBarFillColor(const Theme& th, float pct);

inline ImU32 PartyColor(const std::string& rawLabel) {
    std::string s;
    s.reserve(rawLabel.size());
    for (size_t i = 0; i < rawLabel.size(); ++i)
        s.push_back((char)std::tolower((unsigned char)rawLabel[i]));
    if (s.find("red") != std::string::npos) return IM_COL32(232, 92, 92, 255);
    if (s.find("orange") != std::string::npos) return IM_COL32(238, 148, 76, 255);
    if (s.find("yellow") != std::string::npos) return IM_COL32(236, 208, 96, 255);
    if (s.find("lime") != std::string::npos || s.find("green") != std::string::npos)
        return IM_COL32(126, 214, 138, 255);
    if (s.find("cyan") != std::string::npos || s.find("aqua") != std::string::npos)
        return IM_COL32(98, 214, 220, 255);
    if (s.find("blue") != std::string::npos) return IM_COL32(112, 150, 246, 255);
    if (s.find("purple") != std::string::npos || s.find("violet") != std::string::npos)
        return IM_COL32(170, 128, 238, 255);
    if (s.find("pink") != std::string::npos || s.find("magenta") != std::string::npos)
        return IM_COL32(232, 128, 198, 255);
    if (s.find("white") != std::string::npos) return IM_COL32(232, 238, 244, 255);
    if (s.find("black") != std::string::npos || s.find("gray") != std::string::npos ||
        s.find("grey") != std::string::npos) return IM_COL32(118, 126, 138, 255);
    return IM_COL32(190, 202, 214, 255);
}

// ── Motion ──────────────────────────────────────────────────────────────────
inline float Approach(float current, float target, float rate, float dt) {
    if (dt <= 0.0f) return current;
    if (dt > 0.10f) dt = 0.10f;
    const float k = 1.0f - std::exp(-rate * dt);
    return current + (target - current) * k;
}

inline float EaseOutCubic(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

inline float Clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

// ── Theme ───────────────────────────────────────────────────────────────────
struct Theme {
    ImU32 accent;
    ImU32 accent2;
    ImU32 accent3;
    ImU32 text;
    ImU32 textDim;
    ImU32 textFaint;
    ImU32 panel;
    ImU32 panelTop;
    ImU32 border;
    ImU32 highlight;
    ImU32 shadow;
    bool gradient;
    bool triColor;

    Theme()
        : accent(IM_COL32(199, 98, 90, 255)),
          accent2(IM_COL32(199, 98, 90, 255)),
          accent3(IM_COL32(199, 98, 90, 255)),
          text(IM_COL32(237, 243, 247, 245)),
          textDim(IM_COL32(156, 175, 188, 230)),
          textFaint(IM_COL32(122, 138, 152, 190)),
          panel(IM_COL32(9, 18, 30, 214)),
          panelTop(IM_COL32(17, 31, 47, 214)),
          border(IM_COL32(142, 177, 204, 46)),
          highlight(IM_COL32(255, 255, 255, 30)),
          shadow(IM_COL32(0, 0, 0, 150)),
          gradient(false),
          triColor(false) {}

    ImU32 AccentAt(float t) const {
        if (!gradient) return accent;
        if (!triColor) return Mix(accent, accent2, Clamp01(t));
        if (t <= 0.5f) return Mix(accent, accent2, Clamp01(t * 2.0f));
        return Mix(accent2, accent3, Clamp01((t - 0.5f) * 2.0f));
    }
};

inline ImU32 HealthBarFillColor(const Theme& th, float pct) {
    return IsBlueFamilyAccent(th.accent) ? th.accent : HealthColor(pct);
}

// ── Theme palette data ──────────────────────────────────────────────────────
// The named GUI themes plus the Slate default, as both bridges resolve them
// from the guiTheme config key. Only the palette entries the shared overlay
// theme actually maps are kept here.
struct ThemeRgba {
    int r, g, b, a;
};

struct ThemePalette {
    // Lowercase keys this theme answers to; nullptr past the last one.
    const char* keys[4];
    ThemeRgba accentPrimary;
    ThemeRgba accentSecondary;
    ThemeRgba accentTertiary;
    ThemeRgba moduleBg;
    ThemeRgba moduleText;
    ThemeRgba moduleTextShadow;
    ThemeRgba moduleTagText;
    ThemeRgba moduleOutlinedBg;
    ThemeRgba moduleGlassBorder;
    bool gradient;
    bool triColor;
};

// Palette for one already-lowercased theme key. The Slate default closes the
// table and answers every key the named entries do not.
inline const ThemePalette& ResolveThemePalette(const std::string& key) {
    static const ThemePalette palettes[] = {
        { { "frost night", "frostnight", nullptr, nullptr },
          {127, 163, 255, 255}, {171, 211, 255, 255}, {228, 236, 250, 255},
          {13, 20, 36, 222}, {228, 236, 250, 255}, {0, 0, 0, 180},
          {174, 193, 224, 240}, {23, 33, 56, 205}, {127, 163, 255, 90},
          true, false },
        { { "frost", nullptr, nullptr, nullptr },
          {159, 201, 255, 255}, {203, 229, 255, 255}, {244, 249, 255, 255},
          {27, 44, 72, 224}, {244, 249, 255, 255}, {0, 0, 0, 180},
          {195, 213, 244, 240}, {39, 61, 96, 205}, {159, 201, 255, 90},
          true, false },
        { { "sundown", nullptr, nullptr, nullptr },
          {255, 192, 146, 255}, {208, 180, 255, 255}, {255, 243, 225, 255},
          {30, 23, 44, 222}, {255, 243, 225, 255}, {0, 0, 0, 180},
          {210, 196, 220, 240}, {59, 45, 70, 205}, {208, 180, 255, 90},
          true, false },
        { { "ink", nullptr, nullptr, nullptr },
          {176, 182, 192, 255}, {176, 182, 192, 255}, {176, 182, 192, 255},
          {16, 17, 21, 200}, {232, 234, 238, 240}, {0, 0, 0, 200},
          {122, 130, 143, 220}, {16, 17, 21, 200}, {176, 182, 192, 90},
          false, false },
        { { "graphite", nullptr, nullptr, nullptr },
          {184, 155, 130, 255}, {184, 155, 130, 255}, {184, 155, 130, 255},
          {19, 19, 22, 200}, {232, 232, 234, 240}, {0, 0, 0, 200},
          {130, 130, 126, 220}, {19, 19, 22, 200}, {184, 155, 130, 90},
          false, false },
        { { "steel", nullptr, nullptr, nullptr },
          {107, 141, 171, 255}, {107, 141, 171, 255}, {107, 141, 171, 255},
          {15, 18, 24, 200}, {229, 232, 238, 240}, {0, 0, 0, 200},
          {114, 134, 160, 220}, {15, 18, 24, 200}, {107, 141, 171, 90},
          false, false },
        { { "blend", nullptr, nullptr, nullptr },
          {71, 148, 253, 255}, {71, 253, 160, 255}, {71, 253, 160, 255},
          {13, 20, 36, 200}, {237, 243, 247, 240}, {0, 0, 0, 200},
          {123, 148, 181, 220}, {13, 20, 36, 200}, {71, 148, 253, 90},
          true, false },
        { { "lush", nullptr, nullptr, nullptr },
          {168, 224, 99, 255}, {86, 171, 47, 255}, {86, 171, 47, 255},
          {15, 23, 16, 200}, {238, 245, 238, 240}, {0, 0, 0, 200},
          {122, 156, 125, 220}, {15, 23, 16, 200}, {168, 224, 99, 90},
          true, false },
        { { "water", "ocean", nullptr, nullptr },
          {12, 232, 199, 255}, {12, 163, 232, 255}, {12, 163, 232, 255},
          {11, 22, 36, 200}, {234, 247, 248, 240}, {0, 0, 0, 200},
          {112, 156, 184, 220}, {11, 22, 36, 200}, {12, 232, 199, 90},
          true, false },
        { { "lime water", "limewater", nullptr, nullptr },
          {18, 255, 247, 255}, {179, 255, 171, 255}, {179, 255, 171, 255},
          {11, 27, 27, 200}, {240, 250, 249, 240}, {0, 0, 0, 200},
          {112, 165, 160, 220}, {11, 27, 27, 200}, {18, 255, 247, 90},
          true, false },
        { { "digital horizon", "digitalhorizon", nullptr, nullptr },
          {95, 195, 228, 255}, {229, 93, 135, 255}, {229, 93, 135, 255},
          {18, 19, 36, 200}, {243, 237, 245, 240}, {0, 0, 0, 200},
          {142, 127, 168, 220}, {18, 19, 36, 200}, {95, 195, 228, 90},
          true, false },
        { { "coral", nullptr, nullptr, nullptr },
          {244, 168, 150, 255}, {52, 133, 151, 255}, {52, 133, 151, 255},
          {20, 21, 28, 200}, {247, 237, 235, 240}, {0, 0, 0, 200},
          {160, 135, 133, 220}, {20, 21, 28, 200}, {244, 168, 150, 90},
          true, false },
        { { "magic", nullptr, nullptr, nullptr },
          {127, 158, 255, 255}, {142, 45, 226, 255}, {74, 0, 224, 255},
          {13, 15, 36, 200}, {237, 241, 255, 240}, {0, 0, 0, 200},
          {128, 142, 199, 220}, {13, 15, 36, 200}, {127, 158, 255, 90},
          true, true },
        { { "blossom", nullptr, nullptr, nullptr },
          {226, 208, 249, 255}, {49, 119, 115, 255}, {49, 119, 115, 255},
          {22, 17, 33, 200}, {247, 242, 253, 240}, {0, 0, 0, 200},
          {158, 140, 174, 220}, {22, 17, 33, 200}, {226, 208, 249, 90},
          true, false },
        { { "pastel", nullptr, nullptr, nullptr },
          {243, 155, 178, 255}, {207, 196, 243, 255}, {207, 196, 243, 255},
          {24, 19, 30, 200}, {251, 243, 246, 240}, {0, 0, 0, 200},
          {168, 144, 157, 220}, {24, 19, 30, 200}, {243, 155, 178, 90},
          true, false },
        { { "sunkist", nullptr, nullptr, nullptr },
          {242, 201, 76, 255}, {242, 153, 74, 255}, {242, 153, 74, 255},
          {26, 21, 13, 200}, {255, 249, 237, 240}, {0, 0, 0, 200},
          {168, 150, 117, 220}, {26, 21, 13, 200}, {242, 201, 76, 90},
          true, false },
        { { "nord", nullptr, nullptr, nullptr },
          {143, 188, 187, 255}, {163, 190, 140, 255}, {236, 239, 244, 255},
          {18, 24, 31, 200}, {236, 239, 244, 240}, {0, 0, 0, 200},
          {123, 136, 155, 220}, {18, 24, 31, 200}, {143, 188, 187, 90},
          true, true },
        { { "cherry", nullptr, nullptr, nullptr },
          {187, 55, 125, 255}, {251, 211, 233, 255}, {251, 211, 233, 255},
          {28, 16, 24, 200}, {252, 242, 247, 240}, {0, 0, 0, 200},
          {168, 124, 147, 220}, {28, 16, 24, 200}, {187, 55, 125, 90},
          true, false },
        { { "aubergine", nullptr, nullptr, nullptr },
          {170, 7, 107, 255}, {97, 4, 95, 255}, {97, 4, 95, 255},
          {26, 12, 24, 200}, {250, 235, 247, 240}, {0, 0, 0, 200},
          {158, 110, 149, 220}, {26, 12, 24, 200}, {170, 7, 107, 90},
          true, false },
        { { "snowy sky", "snowysky", nullptr, nullptr },
          {1, 171, 179, 255}, {18, 232, 232, 255}, {234, 234, 234, 255},
          {12, 24, 32, 200}, {234, 248, 250, 240}, {0, 0, 0, 200},
          {117, 162, 172, 220}, {12, 24, 32, 200}, {1, 171, 179, 90},
          true, true },
        { { nullptr, nullptr, nullptr, nullptr },
          {199, 98, 90, 255}, {199, 98, 90, 255}, {199, 98, 90, 255},
          {18, 20, 26, 200}, {232, 234, 238, 240}, {0, 0, 0, 200},
          {122, 130, 144, 220}, {18, 20, 26, 200}, {199, 98, 90, 90},
          false, false },
    };
    const size_t count = sizeof(palettes) / sizeof(palettes[0]);
    for (size_t i = 0; i + 1 < count; ++i) {
        for (int k = 0; k < 4 && palettes[i].keys[k]; ++k) {
            if (key == palettes[i].keys[k]) return palettes[i];
        }
    }
    return palettes[count - 1];
}

// Shade the rounded mesh itself so the gradient follows the antialiased edge.
inline void Panel(ImDrawList* dl, const Theme& th, ImVec2 a, ImVec2 b,
                  float scale, float alpha = 1.0f) {
    if (b.x <= a.x || b.y <= a.y) return;
    const float radius = 11.0f * scale;
    const ImU32 top = Mix(th.panel, th.panelTop, 0.62f);
    const ImU32 bottom = Mix(th.panel, Col(3, 8, 18), 0.28f);
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, WithAlpha(th.panel, (int)(213 * alpha)), radius);
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float t = (v.pos.y - a.y) / (b.y - a.y);
        v.col = WithAlpha(Mix(top, bottom, t), AlphaOf(v.col));
    }
    if (b.x - a.x > 2.0f * radius)
        dl->AddLine(ImVec2(a.x + radius, a.y), ImVec2(b.x - radius, a.y),
                    ScaleAlpha(th.highlight, alpha), 1.0f);
}

inline void VerticalRule(ImDrawList* dl, float x, float y0, float y1, ImU32 color) {
    dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), color, 1.0f);
}

inline void Diamond(ImDrawList* dl, ImVec2 c, float r, ImU32 color) {
    dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y),
                      ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y), color);
}

inline void Spark(ImDrawList* dl, ImVec2 c, float r, ImU32 color) {
    if (r <= 0.0f) return;
    // Two crossed kites: a clean four-point sparkle without concave-polygon artifacts.
    dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r * 0.24f, c.y),
                      ImVec2(c.x, c.y + r), ImVec2(c.x - r * 0.24f, c.y), color);
    dl->AddQuadFilled(ImVec2(c.x - r, c.y), ImVec2(c.x, c.y - r * 0.24f),
                      ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r * 0.24f), color);
}

inline void Heart(ImDrawList* dl, float x, float mid, float size, ImU32 color) {
    dl->AddCircleFilled(ImVec2(x + size * 0.25f, mid - size * 0.18f), size * 0.26f, color, 12);
    dl->AddCircleFilled(ImVec2(x + size * 0.75f, mid - size * 0.18f), size * 0.26f, color, 12);
    dl->AddTriangleFilled(ImVec2(x, mid - size * 0.12f), ImVec2(x + size, mid - size * 0.12f),
                          ImVec2(x + size * 0.5f, mid + size * 0.48f), color);
}

inline void SignalBars(ImDrawList* dl, ImVec2 tl, float width, float height,
                       int strength, ImU32 color) {
    const int bars = 4;
    const float gap = width * 0.10f;
    const float bw = (width - gap * (float)(bars - 1)) / (float)bars;
    for (int i = 0; i < bars; ++i) {
        const float bh = height * (0.26f + 0.25f * (float)i);
        const bool lit = i < strength;
        dl->AddRectFilled(
            ImVec2(tl.x + (bw + gap) * (float)i, tl.y + height - bh),
            ImVec2(tl.x + (bw + gap) * (float)i + bw, tl.y + height),
            lit ? color : ScaleAlpha(color, 0.17f), 0.8f);
    }
}

inline void Text(ImDrawList* dl, ImVec2 pos, const char* text, float size, ImU32 color) {
    dl->AddText(ImGui::GetFont(), size, pos, color, text);
}

inline void TextShadowed(ImDrawList* dl, ImVec2 pos, const char* text, float size,
                         ImU32 color, ImU32 shadow, float offset) {
    dl->AddText(ImGui::GetFont(), size, ImVec2(pos.x + offset, pos.y + offset), shadow, text);
    dl->AddText(ImGui::GetFont(), size, pos, color, text);
}

inline void TextRight(ImDrawList* dl, ImVec2 rightTop, const char* text, float size,
                      ImU32 color) {
    const float w = ImGui::CalcTextSize(text).x * (size / ImGui::GetFontSize());
    dl->AddText(ImGui::GetFont(), size, ImVec2(rightTop.x - w, rightTop.y), color, text);
}

inline void TextRightShadowed(ImDrawList* dl, ImVec2 rightTop, const char* text, float size,
                              ImU32 color, ImU32 shadow, float offset) {
    TextShadowed(dl, ImVec2(rightTop.x - ImGui::CalcTextSize(text).x * (size / ImGui::GetFontSize()),
                            rightTop.y), text, size, color, shadow, offset);
}

inline void TextCentered(ImDrawList* dl, float centerX, float y, const char* text,
                         float size, ImU32 color) {
    const float w = ImGui::CalcTextSize(text).x * (size / ImGui::GetFontSize());
    dl->AddText(ImGui::GetFont(), size, ImVec2(centerX - w * 0.5f, y), color, text);
}

inline float TextWidth(const char* text, float size) {
    return ImGui::CalcTextSize(text).x * (size / ImGui::GetFontSize());
}

inline const char* PrettyElementId(const char* id) {
    if (!id) return "";
    if (std::strcmp(id, "modulelist") == 0) return "MODULE LIST";
    if (std::strcmp(id, "closestplayer") == 0) return "CLOSEST PLAYER";
    if (std::strcmp(id, "pixelparty") == 0) return "PIXEL PARTY";
    if (std::strcmp(id, "chestesplist") == 0) return "CHEST ESP";
    if (std::strcmp(id, "gtbhint") == 0) return "GTB HINT";
    if (std::strcmp(id, "nametags") == 0) return "NAMETAGS";
    if (std::strcmp(id, "blockesplist") == 0) return "BLOCK ESP";
    if (std::strcmp(id, "radar") == 0) return "RADAR";
    if (std::strcmp(id, "basefinder") == 0) return "BASE FINDER";
    if (std::strcmp(id, "mascotaoko") == 0) return "AOKO";
    if (std::strcmp(id, "mascotalice") == 0) return "ALICE";
    return id;
}

// Corner brackets + a small title chip. Used by the HUD editor.
inline void EditorOutline(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 accent,
                          const char* label, bool grabbed, float scale) {
    const float len = (std::min)(14.0f * scale, (b.x - a.x) * 0.22f);
    const float th = grabbed ? 2.0f : 1.4f;
    const ImU32 col = grabbed ? IM_COL32(255, 206, 96, 235) : WithAlpha(accent, 210);

    dl->AddRectFilled(a, b, WithAlpha(accent, grabbed ? 20 : 9), 3.0f * scale);
    dl->AddRect(a, b, WithAlpha(col, grabbed ? 170 : 80), 3.0f * scale, 0, 1.0f);

    const float o = 1.0f;
    // Four L-shaped brackets.
    dl->AddLine(ImVec2(a.x - o, a.y - o), ImVec2(a.x + len, a.y - o), col, th);
    dl->AddLine(ImVec2(a.x - o, a.y - o), ImVec2(a.x - o, a.y + len), col, th);
    dl->AddLine(ImVec2(b.x + o, a.y - o), ImVec2(b.x - len, a.y - o), col, th);
    dl->AddLine(ImVec2(b.x + o, a.y - o), ImVec2(b.x + o, a.y + len), col, th);
    dl->AddLine(ImVec2(a.x - o, b.y + o), ImVec2(a.x + len, b.y + o), col, th);
    dl->AddLine(ImVec2(a.x - o, b.y + o), ImVec2(a.x - o, b.y - len), col, th);
    dl->AddLine(ImVec2(b.x + o, b.y + o), ImVec2(b.x - len, b.y + o), col, th);
    dl->AddLine(ImVec2(b.x + o, b.y + o), ImVec2(b.x + o, b.y - len), col, th);

    const float chipH = 13.0f * scale;
    const float padX = 5.0f * scale;
    const float tw = TextWidth(label, 9.0f * scale);
    ImVec2 ca(a.x, a.y - chipH - 3.0f * scale);
    ImVec2 cb(a.x + tw + padX * 2.0f, ca.y + chipH);
    if (cb.x > b.x) cb.x = b.x;
    dl->AddRectFilled(ca, cb, IM_COL32(5, 11, 19, 220), 2.0f * scale);
    dl->AddRect(ca, cb, WithAlpha(col, 170), 2.0f * scale, 0, 1.0f);
    dl->AddText(ImGui::GetFont(), 9.0f * scale,
                ImVec2(ca.x + padX, ca.y + (chipH - 9.0f * scale) * 0.5f), col, label);

    // Resize grip (bottom-right).
    const float g = 9.0f * scale;
    for (int i = 0; i < 3; ++i) {
        const float d = (float)i * 3.0f * scale;
        dl->AddLine(ImVec2(b.x - g + d, b.y - 2.0f * scale),
                    ImVec2(b.x - 2.0f * scale, b.y - g + d),
                    WithAlpha(col, 150 - i * 38), 1.0f);
    }
}

// ── Watermark / header ──────────────────────────────────────────────────────
struct Telemetry {
    int pingMs;
    int fps;
    Telemetry() : pingMs(-1), fps(0) {}
};

struct HeaderMetrics {
    float width;
    float height;
};

// The same stepped A and star as the desktop mark, without a texture dependency.
inline void DrawMark(ImDrawList* dl, ImVec2 origin, float size, ImU32 ink, ImU32 star) {
    const float unit = size / 32.0f;
    const auto block = [&](int x, int y, int w, int h, ImU32 color) {
        dl->AddRectFilled(ImVec2(origin.x + x * unit, origin.y + y * unit),
                          ImVec2(origin.x + (x + w) * unit, origin.y + (y + h) * unit), color);
    };
    block(8, 4, 12, 5, ink);
    block(8, 9, 4, 3, ink);
    block(16, 9, 4, 3, ink);
    block(4, 12, 6, 5, ink);
    block(18, 12, 6, 5, ink);
    block(4, 17, 20, 6, ink);
    block(0, 20, 4, 3, ink);
    block(24, 20, 4, 3, ink);
    block(0, 23, 8, 5, ink);
    block(20, 23, 8, 5, ink);
    block(26, 0, 3, 9, star);
    block(23, 3, 9, 3, star);
}

inline float HeaderHeight(float scale) {
    return (ImGui::GetFontSize() + 18.0f) * scale;
}

// ImGui bakes glyphs at each requested size. Scaling the default font's
// advances gives incorrect widths for smaller tags and fractional HUD scales.
inline float ListTextWidth(const char* text, float size) {
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
}

inline HeaderMetrics MeasureHeader(float scale) {
    const float fs = ImGui::GetFontSize() * scale;
    const float size = fs * 0.88f;
    // Fixed telemetry slots keep the anchor stable as the numbers change.
    return {fs * 2.0f + ListTextWidth("aoko", fs) + ListTextWidth("999 ms", size)
            + ListTextWidth("9999 fps", size) + 56.0f * scale, HeaderHeight(scale)};
}

// Values are part of the config protocol. Append new styles after existing IDs.
enum class ListStyle { Default, Minimal, Outlined, Glass, Bold, Classic, Modern, Eclipse };

inline int ClampModuleListStyle(int style) {
    return (std::max)(0, (std::min)((int)ListStyle::Eclipse, style));
}

inline float LogoExtra(ListStyle style) {
    switch (style) {
    case ListStyle::Bold: return 7.0f;
    case ListStyle::Modern: return 22.0f;
    case ListStyle::Eclipse: return 19.0f;
    case ListStyle::Minimal: return -12.0f;
    default: return 0.0f;
    }
}

inline void ListText(ImDrawList* dl, const Theme& th, ImVec2 pos, const char* text, float fs,
                     ImU32 color, float scale, float alpha, ListStyle style) {
    const float d = (std::max)(1.0f, scale);
    if (style == ListStyle::Minimal) {
        const ImU32 edge = ScaleAlpha(th.shadow, alpha * 0.72f);
        Text(dl, ImVec2(pos.x - d, pos.y), text, fs, edge);
        Text(dl, ImVec2(pos.x + d, pos.y), text, fs, edge);
        Text(dl, ImVec2(pos.x, pos.y - d), text, fs, edge);
        Text(dl, ImVec2(pos.x, pos.y + d), text, fs, edge);
    } else if (style != ListStyle::Bold) {
        Text(dl, ImVec2(pos.x + d, pos.y + d), text, fs, ScaleAlpha(th.shadow, alpha * 0.55f));
    }
    Text(dl, pos, text, fs, ScaleAlpha(color, alpha));
}

inline void DrawCrescent(ImDrawList* dl, ImVec2 c, float r, ImU32 moon, float pulse) {
    // Follow the inner arc down, then the outer arc back up, clockwise.
    for (int i = 0; i < 32; ++i) {
        const float angle = ((i <= 16 ? i : 32 - i) / 16.0f - 0.5f) * 3.141593f;
        const float x = std::cos(angle) * r * (i < 16 ? 0.36f : 1.0f);
        const float y = std::sin(angle) * r;
        dl->PathLineTo(ImVec2(c.x - 0.8f * x + 0.6f * y, c.y + 0.6f * x + 0.8f * y));
    }
    dl->PathFillConcave(moon);
    Spark(dl, ImVec2(c.x + r * 0.34f, c.y - r * 0.42f), r * (0.4f + 0.23f * pulse), moon);
}

inline void DrawHeader(ImDrawList* dl, const Theme& th, float right, float y,
                       float width, float scale, const Telemetry& tm, float alpha,
                       ListStyle style = ListStyle::Default, float pulse = 0.0f) {
    const float fs = ImGui::GetFontSize() * scale;
    const float mid = y + HeaderHeight(scale) * 0.5f;
    const bool bold = style == ListStyle::Bold;
    const bool minimal = style == ListStyle::Minimal;
    const ImU32 text = bold ? WithAlpha(th.panel, 255) : th.text;
    const ImU32 accent = bold ? text : Mix(th.accent, text, 0.55f * pulse);
    const float pad = (minimal ? 4.0f : 10.0f) * scale;
    const float left = right - width + pad + (bold || style == ListStyle::Modern ? LogoExtra(style) * scale : 0);
    if (style == ListStyle::Eclipse) {
        DrawCrescent(dl, ImVec2(right - 13.0f * scale, mid), 8.0f * scale, ScaleAlpha(text, alpha), pulse);
        right -= LogoExtra(style) * scale;
    }
    const ImVec2 mark(left, mid - fs * 0.55f);
    if (minimal) {
        const ImU32 shade = ScaleAlpha(th.shadow, alpha);
        DrawMark(dl, ImVec2(left + scale, mark.y + scale), fs * 1.25f, shade, shade);
    }
    DrawMark(dl, mark, fs * 1.25f, ScaleAlpha(accent, alpha), ScaleAlpha(text, alpha));
    ListText(dl, th, ImVec2(left + fs * 1.25f + 5.0f * scale, mid - fs * 0.5f),
             "aoko", fs, style == ListStyle::Modern ? th.accent : text, scale, alpha, style);

    const float size = fs * 0.88f;
    const float top = mid - size * 0.5f;
    const float divider = right - pad - ListTextWidth("9999 fps", size) - 8.0f * scale;
    if (!minimal)
        VerticalRule(dl, divider, mid - fs * 0.36f, mid + fs * 0.36f,
                     ScaleAlpha(bold ? WithAlpha(text, 80) : th.border, alpha));
    char ping[24] = "-- ms";
    if (tm.pingMs >= 0) snprintf(ping, sizeof(ping), "%d ms", (std::min)(999, tm.pingMs));
    const float pingX = divider - 8.0f * scale - ListTextWidth(ping, size);
    const int strength = tm.pingMs < 0 ? 0 : tm.pingMs >= 160 ? 1 : tm.pingMs >= 110 ? 2 : tm.pingMs >= 60 ? 3 : 4;
    SignalBars(dl, ImVec2(pingX - fs * 0.75f - 5.0f * scale, mid - fs * 0.31f),
               fs * 0.75f, fs * 0.62f, strength, ScaleAlpha(bold ? text : PingColor(tm.pingMs), alpha));
    ListText(dl, th, ImVec2(pingX, top), ping, size, text, scale, alpha, style);
    char fps[24];
    snprintf(fps, sizeof(fps), "%d fps", (std::min)(9999, (std::max)(0, tm.fps)));
    ListText(dl, th, ImVec2(right - pad - ListTextWidth(fps, size), top), fps, size,
             !bold && tm.fps < 60 ? FpsColor(tm.fps) : text, scale, alpha, style);
}

// World-space labels use screen coordinates supplied by the bridge. Only the
// optional held item takes a second line. Icons don't rely on font coverage.
inline void DrawNametag(ImDrawList* dl, const Theme& th, ImVec2 anchor, float scale,
                        const char* name, int armor, bool showHealth, float hp, const char* item,
                        int opacityPercent = 100) {
    // Opacity controls the backdrop only; names, icons and values stay legible.
    if (opacityPercent < 0) opacityPercent = 0;
    if (opacityPercent > 100) opacityPercent = 100;
    const float bgOpacity = (float)opacityPercent / 100.0f;
    const float fs = (std::max)(1.0f, std::floor(ImGui::GetFontSize() * scale));
    const float small = fs * 0.86f;
    const float gap = fs * 0.55f;
    const float icon = fs * 0.62f;
    const float iconSpace = icon + fs * 0.22f;
    char armorText[16], hpText[24];
    if (armor >= 0) snprintf(armorText, sizeof(armorText), "%d", armor);
    if (showHealth) snprintf(hpText, sizeof(hpText), "%.0f", hp);
    const float armorW = armor >= 0 ? iconSpace + TextWidth(armorText, small) + gap : 0.0f;
    const float healthW = showHealth ? iconSpace + TextWidth(hpText, small) + gap : 0.0f;
    const float nameW = TextWidth(name, fs);
    const float lineW = nameW + armorW + healthW;
    const bool hasItem = item && *item;
    const float width = (std::max)(lineW, hasItem ? TextWidth(item, small) : 0.0f) + gap * 2;
    const float height = fs * 1.55f + (hasItem ? small + fs * 0.16f : 0.0f);
    const float y = std::floor(anchor.y - height);
    const float x = std::floor(anchor.x - lineW * 0.5f);
    const float mid = y + fs * 0.775f;
    const float half = width * 0.5f;
    if (bgOpacity > 0.0f) {
        dl->AddRectFilled(ImVec2(anchor.x - half, y), ImVec2(anchor.x + half, y + height),
                          ScaleAlpha(WithAlpha(th.panel, 226), bgOpacity), fs * 0.28f);
    }
    if (armor >= 0) {
        Diamond(dl, ImVec2(x + icon * 0.5f, mid), icon * 0.5f, th.accent);
        Text(dl, ImVec2(x + iconSpace, mid - small * 0.5f), armorText, small, th.accent);
    }
    Text(dl, ImVec2(x + armorW, mid - fs * 0.5f), name, fs, th.text);
    if (showHealth) {
        const float hx = x + armorW + nameW + gap;
        const ImU32 color = hp <= 8.0f ? SemanticBad() : Col(255, 164, 170);
        Heart(dl, hx, mid, icon, color);
    }
    if (hasItem) TextCentered(dl, anchor.x, y + fs * 1.44f, item, small,
                              Mix(th.accent2, th.text, 0.5f));
}

// Keep the centre of a projected box clear. Tiny boxes use one outline.
inline void DrawBlockFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 color, float thickness) {
    const float edge = (std::min)(b.x - a.x, b.y - a.y);
    if (edge <= 0.0f) return;
    if (edge < 14.0f) {
        dl->AddRect(a, b, color, 0.0f, 0, thickness);
        return;
    }
    const float arm = (std::min)(12.0f, edge * 0.28f);
    dl->AddRectFilled(a, b, ScaleAlpha(color, 0.09f));
    for (int i = 0; i < 4; ++i) {
        const ImVec2 corner(i & 1 ? b.x : a.x, i & 2 ? b.y : a.y);
        dl->PathLineTo(ImVec2(corner.x + (i & 1 ? -arm : arm), corner.y));
        dl->PathLineTo(corner);
        dl->PathLineTo(ImVec2(corner.x, corner.y + (i & 2 ? -arm : arm)));
        dl->PathStroke(color, 0, thickness);
    }
}

// Keep the scale visible at zero health, even against a very dark scene.
inline void DrawHealthBar(ImDrawList* dl, const Theme& th, ImVec2 a, ImVec2 b,
                          float pct, float trail = 0.0f) {
    if (!dl || b.x <= a.x || b.y <= a.y) return;
    const float radius = (b.y - a.y) * 0.5f;
    dl->AddRectFilled(a, b, WithAlpha(th.text, 38), radius);
    pct = Clamp01(pct);
    if (trail > pct)
        dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * Clamp01(trail), b.y),
                          WithAlpha(SemanticWarn(), 190), radius);
    if (pct > 0.0f)
        dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * pct, b.y),
                          HealthBarFillColor(th, pct), radius);
}

// The display-health parser accepts up to 40 HP (20 hearts), while the vanilla
// health scale is 20. Keep 20 HP as a full bar and expand the scale to 40 once
// a server reports health above that, instead of clamping 30 HP to the same
// full bar as 20 HP.
inline float ClosestPlayerHealthFraction(float hp) {
    if (!(hp > 0.0f) || !std::isfinite(hp)) return 0.0f;
    const float maxHp = hp > 20.0f ? 40.0f : 20.0f;
    return Clamp01(hp / maxHp);
}

// ── Module list ─────────────────────────────────────────────────────────────
// Each bridge supplies the names and optional tags supported by its game version.
struct ModuleEntryState {
    bool enabled;
    const char* name;
    const char* tag;  // nullptr when the row carries no tag
};

// The Autoclicker row's tag: "lo-hi", swapped when the range arrives backwards.
inline std::string CpsTag(float minCps, float maxCps) {
    int lo = (int)minCps;
    int hi = (int)maxCps;
    if (hi < lo) std::swap(hi, lo);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d-%d", lo, hi);
    return std::string(buf);
}

struct ModuleListRow {
    std::string name;
    std::string tag;
    float width = 0.0f;
    float tagWidth = 0.0f;
    float presence = 0.0f;
    bool active = false;
};

class ModuleList {
public:
    void Reset() {
        rows_.clear();
        visible_.clear();
        header_ = body_ = width_ = height_ = 0.0f;
    }

    ImVec2 Update(const ModuleEntryState* states, size_t count, float scale, bool showHeader,
                  int style, float dt) {
        scale_ = (std::max)(0.1f, scale);
        style_ = (ListStyle)ClampModuleListStyle(style);
        if (dt <= 0.0f) dt = 1.0f / 60.0f;

        for (auto& it : rows_) it.second.active = false;
        for (size_t i = 0; i < count; ++i) {
            const ModuleEntryState& e = states[i];
            if (!e.enabled || !e.name || !*e.name) continue;
            ModuleListRow& row = rows_[e.name];
            row.active = true;
            row.tag = e.tag ? e.tag : "";
        }

        header_ = Approach(header_, showHeader ? 1.0f : 0.0f, 18.0f, dt);
        if (header_ < 0.005f) header_ = 0.0f;
        if (header_ > 0.995f) header_ = 1.0f;
        width_ = header_ ? LogoWidth() : 0.0f;
        height_ = header_ * HeaderHeight(scale_);
        body_ = 0.0f;
        visible_.clear();
        for (auto it = rows_.begin(); it != rows_.end();) {
            ModuleListRow& row = it->second;
            row.presence = Approach(row.presence, row.active ? 1.0f : 0.0f,
                                    row.active ? 19.0f : 15.0f, dt);
            if (!row.active && row.presence < 0.005f) {
                it = rows_.erase(it);
                continue;
            }
            row.name = it->first;
            if (style_ == ListStyle::Modern)
                for (char& ch : row.name) ch = (char)std::tolower((unsigned char)ch);
            row.tagWidth = row.tag.empty() ? 0.0f : ListTextWidth(row.tag.c_str(), TagSize());
            row.width = ListTextWidth(row.name.c_str(), FontSize());
            if (!row.tag.empty()) row.width += row.tagWidth + 7.0f * scale_;
            width_ = (std::max)(width_, row.width + Padding());
            body_ = (std::max)(body_, row.presence);
            visible_.push_back(&row);
            ++it;
        }
        std::sort(visible_.begin(), visible_.end(), [](const ModuleListRow* a, const ModuleListRow* b) {
            if (a->width != b->width) return a->width > b->width;
            return a->name < b->name;
        });
        for (size_t i = 0; i < visible_.size(); ++i)
            height_ += (RowHeight() + GapBefore(i)) * visible_[i]->presence;
        return ImVec2(width_, height_);
    }

    void Draw(ImDrawList* dl, ImVec2 pos, const Theme& th, const Telemetry& tm,
              bool effects, double seconds) const {
        if (width_ <= 0.0f || height_ <= 0.0f) return;
        // One clock for the whole list. Keep the wave tied to screen distance
        // so toggling a module never restarts it or changes its wavelength.
        const float phase = effects ? (float)(std::fmod(seconds, 4.8) / 4.8) : 0.0f;
        const auto pulseAt = [&](float y) {
            if (!effects) return 0.0f;
            const float cycle = phase - (y - pos.y) / (190.0f * scale_);
            const float wave = 0.5f - 0.5f * std::cos(6.2831853f * cycle);
            return wave * wave;
        };
        const float right = pos.x + width_;
        float y = pos.y;
        float previousLeft = right;
        if (header_) {
            const float bottom = y + header_ * HeaderHeight(scale_);
            const float width = LogoWidth();
            const ImVec2 a(right - width, y), b(right, bottom);
            const float pulse = pulseAt(y);
            DrawStrip(dl, th, a, b, header_, th.accent, previousLeft, pulse);
            if (header_ < 1.0f) dl->PushClipRect(a, b, true);
            DrawHeader(dl, th, right, bottom - HeaderHeight(scale_), width, scale_, tm, header_, style_, pulse);
            if (header_ < 1.0f) dl->PopClipRect();
            previousLeft = a.x;
            y = bottom;
        }
        for (size_t i = 0; i < visible_.size(); ++i) {
            const ModuleListRow& row = *visible_[i];
            const float t = visible_.size() > 1 ? (float)i / (visible_.size() - 1) : 0.0f;
            const ImU32 accent = th.AccentAt(t);
            const float p = row.presence;
            y += GapBefore(i) * p;
            const float bottom = y + RowHeight() * p;
            const ImVec2 a(right - row.width - Padding(), y), b(right, bottom);
            const float pulse = pulseAt(y);
            DrawStrip(dl, th, a, b, p, accent, previousLeft, pulse);
            if (p < 0.99f) dl->PushClipRect(a, b, true);
            DrawRow(dl, th, row, right, (y + bottom) * 0.5f, accent, pulse);
            if (p < 0.99f) dl->PopClipRect();
            previousLeft = a.x;
            y = bottom;
        }
        const float alpha = (std::max)(header_, body_);
        if (style_ == ListStyle::Classic) {
            dl->AddRectFilledMultiColor(ImVec2(right - 2.0f * scale_, pos.y), ImVec2(right, y),
                ScaleAlpha(th.accent, alpha), ScaleAlpha(th.accent, alpha),
                ScaleAlpha(th.AccentAt(1), alpha), ScaleAlpha(th.AccentAt(1), alpha));
            if (effects) {
                const float length = (std::min)(32.0f * scale_, height_ * 0.45f);
                const float center = pos.y + phase * (height_ + length * 2.0f) - length;
                const float top = (std::max)(pos.y, center - length);
                const float end = (std::min)(y, center + length);
                const float peak = (std::max)(top, (std::min)(center, end));
                const auto light = [&](float py) {
                    return ScaleAlpha(th.text, alpha * (1.0f - std::fabs(py - center) / length));
                };
                const float x = right - 2.0f * scale_;
                dl->AddRectFilledMultiColor(ImVec2(x, top), ImVec2(right, peak),
                                             light(top), light(top), light(peak), light(peak));
                dl->AddRectFilledMultiColor(ImVec2(x, peak), ImVec2(right, end),
                                             light(peak), light(peak), light(end), light(end));
            }
        } else if (style_ == ListStyle::Outlined) {
            dl->AddLine(ImVec2(previousLeft, y), ImVec2(right, y), ScaleAlpha(th.AccentAt(1), alpha));
            VerticalRule(dl, right, pos.y, y, ScaleAlpha(th.accent, alpha));
        }
    }

    float Width() const { return width_; }
    float Height() const { return height_; }

private:
    std::map<std::string, ModuleListRow> rows_;
    std::vector<ModuleListRow*> visible_;
    ListStyle style_ = ListStyle::Default;
    float scale_ = 1.0f;
    float header_ = 0.0f;
    float body_ = 0.0f;
    float width_ = 0.0f;
    float height_ = 0.0f;

    float FontSize() const {
        return ImGui::GetFontSize() * scale_ * (style_ == ListStyle::Bold ? 1.12f : 1.0f);
    }
    float TagSize() const { return ImGui::GetFontSize() * scale_ * 0.88f; }
    float RowHeight() const {
        const bool compact = style_ == ListStyle::Minimal || style_ == ListStyle::Classic;
        return FontSize() + (compact ? 4.0f : 6.0f) * scale_;
    }
    float LogoWidth() const {
        return MeasureHeader(scale_).width + LogoExtra(style_) * scale_;
    }
    float GapBefore(size_t i) const {
        switch (style_) {
        case ListStyle::Default:
        case ListStyle::Glass:
        case ListStyle::Eclipse:
            return i ? 2.0f * scale_ : 3.0f * scale_ * header_;
        default: return 0.0f;
        }
    }
    float RightPad() const {
        switch (style_) {
        case ListStyle::Minimal: return 3.0f * scale_;
        case ListStyle::Modern: return 11.0f * scale_;
        case ListStyle::Eclipse: return 27.0f * scale_;
        default: return 9.0f * scale_;
        }
    }
    float Padding() const {
        const float left = style_ == ListStyle::Modern ? 32.0f : style_ == ListStyle::Bold ? 15.0f
                         : style_ == ListStyle::Minimal ? 3.0f : 9.0f;
        return left * scale_ + RightPad();
    }

    // The watermark and every enabled entry use the same material, each at
    // its own measured width. Only the right edge is shared.
    void DrawStrip(ImDrawList* dl, const Theme& th, ImVec2 a, ImVec2 b, float p,
                   ImU32 accent, float previousLeft, float pulse) const {
        const ImU32 panel = ScaleAlpha(th.panel, p);
        const ImU32 ink = ScaleAlpha(Mix(accent, th.text, pulse * 0.8f), p);
        const float mid = (a.y + b.y) * 0.5f;
        switch (style_) {
        case ListStyle::Default: {
            const ImU32 light = ScaleAlpha(Mix(th.panel, accent, 0.18f + 0.18f * pulse), p);
            dl->AddRectFilledMultiColor(a, b, panel, light, light, panel);
            dl->AddRectFilled(ImVec2(b.x - 2.0f * scale_, a.y), b, ink);
            break;
        }
        case ListStyle::Minimal:
            break;
        case ListStyle::Outlined:
            dl->AddRectFilled(a, b, ScaleAlpha(panel, 0.82f + 0.12f * pulse));
            // Trace only the exposed edge of each step, including the logo.
            dl->AddLine(ImVec2(previousLeft, a.y), a, ink);
            VerticalRule(dl, a.x, a.y, b.y, ink);
            break;
        case ListStyle::Glass: {
            const float r = 6.0f * scale_;
            const ImU32 tint = Mix(th.panel, accent, 0.11f);
            dl->AddRectFilled(a, b, ScaleAlpha(WithAlpha(tint, 182), p), r);
            dl->AddRect(a, b, ScaleAlpha(Mix(accent, th.text, 0.4f), p * 0.44f), r);
            dl->AddLine(ImVec2(a.x + r, a.y), ImVec2(b.x - r, a.y), ScaleAlpha(th.text, p * 0.36f));
            if (pulse > 0.0f) {
                const float span = b.x - a.x - 2.0f * r;
                const float x = a.x + r + span * (0.15f + 0.7f * pulse);
                const float d = span * 0.15f;
                const ImU32 glint = ScaleAlpha(th.text, p * std::sqrt(pulse));
                const ImU32 clear = WithAlpha(th.text, 0);
                dl->AddRectFilledMultiColor(ImVec2(x - d, a.y), ImVec2(x, a.y + scale_),
                                             clear, glint, glint, clear);
                dl->AddRectFilledMultiColor(ImVec2(x, a.y), ImVec2(x + d, a.y + scale_),
                                             glint, clear, clear, glint);
            }
            break;
        }
        case ListStyle::Bold: {
            const float cut = (std::min)(7.0f * scale_, (b.y - a.y) * 0.4f);
            dl->AddQuadFilled(ImVec2(a.x + cut, a.y), ImVec2(b.x, a.y), b, ImVec2(a.x, b.y),
                              ScaleAlpha(Mix(accent, th.text, 0.36f + 0.25f * pulse), p));
            break;
        }
        case ListStyle::Classic:
            dl->AddRectFilled(a, b, panel);
            break;
        case ListStyle::Modern: {
            const ImU32 clear = WithAlpha(panel, 0);
            const ImVec2 edge(a.x + 32.0f * scale_, b.y);
            dl->AddRectFilledMultiColor(a, edge, clear, panel, panel, clear);
            dl->AddRectFilled(ImVec2(edge.x, a.y), b, panel);
            const float h = (b.y - a.y) * (0.23f + 0.17f * pulse);
            dl->AddRectFilled(ImVec2(b.x - 3.0f * scale_, mid - h), ImVec2(b.x, mid + h), ink, scale_);
            break;
        }
        case ListStyle::Eclipse: {
            const float r = 5.0f * scale_;
            const int first = dl->VtxBuffer.Size;
            dl->AddRectFilled(a, b, ScaleAlpha(WithAlpha(th.panel, 232), p), r);
            for (int i = first; i < dl->VtxBuffer.Size; ++i) {
                ImDrawVert& v = dl->VtxBuffer[i];
                const float t = (v.pos.x - a.x) / (b.x - a.x);
                v.col = WithAlpha(Mix(th.panel, accent, (0.28f + 0.12f * pulse) * t), AlphaOf(v.col));
            }
            break;
        }
        }
    }

    void DrawRow(ImDrawList* dl, const Theme& th, const ModuleListRow& row,
                 float right, float mid, ImU32 accent, float pulse) const {
        const float p = row.presence;
        const float end = right - RightPad();
        ImU32 name = th.text;
        ImU32 tag = Mix(accent, th.text, 0.46f);
        if (style_ == ListStyle::Minimal) {
            name = Mix(th.text, accent, 0.52f * pulse);
            tag = Mix(tag, th.text, pulse);
        } else if (style_ == ListStyle::Modern || style_ == ListStyle::Classic) {
            name = Mix(accent, th.text, 0.23f);
            tag = th.text;
        } else if (style_ == ListStyle::Bold) {
            name = WithAlpha(th.panel, 255);
            tag = Mix(name, accent, 0.19f);
        } else if (style_ == ListStyle::Eclipse) {
            Spark(dl, ImVec2(right - 13.0f * scale_, mid), (4.6f + 2.2f * pulse) * scale_ * p,
                  ScaleAlpha(Mix(accent, th.text, 0.55f), p));
        }
        ListText(dl, th, ImVec2(end - row.width, mid - FontSize() * 0.5f),
                 row.name.c_str(), FontSize(), name, scale_, p, style_);
        if (!row.tag.empty())
            ListText(dl, th, ImVec2(end - row.tagWidth, mid - TagSize() * 0.5f + 0.5f * scale_),
                     row.tag.c_str(), TagSize(), tag, scale_, p, style_);
    }
};

// ── Beta world overlays (Trajectories, Murder Mystery, Break Progress) ──────
// Shared by both bridges. project(x, y, z, &sx, &sy) maps a world point to
// screen pixels and returns false when it is behind the camera.

struct WorldPoint { double x, y, z; };

struct MurderTag {
    std::string name;
    double x, y, z;
    float dist;
    int role; // 1 = bow holder, 2 = murderer (lc::beta::MurderRole)
};

// Role tags above players plus a murderer alert near the top of the screen.
template <typename ProjectFn>
inline void DrawMurderTags(ImDrawList* dl, int screenW, const std::vector<MurderTag>& tags,
                           ProjectFn project) {
    if (!dl) return;
    const ImU32 murdererCol = IM_COL32(238, 92, 92, 255);
    const ImU32 bowCol = IM_COL32(104, 156, 246, 255);
    std::string alert;
    for (size_t i = 0; i < tags.size(); ++i) {
        const MurderTag& r = tags[i];
        const bool murderer = r.role == 2;
        if (murderer) {
            char buf[96];
            snprintf(buf, sizeof(buf), "%s%s (%.0fm)", alert.empty() ? "" : ", ", r.name.c_str(), r.dist);
            alert += buf;
        }
        float sx = 0.0f, sy = 0.0f;
        if (!project(r.x, r.y + 2.45, r.z, &sx, &sy)) continue;
        const char* label = murderer ? "MURDERER" : "BOW";
        const ImU32 col = murderer ? murdererCol : bowCol;
        const ImVec2 ts = ImGui::CalcTextSize(label);
        const ImVec2 a(sx - ts.x * 0.5f - 6.0f, sy - ts.y * 0.5f - 3.0f);
        const ImVec2 b(sx + ts.x * 0.5f + 6.0f, sy + ts.y * 0.5f + 3.0f);
        dl->AddRectFilled(a, b, IM_COL32(10, 15, 24, 215), 4.0f);
        dl->AddRect(a, b, WithAlpha(col, 200), 4.0f);
        dl->AddText(ImVec2(sx - ts.x * 0.5f, sy - ts.y * 0.5f), col, label);
    }
    if (!alert.empty()) {
        const std::string text = "Murderer: " + alert;
        const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
        const float x = (float)screenW * 0.5f - ts.x * 0.5f;
        const float y = 64.0f;
        const ImVec2 a(x - 10.0f, y - 5.0f), b(x + ts.x + 10.0f, y + ts.y + 5.0f);
        dl->AddRectFilled(a, b, IM_COL32(24, 8, 10, 220), 5.0f);
        dl->AddRect(a, b, WithAlpha(murdererCol, 210), 5.0f);
        dl->AddText(ImVec2(x, y), murdererCol, text.c_str());
    }
}

struct BreakTag {
    double x, y, z; // block center
    int percent;
    bool self;
    std::string breaker;
};

template <typename ProjectFn>
inline void DrawBreakTags(ImDrawList* dl, const std::vector<BreakTag>& tags, ProjectFn project) {
    if (!dl) return;
    for (size_t i = 0; i < tags.size(); ++i) {
        const BreakTag& r = tags[i];
        float sx = 0.0f, sy = 0.0f;
        if (!project(r.x, r.y, r.z, &sx, &sy)) continue;
        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", r.percent);
        const float t = Clamp01((float)r.percent / 100.0f);
        // Other players' progress shifts from amber to red; own mining stays neutral.
        const ImU32 col = r.self ? IM_COL32(226, 234, 242, 250) : Mix(SemanticWarn(), SemanticBad(), t);
        const float small = ImGui::GetFontSize() * 0.85f;
        const ImVec2 ts = ImGui::CalcTextSize(pct);
        const float nameW = r.breaker.empty() ? 0.0f : TextWidth(r.breaker.c_str(), small);
        const float wBox = (std::max)(ts.x, nameW) + 12.0f;
        const float hBox = ts.y + (r.breaker.empty() ? 0.0f : small + 2.0f) + 8.0f;
        const ImVec2 a(sx - wBox * 0.5f, sy - hBox * 0.5f);
        const ImVec2 b(sx + wBox * 0.5f, sy + hBox * 0.5f);
        dl->AddRectFilled(a, b, IM_COL32(10, 15, 24, 210), 4.0f);
        dl->AddRect(a, b, WithAlpha(col, 170), 4.0f);
        dl->AddRectFilled(ImVec2(a.x + 2.0f, b.y - 3.0f),
                          ImVec2(a.x + 2.0f + (wBox - 4.0f) * t, b.y - 1.0f), col, 1.0f);
        dl->AddText(ImVec2(sx - ts.x * 0.5f, a.y + 3.0f), col, pct);
        if (!r.breaker.empty())
            TextCentered(dl, sx, a.y + 3.0f + ts.y + 1.0f, r.breaker.c_str(), small, IM_COL32(190, 202, 214, 230));
    }
}

struct NotificationToast {
    int level = 2; // 0=critical, 1=warning, 2=info, 3=debug
    std::string tag;
    std::string title;
    std::string message;
    float ageSec = 0.0f;
    float durationSec = 3.5f;
};

// Bottom-right glass toast stack shared by both bridges. Anchored above the
// bottom edge so it stays clear of the top-right module list and bottom-center
// closest-player card.
inline void DrawNotifications(ImDrawList* dl, const Theme& th,
                              int winW, int winH,
                              const std::vector<NotificationToast>& toasts) {
    if (!dl || toasts.empty() || winW <= 0 || winH <= 0) return;
    if (!ImGui::GetFont() || ImGui::GetFontSize() <= 0.0f) return;

    const float padX = 10.0f;
    const float padY = 7.0f;
    const float gapY = 6.0f;
    const float marginRight = 14.0f;
    const float marginBottom = 14.0f;
    const float availW = (std::max)(80.0f, (float)winW - marginRight * 2.0f);
    const float maxW = (std::min)(availW, (std::min)(360.0f, (float)winW * 0.42f));
    const float minW = (std::min)(210.0f, maxW);
    const float fs = (std::max)(11.0f, ImGui::GetFontSize() * 0.90f);
    const float small = fs * 0.84f;
    const float tagSize = fs * 0.86f;

    float cursorY = (float)winH - marginBottom;
    for (size_t i = 0; i < toasts.size(); ++i) {
        const NotificationToast& t = toasts[i];
        if (t.durationSec <= 0.0f) continue;
        const float remaining = t.durationSec - t.ageSec;
        if (remaining <= 0.0f) continue;

        const float fadeIn = Clamp01(t.ageSec / 0.14f);
        const float fadeOut = Clamp01(remaining / 0.35f);
        const float alpha = fadeIn * fadeOut;
        if (alpha <= 0.01f) continue;

        ImU32 accent = th.accent;
        if (t.level <= 0) accent = SemanticBad();
        else if (t.level == 1) accent = SemanticWarn();
        else if (t.level >= 3) accent = Mix(th.accent2, th.textDim, 0.35f);

        std::string tag = t.tag.empty() ? "Info" : t.tag;
        for (size_t j = 1; j < tag.size(); ++j)
            tag[j] = (char)std::tolower((unsigned char)tag[j]);
        const char* titleText = t.title.c_str();
        const char* msgText = t.message.c_str();

        const float tagW = TextWidth(tag.c_str(), tagSize);
        const float titleW = t.title.empty() ? 0.0f : TextWidth(titleText, fs);
        const float msgW = t.message.empty() ? 0.0f : TextWidth(msgText, small);
        const float headerW = tagW + (titleW > 0.0f ? 12.0f + titleW : 0.0f);
        const float boxW = (std::max)(minW, (std::min)(maxW, (std::max)(headerW, msgW) + padX * 2.0f));

        const bool hasMsg = !t.message.empty();
        const float wrapW = (std::max)(60.0f, boxW - padX * 2.0f);
        ImVec2 msgSize(0.0f, 0.0f);
        if (hasMsg && ImGui::GetFont()) {
            msgSize = ImGui::GetFont()->CalcTextSizeA(small, 10000.0f, wrapW, msgText);
        } else if (hasMsg) {
            msgSize = ImVec2(msgW, small);
        }
        const float headerH = fs;
        const float boxH = padY + headerH + (hasMsg ? 3.0f + msgSize.y : 0.0f) + padY + 2.0f;
        if (cursorY - boxH < 8.0f) break;

        const float slideX = (1.0f - fadeIn) * 18.0f;
        const float x1 = (float)winW - marginRight + slideX;
        const float x0 = x1 - boxW;
        const float y1 = cursorY;
        const float y0 = y1 - boxH;
        cursorY = y0 - gapY;

        Panel(dl, th, ImVec2(x0, y0), ImVec2(x1, y1), 1.0f, alpha);
        const float textX = x0 + padX;
        const float headerY = y0 + padY;
        const float tagX = t.title.empty() ? textX : x1 - padX - tagW;
        Text(dl, ImVec2(tagX, headerY + (headerH - tagSize) * 0.5f),
             tag.c_str(), tagSize, ScaleAlpha(accent, alpha));
        if (!t.title.empty()) {
            dl->PushClipRect(ImVec2(textX, headerY), ImVec2(tagX - 6.0f, headerY + headerH + 2.0f), true);
            Text(dl, ImVec2(textX, headerY), titleText, fs, ScaleAlpha(th.text, alpha));
            dl->PopClipRect();
        }
        if (hasMsg && ImGui::GetFont()) {
            dl->AddText(ImGui::GetFont(), small, ImVec2(textX, headerY + headerH + 3.0f),
                        ScaleAlpha(th.textDim, alpha), msgText, nullptr, wrapW);
        }

        const float pct = Clamp01(remaining / t.durationSec);
        dl->AddRectFilled(ImVec2(textX, y1 - 4.0f),
                          ImVec2(textX + (boxW - padX * 2.0f) * pct, y1 - 2.5f),
                          ScaleAlpha(WithAlpha(accent, 190), alpha), 1.0f);
    }
}

} // namespace ui
} // namespace aoko
