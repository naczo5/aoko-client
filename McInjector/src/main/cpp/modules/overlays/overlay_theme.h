#pragma once
// Shared overlay theme: one ImU32 palette mapping for both native bridges.

#include "overlay_ui.h"

#include <string>

namespace aoko {
namespace ui {

// Fields are limited to the palette entries the bridges actually draw.
struct OverlayTheme {
    ImU32 accentPrimary;
    ImU32 accentSecondary;
    ImU32 accentTertiary;
    ImU32 moduleBg;
    ImU32 moduleText;
    ImU32 moduleTextShadow;
    ImU32 moduleTagText;
    ImU32 moduleOutlinedBg;
    ImU32 moduleGlassBorder;
    bool isGradient;
    bool isTriColor;
};

OverlayTheme ResolveOverlayTheme(const std::string& guiTheme);
Theme BuildOverlayUiTheme(const OverlayTheme& theme);

// Accent used by distance-faded ESP boxes. `truncate` keeps the 26.x
// truncating lerp; false keeps the 1.8.9 rounded lerp.
ImU32 OverlayThemeAccentForDistance(const OverlayTheme& theme, float t, bool truncate);

} // namespace ui
} // namespace aoko
