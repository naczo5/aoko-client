#include "overlay_theme.h"

#include <cctype>

namespace aoko {
namespace ui {

static ImU32 ThemeImU32FromPalette(const ThemeRgba& color) {
    return IM_COL32(color.r, color.g, color.b, color.a);
}

static std::string LowerThemeKey(std::string value) {
    for (char& ch : value) ch = (char)std::tolower((unsigned char)ch);
    return value;
}

OverlayTheme ResolveOverlayTheme(const std::string& guiTheme) {
    const ThemePalette& p = ResolveThemePalette(LowerThemeKey(guiTheme));
    OverlayTheme theme;
    theme.accentPrimary = ThemeImU32FromPalette(p.accentPrimary);
    theme.accentSecondary = ThemeImU32FromPalette(p.accentSecondary);
    theme.accentTertiary = ThemeImU32FromPalette(p.accentTertiary);
    theme.moduleBg = ThemeImU32FromPalette(p.moduleBg);
    theme.moduleText = ThemeImU32FromPalette(p.moduleText);
    theme.moduleTextShadow = ThemeImU32FromPalette(p.moduleTextShadow);
    theme.moduleTagText = ThemeImU32FromPalette(p.moduleTagText);
    theme.moduleOutlinedBg = ThemeImU32FromPalette(p.moduleOutlinedBg);
    theme.moduleGlassBorder = ThemeImU32FromPalette(p.moduleGlassBorder);
    theme.isGradient = p.gradient;
    theme.isTriColor = p.triColor;
    return theme;
}

Theme BuildOverlayUiTheme(const OverlayTheme& t) {
    Theme u;
    u.accent = t.accentPrimary;
    u.accent2 = t.accentSecondary;
    u.accent3 = t.accentTertiary;
    u.text = t.moduleText;
    u.textDim = t.moduleTagText;
    u.textFaint = WithAlpha(t.moduleTagText, 165);
    u.panel = Mix(t.moduleBg, IM_COL32(7, 18, 31, 255), 0.18f);
    u.panelTop = Mix(t.moduleOutlinedBg, IM_COL32(255, 255, 255, 255), 0.07f);
    u.border = WithAlpha(t.moduleGlassBorder, 82);
    u.highlight = IM_COL32(255, 255, 255, 28);
    u.shadow = IM_COL32(0, 0, 0, 165);
    u.gradient = t.isGradient;
    u.triColor = t.isTriColor;
    return u;
}

static int LegacyColorByte(float v) {
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    return (int)(v * 255.0f + 0.5f);
}

ImU32 OverlayThemeAccentForDistance(const OverlayTheme& theme, float t, bool truncate) {
    if (!theme.isGradient) return theme.accentPrimary;
    const ImU32 c1 = theme.accentPrimary;
    const ImU32 c2 = theme.accentSecondary;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    const int r1 = (c1 >> IM_COL32_R_SHIFT) & 0xFF;
    const int g1 = (c1 >> IM_COL32_G_SHIFT) & 0xFF;
    const int b1 = (c1 >> IM_COL32_B_SHIFT) & 0xFF;
    const int a1 = (c1 >> IM_COL32_A_SHIFT) & 0xFF;
    const int r2 = (c2 >> IM_COL32_R_SHIFT) & 0xFF;
    const int g2 = (c2 >> IM_COL32_G_SHIFT) & 0xFF;
    const int b2 = (c2 >> IM_COL32_B_SHIFT) & 0xFF;
    const int a2 = (c2 >> IM_COL32_A_SHIFT) & 0xFF;
    if (truncate) {
        return IM_COL32((int)(r1 + (r2 - r1) * t), (int)(g1 + (g2 - g1) * t),
                        (int)(b1 + (b2 - b1) * t), (int)(a1 + (a2 - a1) * t));
    }
    const float fr1 = (float)r1 / 255.0f;
    const float fg1 = (float)g1 / 255.0f;
    const float fb1 = (float)b1 / 255.0f;
    const float fa1 = (float)a1 / 255.0f;
    const float fr2 = (float)r2 / 255.0f;
    const float fg2 = (float)g2 / 255.0f;
    const float fb2 = (float)b2 / 255.0f;
    const float fa2 = (float)a2 / 255.0f;
    return IM_COL32(
        LegacyColorByte(fr1 + (fr2 - fr1) * t),
        LegacyColorByte(fg1 + (fg2 - fg1) * t),
        LegacyColorByte(fb1 + (fb2 - fb1) * t),
        LegacyColorByte(fa1 + (fa2 - fa1) * t));
}

} // namespace ui
} // namespace aoko
