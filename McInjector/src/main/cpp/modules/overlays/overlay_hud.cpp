#include "overlay_hud.h"
#include "modules/overlays/overlay_mascots.h"

#include <cstdio>
#include <cstring>
#include <sstream>

namespace aoko {
namespace ui {

static const char* const kEditorBaseIds[] = {
    lc::ELEM_MODULELIST, lc::ELEM_CLOSESTPLAYER, lc::ELEM_PIXELPARTY,
    lc::ELEM_GTBHINT, lc::ELEM_RADAR, lc::ELEM_BASEFINDER,
    lc::ELEM_MASCOT_AOKO, lc::ELEM_MASCOT_ALICE, nullptr
};
static const float kEditorBaseWidths[] = { 120.0f, 220.0f, 220.0f, 220.0f, 148.0f, 210.0f, 78.0f, 78.0f };
static const float kEditorBaseHeights[] = { 200.0f, 62.0f, 55.0f, 80.0f, 148.0f, 120.0f, 114.0f, 114.0f };

static MascotCharacter CharacterFor(const char* id) {
    return std::strcmp(id, lc::ELEM_MASCOT_ALICE) == 0 ? kMascotAlice : kMascotAoko;
}

static void MoveElement(const HudEditorInput& input, const lc::HudEditorState& editor, lc::HudElementLayout& el) {
    el.x = lc::ClampHudCoord((input.mouse.x - editor.grabOffset.x) / input.winW);
    el.y = lc::ClampHudCoord((input.mouse.y - editor.grabOffset.y) / input.winH);
}

void UpdateHudEditorState(const HudEditorInput& input,
                          lc::HudEditorState& editor,
                          lc::HudLayout& layout,
                          std::vector<HudEditorElement>& elements) {
    if (!editor.active) return;
    if (input.winW <= 0 || input.winH <= 0) return;
    elements.clear();

    // Only screen-anchored panels are editable. Nametags and chest ESP boxes
    // stay attached to the player/chest in the world and are NOT listed here.
    for (int i = 0; kEditorBaseIds[i]; ++i) {
        lc::HudElementLayout el = layout.Resolve(kEditorBaseIds[i]);
        float sw = kEditorBaseWidths[i] * el.scale;
        float sh = kEditorBaseHeights[i] * el.scale;
        if (std::strcmp(kEditorBaseIds[i], lc::ELEM_MODULELIST) == 0) {
            sw = input.moduleListBaseWidth * el.scale;
            sh = input.moduleListBaseHeight * el.scale;
        } else if (std::strcmp(kEditorBaseIds[i], lc::ELEM_MASCOT_AOKO) == 0 ||
                   std::strcmp(kEditorBaseIds[i], lc::ELEM_MASCOT_ALICE) == 0) {
            int px = 3;
            MeasureMascot(input.mascotSize, el.scale, sw, sh, px, CharacterFor(kEditorBaseIds[i]));
        }
        ImVec2 tl = lc::HudElementPixelPos(el, sw, sh, input.winW, input.winH);
        elements.push_back({ kEditorBaseIds[i], tl, sw, sh });
    }

    const ImVec2 mouse = input.mouse;

    // 1. Begin gesture: hit-test on click
    if (input.mouseClicked && editor.grabbedId.empty()) {
        const float gripSize = 14.0f;
        for (const auto& e : elements) {
            lc::HudElementLayout el = layout.Resolve(e.id);
            if (!el.movable && !el.resizable) continue;

            ImVec2 gripTL(e.tl.x + e.w - gripSize, e.tl.y + e.h - gripSize);
            ImVec2 gripBR(e.tl.x + e.w, e.tl.y + e.h);
            bool inGrip = el.resizable &&
                mouse.x >= gripTL.x && mouse.x <= gripBR.x &&
                mouse.y >= gripTL.y && mouse.y <= gripBR.y;
            bool inBody = el.movable &&
                mouse.x >= e.tl.x && mouse.x <= e.tl.x + e.w &&
                mouse.y >= e.tl.y && mouse.y <= e.tl.y + e.h;

            if (inGrip) {
                editor.grabbedId = e.id;
                editor.mode = lc::HudEditorState::Mode::Resize;
                editor.resizeStartMouseX = mouse.x;
                editor.resizeStartW = e.w;
                break;
            } else if (inBody) {
                editor.grabbedId = e.id;
                editor.mode = lc::HudEditorState::Mode::Move;
                editor.grabOffset = ImVec2(mouse.x - e.tl.x, mouse.y - e.tl.y);
                break;
            }
        }
    }

    // 2. Apply gesture while held
    if (!editor.grabbedId.empty() && input.mouseDown) {
        lc::HudElementLayout& el = layout.elements[editor.grabbedId];
        if (editor.mode == lc::HudEditorState::Mode::Move) {
            MoveElement(input, editor, el);
            for (auto& e : elements) {
                if (e.id == editor.grabbedId) {
                    e.tl = lc::HudElementPixelPos(el, e.w, e.h, input.winW, input.winH);
                    break;
                }
            }
        } else if (editor.mode == lc::HudEditorState::Mode::Resize) {
            float baseW = 120.0f;
            for (int i = 0; kEditorBaseIds[i]; ++i) {
                if (editor.grabbedId == kEditorBaseIds[i]) { baseW = kEditorBaseWidths[i]; break; }
            }
            if (editor.grabbedId == lc::ELEM_MODULELIST && input.moduleListBaseWidth > 1.0f) {
                baseW = input.moduleListBaseWidth;
            } else if (editor.grabbedId == lc::ELEM_MASCOT_AOKO ||
                       editor.grabbedId == lc::ELEM_MASCOT_ALICE) {
                float h;
                int px;
                MeasureMascot(input.mascotSize, 1.0f, baseW, h, px, CharacterFor(editor.grabbedId.c_str()));
            }
            const bool rightAnchored = (editor.grabbedId == lc::ELEM_MODULELIST);
            const float deltaX = mouse.x - editor.resizeStartMouseX;
            const float desiredW = rightAnchored
                ? editor.resizeStartW - deltaX
                : editor.resizeStartW + deltaX;
            el.scale = lc::ClampHudScale(desiredW / baseW);
            // Do not rewrite el.x here. It is a normalized left anchor and the
            // default right-aligned list relies on HudElementPixelPos clamping to
            // keep its right edge steady as the content width changes.
        }
    }

    // 3. End gesture on release or if cursor/mouse disappeared (prevents stuck drags).
    if ((input.mouseReleased || (!input.mouseDown && !input.mouseClicked)) && !editor.grabbedId.empty()) {
        editor.grabbedId.clear();
        editor.mode = lc::HudEditorState::Mode::None;
        editor.directDragActive = false;
        editor.layoutDirty = true;
    }
}

void CollectDirectDragElements(const DirectDragVisibility& vis,
                               const lc::HudLayout& layout,
                               int winW,
                               int winH,
                               std::vector<HudEditorElement>& out) {
    out.clear();
    if (winW <= 0 || winH <= 0) return;

    auto push = [&](const char* id, float baseW, float baseH) {
        const lc::HudElementLayout el = layout.Resolve(id);
        if (!el.movable) return;
        const float sw = baseW * el.scale;
        const float sh = baseH * el.scale;
        out.push_back({ id, lc::HudElementPixelPos(el, sw, sh, winW, winH), sw, sh });
    };

    if (vis.moduleList) {
        push(lc::ELEM_MODULELIST, vis.moduleListBaseWidth, vis.moduleListBaseHeight);
    }
    if (vis.closestPlayer) push(lc::ELEM_CLOSESTPLAYER, 220.0f, 62.0f);
    if (vis.pixelParty) push(lc::ELEM_PIXELPARTY, 220.0f, 55.0f);
    if (vis.gtbHint) push(lc::ELEM_GTBHINT, 220.0f, 80.0f);
    if (vis.radar) push(lc::ELEM_RADAR, 148.0f, 148.0f);
    if (vis.baseFinder) push(lc::ELEM_BASEFINDER, 210.0f, 120.0f);

    auto pushMascot = [&](const char* id) {
        const lc::HudElementLayout el = layout.Resolve(id);
        if (!el.movable) return;
        float w = 0.0f, h = 0.0f;
        int px = 3;
        MeasureMascot(vis.mascotSize, el.scale, w, h, px, CharacterFor(id));
        out.push_back({ id, lc::HudElementPixelPos(el, w, h, winW, winH), w, h });
    };
    if (vis.mascotAoko) pushMascot(lc::ELEM_MASCOT_AOKO);
    if (vis.mascotAlice) pushMascot(lc::ELEM_MASCOT_ALICE);
}

void DrawDirectDragHoverOutline(ImDrawList* fg,
                                const std::vector<HudEditorElement>& elements,
                                const lc::HudLayout& layout,
                                ImVec2 mouse,
                                const std::string& grabbedId,
                                ImU32 accentColor) {
    if (!fg || elements.empty()) return;

    const HudEditorElement* target = nullptr;
    bool isGrabbed = false;
    if (!grabbedId.empty()) {
        for (size_t i = 0; i < elements.size(); ++i) {
            if (elements[i].id == grabbedId) {
                target = &elements[i];
                isGrabbed = true;
                break;
            }
        }
    } else {
        for (int i = (int)elements.size() - 1; i >= 0; --i) {
            const HudEditorElement& e = elements[(size_t)i];
            if (!layout.Resolve(e.id).movable) continue;
            if (mouse.x >= e.tl.x && mouse.x <= e.tl.x + e.w &&
                mouse.y >= e.tl.y && mouse.y <= e.tl.y + e.h) {
                target = &e;
                break;
            }
        }
    }
    if (!target) return;

    // Mascots already draw their own subtle hover/grab border.
    if (target->id == lc::ELEM_MASCOT_AOKO || target->id == lc::ELEM_MASCOT_ALICE) return;

    const float pad = 2.0f;
    const lc::HudElementLayout resolved = layout.Resolve(target->id);
    const ImVec2 liveTl = lc::HudElementPixelPos(resolved, target->w, target->h,
                                                 (int)ImGui::GetIO().DisplaySize.x,
                                                 (int)ImGui::GetIO().DisplaySize.y);
    const ImVec2 tl = (ImGui::GetIO().DisplaySize.x > 0.0f && ImGui::GetIO().DisplaySize.y > 0.0f)
        ? liveTl : target->tl;
    const ImVec2 a(tl.x - pad, tl.y - pad);
    const ImVec2 b(tl.x + target->w + pad, tl.y + target->h + pad);
    const ImU32 border = isGrabbed
        ? IM_COL32(255, 210, 110, 220)
        : WithAlpha(accentColor, 150);
    const ImU32 fill = isGrabbed
        ? IM_COL32(255, 210, 110, 20)
        : WithAlpha(accentColor, 16);
    fg->AddRectFilled(a, b, fill, 4.0f);
    fg->AddRect(a, b, border, 4.0f, 0, isGrabbed ? 1.5f : 1.0f);
}

bool HitTestMovableHudElement(const std::vector<HudEditorElement>& elements,
                              const lc::HudLayout& layout,
                              ImVec2 pos) {
    for (int i = (int)elements.size() - 1; i >= 0; --i) {
        const HudEditorElement& e = elements[(size_t)i];
        if (!layout.Resolve(e.id).movable) continue;
        if (pos.x >= e.tl.x && pos.x <= e.tl.x + e.w &&
            pos.y >= e.tl.y && pos.y <= e.tl.y + e.h) {
            return true;
        }
    }
    return false;
}

void UpdateDirectHudDrag(const HudEditorInput& input,
                         bool cursorAvailable,
                         const std::vector<HudEditorElement>& elements,
                         lc::HudEditorState& editor,
                         lc::HudLayout& layout) {
    if (editor.active || input.winW <= 0 || input.winH <= 0) return;

    const ImVec2 mouse = input.mouse;

    // 1. Begin direct move if cursor is visible and user clicks a movable item.
    if (input.mouseClicked && cursorAvailable && editor.grabbedId.empty()) {
        for (int i = (int)elements.size() - 1; i >= 0; --i) {
            const HudEditorElement& e = elements[(size_t)i];
            if (!layout.Resolve(e.id).movable) continue;
            if (mouse.x >= e.tl.x && mouse.x <= e.tl.x + e.w &&
                mouse.y >= e.tl.y && mouse.y <= e.tl.y + e.h) {
                editor.grabbedId = e.id;
                editor.mode = lc::HudEditorState::Mode::Move;
                editor.directDragActive = true;
                editor.grabOffset = ImVec2(mouse.x - e.tl.x, mouse.y - e.tl.y);
                break;
            }
        }
    }

    // 2. Apply move while held.
    if (editor.directDragActive && !editor.grabbedId.empty() && input.mouseDown) {
        lc::HudElementLayout& el = layout.elements[editor.grabbedId];
        MoveElement(input, editor, el);
    }

    // 3. End gesture on release (or if cursor disappeared / button went up).
    if (editor.directDragActive && (input.mouseReleased || (!input.mouseDown && !input.mouseClicked))) {
        editor.grabbedId.clear();
        editor.mode = lc::HudEditorState::Mode::None;
        editor.directDragActive = false;
        editor.layoutDirty = true;
    }
}

void DrawHudEditorOutlines(ImDrawList* fg,
                           const std::vector<HudEditorElement>& elements,
                           const lc::HudLayout& layout,
                           const std::string& grabbedId,
                           int winW, int winH) {
    const float editorScale = (std::max)(0.75f, ImGui::GetFontSize() / 16.0f);
    for (const auto& e : elements) {
        lc::HudElementLayout el = layout.Resolve(e.id);
        const float sw = e.w; // already scaled
        const float sh = e.h;
        ImVec2 tl = lc::HudElementPixelPos(el, sw, sh, winW, winH);
        ImVec2 br(tl.x + sw, tl.y + sh);
        const bool grabbed = (grabbedId == e.id);
        EditorOutline(fg, tl, br, IM_COL32(127, 158, 255, 255),
                      PrettyElementId(e.id.c_str()), grabbed, editorScale);
    }
}

static void DrawModuleListPanel(ImDrawList* fg,
                                const HudModuleListInput& input,
                                const Theme& theme,
                                ModuleList& moduleList,
                                HudModuleListResult* result) {
    ImVec2 blockSize = moduleList.Update(input.states, input.stateCount, input.layout.scale,
                                         input.showLogo, input.style, input.dt);
    if (blockSize.x > 0.0f && blockSize.y > 0.0f) {
        if (result) {
            result->updated = true;
            result->baseWidth = blockSize.x /
                (input.layout.scale > 0.001f ? input.layout.scale : 1.0f);
            result->baseHeight = blockSize.y /
                (input.layout.scale > 0.001f ? input.layout.scale : 1.0f);
        }
        ImVec2 tl = lc::HudElementPixelPos(
            input.layout, blockSize.x, blockSize.y, input.winW, input.winH);
        moduleList.Draw(fg, tl, theme, input.telemetry, input.effects, ImGui::GetTime());
    }
}

static void DrawGtbHintPanel(ImDrawList* fg, const HudGtbInput& input, const Theme& uiTheme) {
    std::string hint = input.hint ? input.hint : "";
    std::string preview = input.preview ? input.preview : "";
    if (hint.empty() || hint == "-") hint = "Waiting for hint...";
    if (preview == "-") preview.clear();

    std::vector<std::string> lines;
    if (!preview.empty()) {
        std::stringstream pss(preview);
        std::string line;
        while (std::getline(pss, line, ',')) {
            size_t b = line.find_first_not_of(' ');
            size_t e = line.find_last_not_of(' ');
            if (b == std::string::npos || e == std::string::npos) continue;
            std::string clean = line.substr(b, e - b + 1);
            lines.push_back(clean);
        }
        if (lines.empty()) lines.push_back(preview);
    }

    const float maxW = (float)input.winW - 20.0f;
    const float maxH = (float)input.winH - 20.0f;
    const float font = ImGui::GetFontSize();
    const float lineH = font + 4.0f;
    const float pad = 11.0f;
    const float headerH = font + (lines.empty() ? 18.0f : 24.0f);
    if (maxW < 2.0f * pad || maxH < headerH) return;
    const float colGap = 16.0f;
    const size_t maxRows = (size_t)((maxH - headerH) / lineH);
    const size_t cols = maxRows ? (std::min)((size_t)6, (lines.size() + maxRows - 1) / maxRows) : 0;
    const size_t rows = cols ? (std::min)(maxRows, (lines.size() + cols - 1) / cols) : 0;

    char count[24];
    snprintf(count, sizeof(count), "%d", (std::max)(0, input.count));
    const float countW = TextWidth(count, font);
    const float hintW = TextWidth(hint.c_str(), font) + countW + pad;
    float longest = 198.0f;
    for (size_t i = 0; i < (std::min)(lines.size(), rows * cols); ++i)
        longest = (std::max)(longest, TextWidth(lines[i].c_str(), font * 0.94f));
    const float listW = (longest + colGap) * (float)(cols ? cols : 1) - colGap;
    const float w = (std::min)(maxW, 2.0f * pad + (std::max)(hintW, listW));
    const float h = headerH + lineH * (float)rows;
    const float x1 = (float)input.winW - 10.0f;
    const float y1 = (float)input.winH - 10.0f;
    const float x0 = x1 - w;
    const float y0 = y1 - h;
    Panel(fg, uiTheme, ImVec2(x0, y0), ImVec2(x1, y1), 1.0f);
    TextRight(fg, ImVec2(x1 - pad, y0 + 9.0f), count, font, uiTheme.accent);
    fg->PushClipRect(ImVec2(x0 + pad, y0), ImVec2(x1 - pad * 2.0f - countW, y0 + headerH), true);
    Text(fg, ImVec2(x0 + pad, y0 + 9.0f), hint.c_str(), font, uiTheme.text);
    fg->PopClipRect();

    if (!cols) return;
    const float colW = (w - pad * 2.0f + colGap) / (float)cols - colGap;
    for (size_t col = 0; col < cols; ++col) {
        const float x = x0 + pad + (colW + colGap) * (float)col;
        float y = y0 + headerH - 6.0f;
        if (col) VerticalRule(fg, x - colGap * 0.5f, y, y1 - 8.0f, uiTheme.highlight);
        fg->PushClipRect(ImVec2(x, y), ImVec2(x + colW, y1), true);
        for (size_t i = col * rows; i < (col + 1) * rows && i < lines.size(); ++i) {
            Text(fg, ImVec2(x, y), lines[i].c_str(), font * 0.94f, uiTheme.textDim);
            y += lineH;
        }
        fg->PopClipRect();
    }
}

void DrawHudFrame(ImDrawList* fg,
                  const HudFrameInput& input,
                  ModuleList& moduleList,
                  HudModuleListResult* result) {
    if (result) *result = HudModuleListResult();
    if (input.moduleListGatesGtb && !input.renderModuleList) return;
    if (!input.theme) return;

    if (input.order == kGtbThenModuleList) {
        if (input.renderGtb) DrawGtbHintPanel(fg, input.gtb, *input.theme);
        if (input.renderModuleList) {
            DrawModuleListPanel(fg, input.moduleList, *input.theme,
                                moduleList, result);
        }
    } else {
        if (input.renderModuleList) {
            DrawModuleListPanel(fg, input.moduleList, *input.theme,
                                moduleList, result);
        }
        if (input.renderGtb) DrawGtbHintPanel(fg, input.gtb, *input.theme);
    }
}

void BuildSharedModuleEntries(const lc::SharedConfig& cfg,
                              const char* cpsTag,
                              const ModuleListBridgeFlags& flags,
                              std::vector<ModuleEntryState>& out) {
    static thread_local char rightCpsBuf[32];
    static thread_local char backtrackBuf[24];
    static thread_local char reachBuf[32];
    static thread_local char velocityBuf[32];
    static thread_local char jumpResetBuf[16];
    static thread_local char freecamBuf[16];
    static thread_local char baseFinderBuf[16];

    const char* rightCpsTag = nullptr;
    if (cfg.rightClick) {
        const std::string tag = CpsTag(cfg.rightMinCPS, cfg.rightMaxCPS);
        snprintf(rightCpsBuf, sizeof(rightCpsBuf), "%s", tag.c_str());
        rightCpsTag = rightCpsBuf;
    }

    if (cfg.backtrackEnabled) snprintf(backtrackBuf, sizeof(backtrackBuf), "%d ms", cfg.backtrackDelayMs);
    const char* reachTag = nullptr;
    if (cfg.reachEnabled) {
        float lo = cfg.reachMin;
        float hi = flags.reachMax > 0.0f ? flags.reachMax : cfg.reachMin;
        if (hi < lo) std::swap(lo, hi);
        if (hi - lo < 0.05f) {
            snprintf(reachBuf, sizeof(reachBuf), "%.1f", lo);
        } else {
            snprintf(reachBuf, sizeof(reachBuf), "%.1f-%.1f", lo, hi);
        }
        reachTag = reachBuf;
    }

    const char* velocityTag = nullptr;
    if (cfg.velocityEnabled) {
        snprintf(velocityBuf, sizeof(velocityBuf), "%d/%d",
                 cfg.velocityHorizontal, cfg.velocityVertical);
        velocityTag = velocityBuf;
    }

    const char* jumpResetTag = nullptr;
    if (cfg.jumpReset) {
        snprintf(jumpResetBuf, sizeof(jumpResetBuf), "%d%%", cfg.jumpResetChance);
        jumpResetTag = jumpResetBuf;
    }

    const char* freecamTag = nullptr;
    if (cfg.freecam) {
        snprintf(freecamBuf, sizeof(freecamBuf), "%.1fx", cfg.freecamSpeed);
        freecamTag = freecamBuf;
    }

    const char* baseFinderTag = nullptr;
    if (cfg.baseFinder && flags.baseFinderCount > 0) {
        snprintf(baseFinderBuf, sizeof(baseFinderBuf), "%d", flags.baseFinderCount);
        baseFinderTag = baseFinderBuf;
    }

    const char* killAuraTag = cfg.killAuraMode == killaura::TARGET_SINGLE ? "Single" : "Switch";
    const char* chestEspTag = cfg.chestEsp3d ? "3D" : "2D";
    const char* blockEspTag = cfg.blockEspBoxes ? (cfg.blockEsp3d ? "3D" : "2D") : nullptr;
    const char* playerEspTag = cfg.playerEsp3d ? "3D" : "2D";
    const char* fireballTag = cfg.fireballWarningBox ? (cfg.fireballWarning3d ? "3D" : "2D") : nullptr;

    out.clear();
    out.reserve(51);
    out.push_back({ cfg.armed,              "Autoclicker",      cpsTag });
    out.push_back({ cfg.clickInChests,      "Click in Chests",  nullptr });
    out.push_back({ flags.closestPlayer,    "Closest Player",   nullptr });
    out.push_back({ cfg.fightStatus,        "Fight Status",     nullptr });
    out.push_back({ cfg.rightClick,         "Rightclick",       rightCpsTag });
    out.push_back({ cfg.aimAssist,          "Aim Assist",       nullptr });
    if (flags.includeModernOnly)
        out.push_back({ flags.triggerbot,   "Triggerbot",       nullptr });
    out.push_back({ cfg.killAura,           "Kill Aura",        killAuraTag });
    out.push_back({ cfg.speedBridge,        "SpeedBridge",      nullptr });
    out.push_back({ cfg.autoRodEnabled,     "Auto Rod",         nullptr });
    if (flags.includeModernOnly)
        out.push_back({ flags.autoMace,     "AutoMace",         nullptr });
    out.push_back({ cfg.throwpotEnabled,    "Throwpot",         nullptr });
    out.push_back({ cfg.autoHealEnabled,    "AutoHeal",         nullptr });
    out.push_back({ cfg.autoToolEnabled,    "AutoTool",         nullptr });
    if (flags.includeModernOnly) {
        out.push_back({ flags.autoCrystal,  "AutoCrystal",      nullptr });
        out.push_back({ flags.anchorAura,   "Anchor Aura",      nullptr });
    }
    out.push_back({ cfg.blockInEnabled,     "Block In",         nullptr });
    out.push_back({ cfg.clutchEnabled,      "Clutch",           nullptr });
    out.push_back({ cfg.chestStealer,       "Chest Stealer",    nullptr });
    out.push_back({ cfg.refill,             "Refill",           nullptr });
    out.push_back({ cfg.chestEsp,           "Chest ESP",        chestEspTag });
    out.push_back({ cfg.blockEsp,           "Block ESP",        blockEspTag });
    out.push_back({ cfg.nametags,           "Nametags",         nullptr });
    out.push_back({ cfg.nickHiderEnabled,   "Nick Hider",       nullptr });
    out.push_back({ cfg.gtbHelper,          "GTB Helper",       nullptr });
    out.push_back({ cfg.pixelPartyAssist,   "Pixel Party",      nullptr });
    out.push_back({ flags.jitter,           "Jitter",           nullptr });
    out.push_back({ cfg.breakBlocks,        "Break Blocks",     nullptr });
    out.push_back({ cfg.backtrackEnabled,   "Backtrack",        cfg.backtrackEnabled ? backtrackBuf : nullptr });
    out.push_back({ cfg.reachEnabled,       "Reach",            reachTag });
    out.push_back({ cfg.velocityEnabled,    "Velocity",         velocityTag });
    if (flags.includeModernOnly)
        out.push_back({ flags.autoTotem,    "AutoTotem",        nullptr });
    out.push_back({ cfg.antiDebuffEnabled,  "AntiDebuff",       nullptr });
    out.push_back({ cfg.bedPlates,          "BedPlates",        nullptr });
    out.push_back({ cfg.fireballWarning,    "Fireball Warning", fireballTag });
    out.push_back({ cfg.fastPlace,          "Fast Place",       nullptr });
    out.push_back({ cfg.noHurtCam,          "No Hurt Cam",      nullptr });
    out.push_back({ cfg.sprint,             "Sprint",           nullptr });
    out.push_back({ cfg.tntTimer,           "TNT Timer",        nullptr });
    out.push_back({ cfg.hitParticles,       "Hit Particles",    nullptr });
    out.push_back({ cfg.jumpCircles,        "Jump Circles",     nullptr });
    out.push_back({ cfg.wTap,               "WTap",             nullptr });
    out.push_back({ cfg.jumpReset,          "Jump Reset",       jumpResetTag });
    out.push_back({ cfg.hitSelect,          "Hit Select",       nullptr });
    out.push_back({ cfg.trajectories,       "Trajectories",     nullptr });
    out.push_back({ cfg.murderMystery,      "Murder Mystery",   nullptr });
    out.push_back({ cfg.breakProgress,      "Break Progress",   nullptr });
    out.push_back({ cfg.radar,              "Radar",            nullptr });
    out.push_back({ cfg.playerEsp,          "Player ESP",       playerEspTag });
    out.push_back({ cfg.pointers,           "Pointers",         nullptr });
    out.push_back({ cfg.fullbright,         "Fullbright",       nullptr });
    out.push_back({ cfg.noJumpDelay,        "No Jump Delay",    nullptr });
    out.push_back({ cfg.freecam,            "Freecam",          freecamTag });
    out.push_back({ cfg.baseFinder,         "Base Finder",      baseFinderTag });
    out.push_back({ cfg.mascots,            "Mascots",          nullptr });
    out.push_back({ cfg.hitDelayFixEnabled, "Hit Delay Fix",    nullptr });
}

} // namespace ui
} // namespace aoko
