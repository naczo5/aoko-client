#pragma once
// Shared HUD cards: closest-player, pixel-party, fight-status and arrow resolver.

#include "overlay_ui.h"
#include "hud_layout.h"
#include "fight_status_core.h"

#include <string>

namespace aoko {
namespace ui {

// Compass arrow for a projected screen offset or a yaw delta in degrees.
char ArrowFromScreenDelta(float dxScreen, float dyScreen);
char ArrowFromYawDelta(float deltaDeg);
char ArrowFromYaw(float localYawDeg, double toX, double toZ);

struct HealthMotion {
    uint64_t id = 0;
    float fill = 0, trail = 0, last = 0;

    void update(uint64_t player, float value, float time) {
        const float dt = time - last;
        if (!player || player != id || dt < 0 || dt > 0.35f) {
            fill = trail = value;
        } else {
            fill += (value - fill) * (1.0f - std::exp(-24.0f * dt));
            trail = (std::max)(fill, trail + (value - trail) * (1.0f - std::exp(-5.0f * dt)));
        }
        id = player;
        last = time;
    }
};

struct ClosestPlayerHudInput {
    uint64_t id = 0;
    bool portrait = false;
    const char* name = nullptr;
    const char* heldText = nullptr;
    double health = 20.0;
    bool healthKnown = true;
    int armor = -1;
    bool showHealth = true;
    bool showArmor = true;
    bool showHeldItem = true;
    double distance = 0.0;
    char dirArrow = '^';
};

void DrawClosestPlayerHud(ImDrawList* fg,
                          const Theme& uiTheme,
                          const lc::HudLayout& hudLayout,
                          int winW, int winH,
                          const ClosestPlayerHudInput& input,
                          float time);

struct PixelPartyCardMetrics {
    float width;
    float height;
};

PixelPartyCardMetrics MeasurePixelPartyCard(float scale,
                                             const char* mainText,
                                             const char* statusText);

struct PixelPartyCardSpec {
    float rx = 0.0f;
    float ry = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float scale = 1.0f;
    bool targetFound = false;
    bool holdingValid = false;
    ImU32 partyColor = 0;
    const char* mainText = nullptr;
    const char* statusText = nullptr;
    char dirArrow = '^';
    float distance = 0.0f;
    float time = 0.0f;
};

void DrawPixelPartyCard(ImDrawList* fg, const Theme& uiTheme,
                        const PixelPartyCardSpec& spec);

struct FightStatusColors {
    ImU32 barBg;
    ImU32 advantageFill;
    ImU32 disadvantageFill;
    ImU32 midLine;
    ImU32 border;
    ImU32 stateWin;
    ImU32 stateLose;
    ImU32 stateEven;
    ImU32 textShadow;
    ImU32 predictionText;
};

void DrawFightStatusCard(ImDrawList* fg, int winW, int winH,
                         float feetX, float feetY, float headX, float headY,
                         const fightstatus::FightStatusResult& result,
                         float normalizedAdvantage,
                         const FightStatusColors& colors);

} // namespace ui
} // namespace aoko
