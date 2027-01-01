// Exercise the shared draw layer with a real ImGui font atlas, without a GPU or JVM.
#include <cassert>
#include <cmath>
#include "../src/main/cpp/overlay_ui.h"
#include "../src/main/cpp/modules/overlays/overlay_theme.h"
#include "../src/main/cpp/modules/overlays/overlay_projection.h"
#include "../src/main/cpp/modules/overlays/overlay_cards.h"
#include "../src/main/cpp/modules/overlays/overlay_effects.h"
#include "../src/main/cpp/modules/overlays/overlay_hud.h"
#include "../src/main/cpp/modules/overlays/overlay_mascots.h"
#include "../src/main/cpp/transport/config_parse.h"

using namespace aoko::ui;

// Inspect the opaque sprite vertices below the hem, excluding the translucent
// ground shadow. Each foot stays in its own six-pixel lane under the hips.
static void CheckFootwork(const ImDrawList& sprite, mascot_art::FrameId frame, float w, int px) {
    using namespace mascot_art;
    if (frame < WalkLeft || frame > RunFlightRight) return;
    const int center = (int)w / px / 2;
    int left = 0, right = 0;
    for (const auto& v : sprite.VtxBuffer) {
        if ((v.col >> IM_COL32_A_SHIFT) != 255 || v.pos.y < 56 * px) continue;
        const int x = (int)v.pos.x / px - center;
        const int y = (int)v.pos.y / px;
        if (x < 0) {
            assert(x >= -7 && x <= -1);
            left = (std::max)(left, y);
        } else {
            assert(x >= 1 && x <= 7);
            right = (std::max)(right, y);
        }
    }
    assert(left && right);
    const bool flight = frame == RunFlightLeft || frame == RunFlightRight;
    assert(((std::max)(left, right) < 65) == flight);
    if (frame == WalkPassLeft || frame == RunPassLeft) assert(left < right);
    if (frame == WalkPassRight || frame == RunPassRight) assert(right < left);
}

static void CheckSharedOverlayHelpers() {
    const OverlayTheme frost = ResolveOverlayTheme("Frost Night");
    assert(frost.accentPrimary == IM_COL32(127, 163, 255, 255));
    assert(frost.moduleBg == IM_COL32(13, 20, 36, 222));
    assert(frost.moduleGlassBorder == IM_COL32(127, 163, 255, 90));
    assert(frost.isGradient);
    const Theme ui = BuildOverlayUiTheme(frost);
    assert(ui.accent == frost.accentPrimary);
    assert(ui.accent2 == frost.accentSecondary);
    assert(ui.border == WithAlpha(frost.moduleGlassBorder, 82));

    OverlayTheme blend;
    blend.accentPrimary = IM_COL32(0, 0, 0, 255);
    blend.accentSecondary = IM_COL32(255, 255, 255, 255);
    blend.accentTertiary = blend.accentSecondary;
    blend.moduleBg = blend.moduleText = blend.moduleTextShadow = 0;
    blend.moduleTagText = blend.moduleOutlinedBg = blend.moduleGlassBorder = 0;
    blend.isGradient = true;
    blend.isTriColor = false;
    assert(OverlayThemeAccentForDistance(blend, 0.25f, true) == IM_COL32(63, 63, 63, 255));
    assert(OverlayThemeAccentForDistance(blend, 0.25f, false) == IM_COL32(64, 64, 64, 255));
    blend.isGradient = false;
    assert(OverlayThemeAccentForDistance(blend, 0.5f, true) == blend.accentPrimary);

    auto project = [](double x, double y, double z, float* sx, float* sy) {
        *sx = (float)x * 10.0f + 50.0f;
        *sy = (float)y * 10.0f + 50.0f;
        return z > -100.0;
    };
    BoxProjectionResult box = ProjectBox8(1.0, 2.0, 3.0, 0.5, 0.5, 0.5, project);
    assert(box.projectedCorners == 8);
    assert(box.minX == 55.0f && box.maxX == 65.0f);
    assert(box.minY == 65.0f && box.maxY == 75.0f);
    assert(ClampBoxProjection(box, 100, 100, 4));
    BoxProjectionResult partial = ProjectBox8(1.0, 2.0, -200.0, 0.5, 0.5, 0.5, project);
    assert(partial.projectedCorners == 0);
    assert(!ClampBoxProjection(partial, 100, 100, 4));
    BoxProjectionResult clipped = { 80.0f, 20.0f, 140.0f, 30.0f, 8 };
    assert(ClampBoxProjection(clipped, 100, 100, 4));
    assert(clipped.minX == 80.0f && clipped.maxX == 100.0f);
    BoxProjectionResult offscreen = { 120.0f, 20.0f, 140.0f, 30.0f, 8 };
    assert(!ClampBoxProjection(offscreen, 100, 100, 4));

    assert(ArrowFromYawDelta(0.0f) == '^');
    assert(ArrowFromYawDelta(32.0f) == '^');
    assert(ArrowFromYawDelta(80.0f) == '>');
    assert(ArrowFromYawDelta(-80.0f) == '<');
    assert(ArrowFromYawDelta(148.0f) == 'v');
    assert(ArrowFromYaw(0.0f, 0.0, 1.0) == '^');
    assert(ArrowFromYaw(0.0f, -1.0, 0.0) == '>');
    assert(ArrowFromScreenDelta(20.0f, 5.0f) == '>');
    assert(ArrowFromScreenDelta(-20.0f, 5.0f) == '<');
    assert(ArrowFromScreenDelta(2.0f, 20.0f) == 'v');
    assert(ArrowFromScreenDelta(2.0f, -20.0f) == '^');

    lc::HudLayout layout = lc::HudLayout::DefaultLayout();
    lc::HudEditorState editor;
    editor.active = true;
    std::vector<HudEditorElement> elems;
    HudEditorInput click;
    click.winW = 1280;
    click.winH = 720;
    click.moduleListBaseWidth = 220.0f;
    click.moduleListBaseHeight = 240.0f;
    click.mouse = ImVec2(1100.0f, 50.0f);
    click.mouseClicked = true;
    UpdateHudEditorState(click, editor, layout, elems);
    assert(editor.grabbedId == lc::ELEM_MODULELIST);
    assert(editor.mode == lc::HudEditorState::Mode::Move);
    HudEditorInput drag = click;
    drag.mouseClicked = false;
    drag.mouseDown = true;
    drag.mouse = ImVec2(600.0f, 300.0f);
    UpdateHudEditorState(drag, editor, layout, elems);
    assert(layout.Resolve(lc::ELEM_MODULELIST).x < 0.985f);
    drag.mouseDown = false;
    drag.mouseReleased = true;
    UpdateHudEditorState(drag, editor, layout, elems);
    assert(editor.grabbedId.empty());
    assert(editor.mode == lc::HudEditorState::Mode::None);
    assert(editor.layoutDirty);
}

static void CheckHeader(ImDrawList* dl, float scale) {
    Theme theme;
    Telemetry telemetry;
    const HeaderMetrics bounds = MeasureHeader(scale);
    const float left = 20.0f;
    const float top = 40.0f;
    assert(bounds.height == HeaderHeight(scale));
    for (int ping : {-1, 38, 999}) {
        telemetry.pingMs = ping;
        telemetry.fps = 9999;
        const int start = dl->VtxBuffer.Size;
        DrawHeader(dl, theme, left + bounds.width, top, bounds.width, scale, telemetry, 1.0f);
        assert(dl->VtxBuffer.Size > start);
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            // ImGui antialiases the outer edge by a pixel.
            const ImVec2 pos = dl->VtxBuffer[i].pos;
            assert(pos.x >= left - 1 && pos.x <= left + bounds.width + 1);
            assert(pos.y >= top - 1 && pos.y <= top + bounds.height + 1);
        }
    }
}

static void CheckModuleLists(ImDrawList* dl) {
    const Theme th = BuildOverlayUiTheme(ResolveOverlayTheme("Frost Night"));
    const ModuleEntryState rows[] = {
        {true, "Sprint", nullptr},
        {true, "Fireball Warning", "3D"},
        {true, "Autoclicker", "12-16"},
        {false, "Disabled entry with a very long name", nullptr}
    };
    assert(ClampModuleListStyle(-1) == 0 && ClampModuleListStyle(99) == 7);
    for (int style = 0; style <= 7; ++style) {
        ModuleList list;
        const float scale = style % 2 ? 1.5f : 0.65f;
        const auto settle = [&](size_t count, bool logo) {
            for (int i = 0; i < 10; ++i)
                list.Update(rows, count, scale, logo, style, 0.1f);
        };
        const ImVec2 origin(24, 32);
        const auto draw = [&]() {
            const int start = dl->VtxBuffer.Size;
            const int clips = dl->_ClipRectStack.Size;
            list.Draw(dl, origin, th, Telemetry(), false, 0.0);
            assert(dl->_ClipRectStack.Size == clips && dl->VtxBuffer.Size > start);
            for (int i = start; i < dl->VtxBuffer.Size; ++i) {
                const ImVec2 p = dl->VtxBuffer[i].pos;
                // ImGui's antialiased lines extend two pixels, plus subpixel rounding.
                const float fringe = 2.01f;
                assert(p.x >= origin.x - fringe && p.x <= origin.x + list.Width() + fringe);
                assert(p.y >= origin.y - fringe && p.y <= origin.y + list.Height() + fringe);
            }
        };
        settle(0, true);
        const float logoWidth = list.Width();
        assert(logoWidth > 0 && list.Height() == HeaderHeight(scale));
        draw();
        // A short entry must not inherit the full width of the watermark.
        settle(1, true);
        const int start = dl->VtxBuffer.Size;
        draw();
        bool foundBody = false;
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            const ImVec2 p = dl->VtxBuffer[i].pos;
            if (p.y <= origin.y + HeaderHeight(scale) + 2.0f) continue;
            assert(p.x > origin.x + logoWidth * 0.25f);
            foundBody = true;
        }
        assert(foundBody);
        settle(4, true);
        const float full = list.Height();
        assert(list.Width() >= logoWidth);
        draw();
        list.Update(rows, 4, scale, false, style, 0.016f);
        const float fading = list.Height();
        assert(fading < full);
        const int clips = dl->_ClipRectStack.Size;
        list.Draw(dl, origin, th, Telemetry(), false, 0.0);
        assert(dl->_ClipRectStack.Size == clips);
        settle(3, false);
        assert(list.Height() < fading);
        assert(full - list.Height() >= HeaderHeight(scale) - 0.01f);
        draw();
        settle(0, false);
        assert(list.Width() == 0 && list.Height() == 0);
    }
}

// Compare settled draws without advancing entry/exit transitions. Exercise the
// watermark on its own and the list with the watermark hidden.
static void CheckModuleListEffects() {
    const Theme th = BuildOverlayUiTheme(ResolveOverlayTheme("Frost Night"));
    const ModuleEntryState row = {true, "Autoclicker", "12-16"};
    for (int style = 0; style <= 7; ++style) {
        ImGui::NewFrame();
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        for (bool logo : {true, false}) {
            ModuleList list;
            for (int i = 0; i < 10; ++i)
                list.Update(&row, logo ? 0 : 1, 1.0f, logo, style, 0.1f);
            const auto draw = [&](bool effects, double seconds) {
                const int start = dl->VtxBuffer.Size;
                list.Draw(dl, ImVec2(20, 20), th, Telemetry(), effects, seconds);
                assert(dl->VtxBuffer.Size > start);
                return std::vector<ImDrawVert>(dl->VtxBuffer.Data + start, dl->VtxBuffer.end());
            };
            const auto same = [](const std::vector<ImDrawVert>& a, const std::vector<ImDrawVert>& b) {
                if (a.size() != b.size()) return false;
                for (size_t i = 0; i < a.size(); ++i)
                    if (a[i].col != b[i].col || a[i].pos.x != b[i].pos.x || a[i].pos.y != b[i].pos.y)
                        return false;
                return true;
            };
            const auto still = draw(false, 0.0);
            assert(!same(draw(true, 0.0), draw(true, 2.4)));
            assert(same(still, draw(false, 2.4)));
        }
        ImGui::EndFrame();
    }
}

static void CheckLabels(ImDrawList* dl, float scale) {
    Theme theme;
    const ImVec2 anchor(500, 300);
    for (int flags = 0; flags < 8; ++flags) {
        const int start = dl->VtxBuffer.Size;
        DrawNametag(dl, theme, anchor, scale, "Mira", flags & 1 ? 12 : -1,
                    (flags & 2) != 0, 7, flags & 4 ? "A longer item name" : nullptr);
        assert(dl->VtxBuffer.Size > start);
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            const ImVec2 pos = dl->VtxBuffer[i].pos;
            assert(std::isfinite(pos.x) && pos.y <= anchor.y + 1);
        }
    }

    // Opacity fades the backdrop only; text and icons keep full alpha at 0%.
    const int fullStart = dl->VtxBuffer.Size;
    DrawNametag(dl, theme, anchor, scale, "Mira", 12, true, 7, "Apple", 100);
    const int fullEnd = dl->VtxBuffer.Size;
    DrawNametag(dl, theme, anchor, scale, "Mira", 12, true, 7, "Apple", 50);
    const int halfEnd = dl->VtxBuffer.Size;
    DrawNametag(dl, theme, anchor, scale, "Mira", 12, true, 7, "Apple", 0);
    const int zeroEnd = dl->VtxBuffer.Size;
    bool fullBackdrop = false;
    for (int i = fullStart; i < fullEnd; ++i) {
        if (AlphaOf(dl->VtxBuffer[i].col) == 226) fullBackdrop = true;
    }
    assert(fullBackdrop);
    bool halfBackdrop = false;
    for (int i = fullEnd; i < halfEnd; ++i) {
        const int alpha = AlphaOf(dl->VtxBuffer[i].col);
        if (alpha == 113) halfBackdrop = true;
    }
    assert(halfBackdrop);
    const int zeroCount = zeroEnd - halfEnd;
    const int fullCount = fullEnd - fullStart;
    assert(zeroCount > 0);
    assert(zeroCount < fullCount);
    // At 0% the backdrop vertices disappear; every text/icon vertex that
    // remains is byte-for-byte identical to its opaque counterpart at 100%.
    for (int i = 0; i < zeroCount; ++i) {
        assert(dl->VtxBuffer[halfEnd + i].col ==
               dl->VtxBuffer[fullStart + (fullCount - zeroCount) + i].col);
    }
}

static void CheckHealthBar(ImDrawList* dl, const Theme& theme, float scale) {
    const ImVec2 a(120.0f, 80.0f);
    const ImVec2 b(360.0f, 80.0f + 5.0f * scale);
    for (float pct : {0.0f, 0.17f, 0.5f, 1.0f}) {
        const int start = dl->VtxBuffer.Size;
        DrawHealthBar(dl, theme, a, b, pct);
        assert(dl->VtxBuffer.Size > start);
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            // ImGui antialiases the rounded track about a pixel past the
            // nominal rect; keep a small fringe allowance for float rounding.
            const ImVec2 pos = dl->VtxBuffer[i].pos;
            assert(pos.x >= a.x - 2.0f && pos.x <= b.x + 2.0f);
            assert(pos.y >= a.y - 2.0f && pos.y <= b.y + 2.0f);
        }
    }
}

static void CheckClosestPlayer(ImDrawList* dl, float scale) {
    const Theme th = BuildOverlayUiTheme(ResolveOverlayTheme("Frost Night"));
    lc::HudLayout layout = lc::HudLayout::DefaultLayout();
    auto& anchor = layout.elements[lc::ELEM_CLOSESTPLAYER];
    anchor.x = anchor.y = 1.0f;
    anchor.scale = scale;
    ClosestPlayerHudInput input;
    input.name = "LongPlayerName16";
    input.portrait = true;
    input.id = 42;
    input.dirArrow = '<';
    input.distance = 96;
    input.health = 4;
    input.armor = 20;
    input.heldText = "Enchanted diamond sword (10.5 dmg)";

    // At the bottom-right anchor the entire panel must move inwards as rows grow.
    auto draw = [&](bool expectHp) {
        const int start = dl->VtxBuffer.Size;
        DrawClosestPlayerHud(dl, th, layout, 1280, 720, input, 0.0f);
        float top = 720.0f;
        bool fill = false;
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            const ImDrawVert& v = dl->VtxBuffer[i];
            assert(v.pos.x >= 0 && v.pos.x <= 1281 && v.pos.y >= 0 && v.pos.y <= 721);
            top = (std::min)(top, v.pos.y);
            if (v.col == th.accent) fill = true;
        }
        assert(top < 720.0f && fill == expectHp);
        return top;
    };
    const float full = draw(true);
    input.healthKnown = false;
    const float details = draw(false);
    assert(details > full);
    input.healthKnown = true;
    input.health = std::numeric_limits<float>::quiet_NaN();
    assert(draw(false) == details);
    input.health = 20;
    input.showHealth = false;
    input.showArmor = false;
    input.showHeldItem = false;
    assert(draw(false) > details);
}

static void CheckHintAndNotification(ImDrawList* dl) {
    const Theme th = BuildOverlayUiTheme(ResolveOverlayTheme("Frost Night"));
    HudFrameInput frame;
    frame.theme = &th;
    frame.renderGtb = true;
    frame.gtb.winW = 420;
    frame.gtb.winH = 136;
    frame.gtb.hint = "s _ _ _ _ _ _ _";
    frame.gtb.preview = "Snowball, Sandwich, Sailboat, Spring, Scooter, Skyscraper";
    frame.gtb.count = 6;
    ModuleList modules;
    const int start = dl->VtxBuffer.Size;
    const int clips = dl->_ClipRectStack.Size;
    DrawHudFrame(dl, frame, modules, nullptr);
    assert(dl->VtxBuffer.Size > start && dl->_ClipRectStack.Size == clips);
    for (int i = start; i < dl->VtxBuffer.Size; ++i) {
        const ImVec2 p = dl->VtxBuffer[i].pos;
        assert(p.x >= 0 && p.x <= frame.gtb.winW && p.y >= 0 && p.y <= frame.gtb.winH);
    }

    NotificationToast toast;
    toast.title = "Radar";
    toast.message = "A longer message that wraps onto a second line";
    toast.ageSec = 1.0f;
    const int before = dl->VtxBuffer.Size;
    DrawNotifications(dl, th, 420, 136, {toast});
    const int after = dl->VtxBuffer.Size;
    assert(after > before && dl->_ClipRectStack.Size == clips);
    toast.ageSec = toast.durationSec;
    DrawNotifications(dl, th, 420, 136, {toast});
    assert(dl->VtxBuffer.Size == after);
}

static void CheckVisualEffects(ImDrawList* dl) {
    HealthMotion bar;
    bar.update(1, 1, 1.0f);
    bar.update(1, 0.4f, 1.05f);
    assert(bar.fill > 0.4f && bar.fill < bar.trail && bar.trail < 1);
    bar.update(2, 0.25f, 1.06f);
    assert(bar.fill == 0.25f && bar.trail == bar.fill);
    bar.update(2, 1, 2.0f);
    assert(bar.fill == 1 && bar.trail == 1);

    EffectFrame frame;
    AttackTracker tracker;
    AttackSample sample;
    sample.swingTick = 0;
    sample.attackTick = 42;
    sample.crosshair.id = 10;
    sample.crosshair.hurt = 0;
    tracker.update(sample, 100, true, frame);
    sample.swingTick = 1;
    tracker.update(sample, 150, true, frame);
    assert(!tracker.selected(150) && !frame.hitIndex);
    sample.crosshair.id = 11;
    sample.crosshair.hurt = 10;
    tracker.update(sample, 200, true, frame);
    assert(!frame.hitIndex);
    sample.attackTick++;
    sample.attacked.id = 10;
    sample.attacked.hurt = 0;
    tracker.update(sample, 250, true, frame);
    assert(tracker.selected(250) == 10 && !frame.hitIndex);
    sample.attacked.hurt = 10;
    tracker.update(sample, 300, true, frame);
    tracker.update(sample, 350, true, frame);
    assert(frame.hitIndex == 1 && frame.hits[0].born == 300);
    assert(tracker.selected(3299) == 10 && !tracker.selected(3300));
    sample.attackTick++;
    tracker.update(sample, 4000, true, frame);
    assert(!tracker.selected(4000) && frame.hitIndex == 1);

    JumpTracker jump;
    jump.sample(0, 0, 0, true, false, 150, frame);
    jump.sample(0, -0.1, 0, false, false, 200, frame);
    assert(frame.jumpIndex == 0);
    jump.sample(1, 0, 1, true, false, 250, frame);
    jump.sample(1, 0.4, 1, false, true, 300, frame);
    jump.sample(1, 0.7, 1, false, true, 350, frame);
    assert(frame.jumpIndex == 1 && frame.jumps[0].y == 0);
    auto project = [](double x, double y, double z, float* sx, float* sy) {
        *sx = (float)(400 + x * 50);
        *sy = (float)(200 - y * 50 + z * 20);
        return true;
    };
    const Theme th;
    int start = dl->VtxBuffer.Size;
    DrawWorldEffects(dl, th, frame, 1200, 14, 0, 2, project);
    assert(dl->VtxBuffer.Size == start);
    for (int shape = 0; shape < 3; ++shape) {
        DrawWorldEffects(dl, th, frame, 450, 14, shape, 0, project);
        assert(dl->VtxBuffer.Size > start);
        start = dl->VtxBuffer.Size;
    }
    DrawWorldEffects(dl, th, frame, 450, 0, 0, 2, project);
    assert(dl->VtxBuffer.Size > start);
    const std::vector<WorldPoint> points = {{0, 1, 0}, {1, 0.2, 0}, {1.1, -0.1, 0}};
    DrawTrajectory(dl, th, points, true, points.back(), project, 0.65f, 0.4f);
    DrawFuse(dl, th, ImVec2(200, 200), 0.5f, true);
    for (int i = start; i < dl->VtxBuffer.Size; ++i)
        assert(FiniteProjection(dl->VtxBuffer[i].pos));
}

int main() {
    assert(ResolveThemePalette("frost night").accentPrimary.b == 255);
    assert(&ResolveThemePalette("frost") != &ResolveThemePalette("snowy sky"));
    assert(ResolveThemePalette("sundown").accentPrimary.g == 192);
    assert(&ResolveThemePalette("unknown") == &ResolveThemePalette("slate"));
    assert(ResolveThemePalette("frost night").moduleBg.b == 36);
    assert(ResolveThemePalette("slate").moduleTagText.r == 122);
    CheckSharedOverlayHelpers();
    {
        const ThemePalette& frost = ResolveThemePalette("frost night");
        const ThemePalette& slate = ResolveThemePalette("slate");
        Theme blue;
        blue.accent = IM_COL32(frost.accentPrimary.r, frost.accentPrimary.g, frost.accentPrimary.b, 255);
        Theme coral;
        coral.accent = IM_COL32(slate.accentPrimary.r, slate.accentPrimary.g, slate.accentPrimary.b, 255);
        assert(IsBlueFamilyAccent(blue.accent));
        assert(!IsBlueFamilyAccent(coral.accent));
        assert(HealthBarFillColor(blue, 0.8f) == blue.accent);
        assert(HealthBarFillColor(coral, 0.8f) == HealthColor(0.8f));
    }

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    CheckModuleListEffects();
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    CheckModuleLists(dl);
    CheckVisualEffects(dl);
    CheckHintAndNotification(dl);
    assert(ClosestPlayerHealthFraction(20.0f) == 1.0f);
    assert(ClosestPlayerHealthFraction(30.0f) == 0.75f);
    const PixelPartyCardMetrics noStatus = MeasurePixelPartyCard(1.0f, "Green", nullptr);
    const PixelPartyCardMetrics withStatus = MeasurePixelPartyCard(1.0f, "Green", "Hold terracotta");
    assert(noStatus.width >= 216.0f);
    assert(withStatus.height > noStatus.height);
    const PixelPartyCardMetrics duplicate = MeasurePixelPartyCard(1.0f, "No match", "No match");
    assert(duplicate.height == noStatus.height);
    const PixelPartyCardMetrics scaled = MeasurePixelPartyCard(1.5f, "Green", nullptr);
    assert(scaled.width > noStatus.width && scaled.height > noStatus.height);
    for (float scale : {0.5f, 0.65f, 1.0f, 1.5f, 2.0f}) {
        CheckClosestPlayer(dl, scale);
        CheckHeader(dl, scale);
        CheckLabels(dl, scale);
        CheckHealthBar(dl, Theme(), scale);
    }
    const int before = dl->VtxBuffer.Size;
    DrawBlockFrame(dl, ImVec2(20, 20), ImVec2(20, 30), IM_COL32_WHITE, 1.5f);
    assert(dl->VtxBuffer.Size == before);
    DrawBlockFrame(dl, ImVec2(20, 20), ImVec2(25, 30), IM_COL32_WHITE, 1.5f);
    const int small = dl->VtxBuffer.Size - before;
    assert(small > 0);
    DrawBlockFrame(dl, ImVec2(20, 20), ImVec2(60, 60), IM_COL32_WHITE, 1.5f);
    assert(dl->VtxBuffer.Size - before > 2 * small);
    // Unknown health also omits the heart and value from Nametags.
    {
        Theme th;
        const int tagHpStart = dl->VtxBuffer.Size;
        DrawNametag(dl, th, ImVec2(200, 200), 1.0f, "Target", 20, true, 1.0f, nullptr);
        const int tagHpVerts = dl->VtxBuffer.Size - tagHpStart;
        const int tagNoHpStart = dl->VtxBuffer.Size;
        DrawNametag(dl, th, ImVec2(200, 200), 1.0f, "Target", 20, false, 1.0f, nullptr);
        const int tagNoHpVerts = dl->VtxBuffer.Size - tagNoHpStart;
        assert(tagHpVerts > tagNoHpVerts);
    }
    // Check both silhouettes and every eyelid variant at a normal HUD scale.
    for (auto who : {kMascotAoko, kMascotAlice}) {
        float w, h;
        int px;
        MeasureMascot(2, 1, w, h, px, who);
        for (int fi = 0; fi < mascot_art::FrameCount; ++fi) {
            for (int eyes = 0; eyes < mascot_art::EyeCount; ++eyes) {
                MascotPose pose;
                pose.frame = (mascot_art::FrameId)fi;
                pose.eyes = (mascot_art::Eyes)eyes;
                ImDrawList sprite(ImGui::GetDrawListSharedData());
                sprite._ResetForNewFrame();
                DrawMascot(&sprite, who, pose, ImVec2(0, 0), px, false, false, IM_COL32_WHITE);
                assert(sprite.VtxBuffer.Size > 100);
                CheckFootwork(sprite, pose.frame, w, px);
                for (const auto& v : sprite.VtxBuffer) {
                    assert(v.pos.x >= 0 && v.pos.x <= w);
                    assert(v.pos.y >= 0 && v.pos.y <= h);
                }
            }
        }
    }
    ImGui::Render();
    ImGui::DestroyContext();

    // Mascot animator and direct drag tests.
    {
        float mw = 0.0f, mh = 0.0f;
        int mpx = 0;
        MeasureMascot(3, 1.0f, mw, mh, mpx, kMascotAlice);
        assert(mpx == 3 && mw == 105.0f && mh == 198.0f);
        MeasureMascot(9, 2.0f, mw, mh, mpx, kMascotAlice);
        assert(mpx == 10 && mw == 350.0f && mh == 660.0f);
        MeasureMascot(2, 1.0f, mw, mh, mpx);
        assert(mpx == 2 && mw == 80.0f && mh == 132.0f);

        MascotAnimator aoko(kMascotAoko);
        MascotGameplayInput in;
        in.timeSec = 1.0;
        in.dt = 0.05f;
        in.hasPos = true;
        in.hasHealth = true;
        in.health = 20.0f;
        in.hasOnGround = true;
        in.onGround = true;
        assert(aoko.Update(in, false).state == kMascotIdle);

        in.timeSec = 1.1;
        in.posX = 0.25;
        assert(aoko.Update(in, false).state == kMascotWalk);

        in.timeSec = 1.2;
        in.posX = 1.2;
        assert(aoko.Update(in, false).state == kMascotSprint);

        in.timeSec = 1.3;
        in.onGround = false;
        in.hasFallDistance = true;
        in.fallDistance = 3.0f;
        assert(aoko.Update(in, false).state == kMascotFall);

        in.timeSec = 1.4;
        in.fallDistance = 0.0f;
        in.onGround = true;
        in.attacking = true;
        assert(aoko.Update(in, false).state == kMascotAttack);

        in.attacking = false;
        in.health = 15.0f;
        in.timeSec = 1.5;
        assert(aoko.Update(in, false).state == kMascotHurt);
        assert(aoko.Update(in, true).state == kMascotDrag);

        MascotAnimator alice(kMascotAlice);
        MascotGameplayInput chatIn;
        chatIn.timeSec = 2.0;
        chatIn.dt = 0.05f;
        chatIn.guiOpen = true;
        assert(alice.Update(chatIn, false).state == kMascotChat);

        // A tap always winds up before impact, even on a different global clock.
        for (double start : {1.0, 2.19, 90000.0}) {
            MascotAnimator m(kMascotAoko);
            MascotGameplayInput action;
            action.timeSec = start;
            action.dt = 0.1f;
            action.attacking = true;
            assert(m.Update(action, false).frame == mascot_art::Windup);
            action.attacking = false;
            assert(m.Update(action, false).frame == mascot_art::Strike);
            assert(m.Update(action, false).frame == mascot_art::Recover);
            action.onGround = false;
            action.hasOnGround = true;
            action.dt = 0.14f;
            assert(m.Update(action, false).frame == mascot_art::Jump);
            assert(m.Update(action, false).frame == mascot_art::Apex);
            action.onGround = true;
            assert(m.Update(action, false).frame == mascot_art::Land);
            assert(m.Update(action, false).state == kMascotIdle);
        }

        // A blink cannot interrupt either stride or skip the flight phase.
        for (auto who : {kMascotAoko, kMascotAlice}) {
            for (bool run : {false, true}) {
                MascotAnimator m(who);
                MascotGameplayInput movement;
                movement.dt = 0.016f;
                movement.hasPos = true;
                const auto first = run ? mascot_art::RunLeft : mascot_art::WalkLeft;
                bool poses[mascot_art::StrideFrames] = {};
                bool lids[mascot_art::EyeCount] = {};
                for (int j = 0; j < 300; ++j) {
                    movement.timeSec += movement.dt;
                    movement.posX += movement.dt * (run ? 6.0 : 3.0);
                    const auto pose = m.Update(movement, false);
                    if (j < 15) continue;
                    assert(pose.state == (run ? kMascotSprint : kMascotWalk));
                    assert(pose.frame >= first && pose.frame < first + mascot_art::StrideFrames);
                    poses[pose.frame - first] = true;
                    lids[pose.eyes] = true;
                }
                for (bool seen : poses) assert(seen);
                for (bool seen : lids) assert(seen);
                movement.sneaking = true;
                assert(m.Update(movement, false).state == kMascotCrouch);
                m.Reset();
                assert(m.Update(MascotGameplayInput(), false).state == kMascotIdle);
            }
        }

        // Direct drag without Edit HUD enabled.
        lc::HudLayout dLayout = lc::HudLayout::DefaultLayout();
        lc::HudEditorState dEditor;
        DirectDragVisibility vis;
        vis.mascotAoko = true;
        vis.mascotAlice = true;
        vis.radar = true;
        vis.mascotSize = 3;
        std::vector<HudEditorElement> dElems;
        CollectDirectDragElements(vis, dLayout, 1280, 720, dElems);
        assert(dElems.size() == 3);
        const ImVec2 aokoCenter(dElems[1].tl.x + 10.0f, dElems[1].tl.y + 10.0f);
        assert(HitTestMovableHudElement(dElems, dLayout, aokoCenter));
        assert(!HitTestMovableHudElement(dElems, dLayout, ImVec2(900.0f, 500.0f)));

        HudEditorInput dClick;
        dClick.winW = 1280;
        dClick.winH = 720;
        dClick.mouse = aokoCenter;
        dClick.mouseClicked = true;
        dClick.mouseDown = true;
        UpdateDirectHudDrag(dClick, true, dElems, dEditor, dLayout);
        assert(dEditor.directDragActive);
        assert(dEditor.grabbedId == lc::ELEM_MASCOT_AOKO);

        HudEditorInput dMove = dClick;
        dMove.mouseClicked = false;
        dMove.mouse = ImVec2(400.0f, 200.0f);
        UpdateDirectHudDrag(dMove, true, dElems, dEditor, dLayout);
        assert(dLayout.Resolve(lc::ELEM_MASCOT_AOKO).x > 0.2f);

        HudEditorInput dRelease = dMove;
        dRelease.mouseDown = false;
        dRelease.mouseReleased = true;
        UpdateDirectHudDrag(dRelease, true, dElems, dEditor, dLayout);
        assert(!dEditor.directDragActive);
        assert(dEditor.grabbedId.empty());
        assert(dEditor.layoutDirty);

        // A free drag updates both axes through either interaction path.
        dClick.mascotSize = vis.mascotSize;
        for (bool edit : {false, true}) {
            dEditor = lc::HudEditorState();
            dEditor.active = edit;
            CollectDirectDragElements(vis, dLayout, 1280, 720, dElems);
            auto box = dElems[1];
            assert(box.w == 120 && box.h == 198);
            dClick.mouse = ImVec2(box.tl.x + 12, box.tl.y + 12);
            dClick.mouseClicked = true;
            if (edit) UpdateHudEditorState(dClick, dEditor, dLayout, dElems);
            else UpdateDirectHudDrag(dClick, true, dElems, dEditor, dLayout);
            assert(dEditor.grabbedId == lc::ELEM_MASCOT_AOKO);
            dClick.mouseClicked = false;
            dClick.mouse = ImVec2(box.tl.x + 64, box.tl.y + 44);
            if (edit) UpdateHudEditorState(dClick, dEditor, dLayout, dElems);
            else UpdateDirectHudDrag(dClick, true, dElems, dEditor, dLayout);
            auto moved = dLayout.Resolve(lc::ELEM_MASCOT_AOKO);
            assert(moved.x * 1280 > box.tl.x + 50 && std::fabs(moved.y * 720 - box.tl.y - 32) < 0.01f);
        }

        // Regression: breakingBlock clears active attack timer so mining does not flash attack.
        {
            MascotAnimator m(kMascotAoko);
            MascotGameplayInput mi;
            mi.timeSec = 5.0;
            mi.dt = 0.05f;
            mi.attacking = true;
            assert(m.Update(mi, false).state == kMascotAttack);
            mi.timeSec = 5.05;
            mi.attacking = false;
            mi.breakingBlock = true;
            assert(m.Update(mi, false).state == kMascotMine);
            mi.timeSec = 5.1;
            mi.breakingBlock = false;
            assert(m.Update(mi, false).state != kMascotAttack);

            // Regression: backwards clock resets velocity tracking instead of freezing it.
            mi.hasPos = true;
            mi.posX = 1.0;
            mi.timeSec = 10.0;
            m.Update(mi, false);
            mi.timeSec = 1.0; // clock moved backwards
            m.Update(mi, false);
            mi.timeSec = 1.1;
            mi.posX = 2.0;
            assert(m.Update(mi, false).state == kMascotSprint);
        }

        // Regression: UpdateHudEditorState releases on !mouseDown and clears directDragActive.
        {
            lc::HudLayout l = lc::HudLayout::DefaultLayout();
            lc::HudEditorState e;
            e.active = true;
            e.directDragActive = true;
            std::vector<HudEditorElement> boxes;
            HudEditorInput hi;
            hi.winW = 1280;
            hi.winH = 720;
            hi.moduleListBaseWidth = 220.0f;
            hi.moduleListBaseHeight = 240.0f;
            hi.mouse = ImVec2(1100.0f, 50.0f);
            hi.mouseClicked = true;
            hi.mouseDown = true;
            UpdateHudEditorState(hi, e, l, boxes);
            assert(!e.grabbedId.empty());
            hi.mouseClicked = false;
            hi.mouseDown = false;
            hi.mouseReleased = false;
            UpdateHudEditorState(hi, e, l, boxes);
            assert(e.grabbedId.empty());
            assert(!e.directDragActive);
            assert(e.layoutDirty);
        }

        // Regression: ReconcileHudLayoutConfig clears directDragActive when Edit HUD turns on
        // and protects against stale in-flight layout echo snap-back.
        {
            lc::HudLayout l = lc::HudLayout::DefaultLayout();
            lc::HudEditorState e;
            e.directDragActive = true;
            e.grabbedId = lc::ELEM_MASCOT_AOKO;
            e.mode = lc::HudEditorState::Mode::Move;
            lc::transport::ReconcileHudLayoutConfig("{\"type\":\"config\",\"hudLayout\":{}}", true, e, l);
            assert(!e.directDragActive);
            assert(e.active);

            lc::HudLayout moved = l;
            moved.elements[lc::ELEM_MASCOT_AOKO].x = 0.55f;
            l = moved;
            e.grabbedId.clear();
            e.layoutDirty = false;
            e.layoutEchoPending = true;
            e.layoutEchoDeadlineMs = lc::HudSteadyNowMs() + 5000;
            const std::string staleLine = "{\"type\":\"config\",\"hudLayout\":" +
                lc::SerializeHudLayout(lc::HudLayout::DefaultLayout()) + "}";
            lc::transport::ReconcileHudLayoutConfig(staleLine, false, e, l);
            assert(std::fabs(l.Resolve(lc::ELEM_MASCOT_AOKO).x - 0.55f) < 1e-4f);
            assert(e.layoutEchoPending);

            const std::string echoedLine = "{\"type\":\"config\",\"hudLayout\":" +
                lc::SerializeHudLayout(moved) + "}";
            lc::transport::ReconcileHudLayoutConfig(echoedLine, false, e, l);
            assert(!e.layoutEchoPending);
        }
    }
}
