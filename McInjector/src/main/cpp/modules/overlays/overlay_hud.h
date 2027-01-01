#pragma once
// Shared HUD pieces: editor gesture/outlines, module list/watermark, GTB hint.

#include "bridge_config.h"
#include "overlay_ui.h"
#include "hud_layout.h"

#include <string>
#include <vector>

namespace aoko {
namespace ui {

struct HudEditorElement {
    std::string id;
    ImVec2 tl;
    float w;
    float h;
};

struct HudEditorInput {
    int winW = 0;
    int winH = 0;
    float moduleListBaseWidth = 220.0f;
    float moduleListBaseHeight = 240.0f;
    int mascotSize = 2;
    ImVec2 mouse = ImVec2(0, 0);
    bool mouseDown = false;
    bool mouseClicked = false;
    bool mouseReleased = false;
};

// Applies one HUD editor frame to the caller-owned editor/layout state.
void UpdateHudEditorState(const HudEditorInput& input,
                          lc::HudEditorState& editor,
                          lc::HudLayout& layout,
                          std::vector<HudEditorElement>& elements);

// Moves any visible, movable element directly when the cursor is free, without
// requiring Edit HUD mode to be enabled.
void UpdateDirectHudDrag(const HudEditorInput& input,
                         bool cursorAvailable,
                         const std::vector<HudEditorElement>& elements,
                         lc::HudEditorState& editor,
                         lc::HudLayout& layout);

// Flags telling direct-drag which movable HUD panels are currently visible.
struct DirectDragVisibility {
    bool moduleList = false;
    bool closestPlayer = false;
    bool pixelParty = false;
    bool gtbHint = false;
    bool radar = false;
    bool baseFinder = false;
    bool mascotAoko = false;
    bool mascotAlice = false;
    int mascotSize = 2;
    float moduleListBaseWidth = 220.0f;
    float moduleListBaseHeight = 240.0f;
};

// Collects screen-space rects for visible, movable HUD elements (both bridges share this).
void CollectDirectDragElements(const DirectDragVisibility& vis,
                               const lc::HudLayout& layout,
                               int winW,
                               int winH,
                               std::vector<HudEditorElement>& out);

// Draws a subtle hover/grab border for direct cursor-drag when Edit HUD is off.
void DrawDirectDragHoverOutline(ImDrawList* fg,
                                const std::vector<HudEditorElement>& elements,
                                const lc::HudLayout& layout,
                                ImVec2 mouse,
                                const std::string& grabbedId,
                                ImU32 accentColor);

// Returns true when `pos` lies inside any movable element in `elements`.
bool HitTestMovableHudElement(const std::vector<HudEditorElement>& elements,
                              const lc::HudLayout& layout,
                              ImVec2 pos);

void DrawHudEditorOutlines(ImDrawList* fg,
                           const std::vector<HudEditorElement>& elements,
                           const lc::HudLayout& layout,
                           const std::string& grabbedId,
                           int winW, int winH);

struct HudModuleListResult {
    bool updated = false;
    float baseWidth = 0.0f;
    float baseHeight = 0.0f;
};

struct HudModuleListInput {
    const ModuleEntryState* states = nullptr;
    size_t stateCount = 0;
    bool showLogo = true;
    bool effects = false;
    int style = 0;
    lc::HudElementLayout layout;
    int winW = 0;
    int winH = 0;
    float dt = 0.0f;
    Telemetry telemetry;
};

struct HudGtbInput {
    const char* hint = nullptr;
    const char* preview = nullptr;
    int count = 0;
    int winW = 0;
    int winH = 0;
};

enum HudPanelOrder {
    kModuleListThenGtb,
    kGtbThenModuleList
};

struct HudFrameInput {
    bool renderModuleList = false;
    bool renderGtb = false;
    // 1.8.9 RenderHUD returned before GTB too when showModuleList was off;
    // 26.x draws GTB independently. Keep that difference explicit.
    bool moduleListGatesGtb = false;
    HudPanelOrder order = kModuleListThenGtb;
    const Theme* theme = nullptr;
    HudModuleListInput moduleList;
    HudGtbInput gtb;
};

// Each bridge retains its own module animation state between frames.
void DrawHudFrame(ImDrawList* fg,
                  const HudFrameInput& input,
                  ModuleList& moduleList,
                  HudModuleListResult* result);

// Version-specific module-list flags supplied by each bridge.
struct ModuleListBridgeFlags {
    bool closestPlayer = false;
    bool jitter = false;
    float reachMax = 0.0f;
    bool includeModernOnly = false;
    bool triggerbot = false;
    bool autoMace = false;
    bool autoCrystal = false;
    bool anchorAura = false;
    bool autoTotem = false;
    int baseFinderCount = 0;
};

// Populates `out` with the HUD module-list entries shared across both bridges
// plus any modern-only entries enabled by `flags`.
void BuildSharedModuleEntries(const lc::SharedConfig& cfg,
                              const char* cpsTag,
                              const ModuleListBridgeFlags& flags,
                              std::vector<ModuleEntryState>& out);

} // namespace ui
} // namespace aoko
