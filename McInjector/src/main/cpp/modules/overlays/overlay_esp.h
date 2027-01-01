#pragma once
// Shared ESP / world-overlay drawing: block ESP, chest ESP box, BedPlates,
// fireball warning, TNT timer and the beta overlay dispatcher.

#include "bridge_config.h"
#include "overlay_ui.h"
#include "overlay_theme.h"
#include "overlay_projection.h"
#include "hud_layout.h"
#include "block_esp_common.h"
#include "base_finder_common.h"
#include "base_finder_signals.h"
#include "bedplates_common.h"
#include "beta_modules_core.h"

#include <functional>
#include <string>
#include <vector>

namespace aoko {
namespace ui {

using EspProjectFn = std::function<bool(double x, double y, double z, float* sx, float* sy)>;

struct EspBlockRenderData {
    double x, y, z;
    unsigned int color;
    double dist;
};

struct EspBedPlateRenderData {
    int x, y, z;
    double dist;
    std::vector<std::string> blocks;
};

struct EspTntRenderData {
    double x, y, z;
    float fuseSeconds;
    uint64_t sampleMs = 0;
};

struct EspPlayerRenderData {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double dist = 0.0;
    float health = 20.0f;
    bool healthValid = false;
};

void DrawRadar(ImDrawList* fg,
               int winW, int winH,
               const std::vector<EspPlayerRenderData>& players,
               double camX, double camZ, float camYaw,
               const lc::HudLayout& hudLayout,
               const Theme& uiTheme,
               float radiusBlocks = 64.0f);

void DrawPlayerEsp(ImDrawList* fg,
                   int winW, int winH,
                   const std::vector<EspPlayerRenderData>& players,
                   const Theme& uiTheme,
                   const EspProjectFn& project,
                   bool mode3d = false);

void DrawPointers(ImDrawList* fg,
                  int winW, int winH,
                  const std::vector<EspPlayerRenderData>& players,
                  double camX, double camZ, float camYaw,
                  const Theme& uiTheme,
                  float maxRange = 64.0f,
                  float skipWithinDeg = 32.0f);

void DrawPlayerOverlays(ImDrawList* fg,
                        int winW, int winH,
                        const std::vector<EspPlayerRenderData>& players,
                        double camX, double camZ, float camYaw,
                        const lc::HudLayout& hudLayout,
                        const Theme& uiTheme,
                        const lc::SharedConfig& cfg,
                        const EspProjectFn& project);

void DrawFreecamBodyMarker(ImDrawList* fg,
                           int winW, int winH,
                           double bodyX, double bodyY, double bodyZ,
                           double distanceBlocks,
                           const Theme& uiTheme,
                           const EspProjectFn& project);

struct EspBlockEspOptions {
    bool boxes = false;
    bool mode3d = false;
    bool tracers = false;
    bool hud = false;
    int minBoxCorners = 8;
};

void DrawBlockEsp(ImDrawList* fg,
                  int winW, int winH,
                  const std::vector<EspBlockRenderData>& blocks,
                  const std::vector<lc::BlockEspTargetDef>& targets,
                  const EspBlockEspOptions& options,
                  const lc::HudLayout& hudLayout,
                  const Theme& uiTheme,
                  const EspProjectFn& project);

struct EspBaseFinderOptions {
    bool columns = true;
    bool tracers = true;
    bool hud = true;
    double arrivalHideDist = 12.0;
    double tracerMaxDist = 2500.0;
    double highlightRange = 96.0;
};

void DrawBaseFinder(ImDrawList* fg,
                    int winW, int winH,
                    const std::vector<lc::BaseSite>& sites,
                    double camX, double camY, double camZ, float camYaw,
                    const EspBaseFinderOptions& options,
                    const lc::HudLayout& hudLayout,
                    const Theme& uiTheme,
                    const EspProjectFn& project);

void DrawBaseFinderLiveAndInspect(ImDrawList* fg,
                                  int winW, int winH,
                                  const std::vector<lc::BaseLiveMarker>& markers,
                                  bool detailLimited,
                                  double camX, double camY, double camZ,
                                  float camYaw, float camPitch,
                                  bool showInspectCard,
                                  const Theme& uiTheme,
                                  const EspProjectFn& project);

struct EspBoxRect {
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
    bool valid = false;
};

EspBoxRect ComputeEspBoxRect(double centerX, double centerY, double centerZ, double half,
                             bool hasCachedRect,
                             float cachedMinX, float cachedMinY,
                             float cachedMaxX, float cachedMaxY,
                             int winW, int winH, int minCorners,
                             const EspProjectFn& project);

bool DrawBox3D(ImDrawList* fg,
               double centerX, double centerY, double centerZ,
               double halfX, double halfY, double halfZ,
               int winW, int winH,
               ImU32 lineColor, float fillAlpha, float thickness,
               int minCorners,
               const EspProjectFn& project,
               EspBoxRect* outBounds = nullptr);

void DrawChestEspBox(ImDrawList* fg, const OverlayTheme& theme,
                     float minX, float minY, float maxX, float maxY,
                     double dist, bool truncateGradient);

void DrawChestEspBox3D(ImDrawList* fg, const OverlayTheme& theme,
                       double centerX, double centerY, double centerZ,
                       double half, int winW, int winH, int minCorners,
                       double dist, bool truncateGradient,
                       const EspProjectFn& project);

void DrawBedPlates(ImDrawList* fg,
                   int winW, int winH,
                   const std::vector<EspBedPlateRenderData>& plates,
                   bool showDistance,
                   const OverlayTheme& theme,
                   const EspProjectFn& project);

struct FireballTarget {
    double x, y, z;
    const char* name;
    double dist;
};

void DrawFireballWarning(ImDrawList* fg,
                         int winW, int winH,
                         const OverlayTheme& theme,
                         bool drawBox, bool drawArrow,
                         const std::vector<FireballTarget>& targets,
                         double camX, double camZ, float camYaw,
                         const EspProjectFn& project,
                         bool mode3d = false);

struct TntTimerOptions {
    Theme theme;
    bool pulse = true;
    uint64_t now = 0;
    bool cullToViewport = false;
};

void DrawTntTimer(ImDrawList* bg,
                  int winW, int winH,
                  const std::vector<EspTntRenderData>& tnts,
                  const TntTimerOptions& options,
                  const EspProjectFn& project);

struct BetaOverlayInput {
    const std::vector<lc::beta::TrajPoint>* trajectoryPoints = nullptr;
    bool trajectoryActive = false;
    int trajectoryGlow = 65;
    bool trajectoryHitBlock = false;
    lc::beta::TrajPoint trajectoryImpact = { 0.0, 0.0, 0.0 };
    const std::vector<MurderTag>* murderTags = nullptr;
    const std::vector<BreakTag>* breakTags = nullptr;
};

void DrawBetaOverlays(ImDrawList* fg, ImDrawList* bg,
                      int winW, int winH,
                      const Theme& uiTheme,
                      const BetaOverlayInput& input,
                      const EspProjectFn& project);

} // namespace ui
} // namespace aoko
