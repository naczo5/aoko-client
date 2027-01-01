#include "overlay_cards.h"

#include <cmath>
#include <cstdio>

namespace aoko {
namespace ui {

char ArrowFromScreenDelta(float dxScreen, float dyScreen) {
    if (std::fabs(dxScreen) > std::fabs(dyScreen))
        return (dxScreen >= 0.0f) ? '>' : '<';
    return (dyScreen >= 0.0f) ? 'v' : '^';
}

char ArrowFromYawDelta(float delta) {
    while (delta > 180.0f) delta -= 360.0f;
    while (delta < -180.0f) delta += 360.0f;
    const float ad = std::fabs(delta);
    if (ad <= 32.0f) return '^';
    if (ad >= 148.0f) return 'v';
    return (delta < 0.0f) ? '<' : '>';
}

char ArrowFromYaw(float localYawDeg, double toX, double toZ) {
    const double radToDeg = 57.29577951308232;
    const float targetYaw = (float)(std::atan2(-toX, toZ) * radToDeg);
    return ArrowFromYawDelta(targetYaw - localYawDeg);
}

// Both directional cards collapse to a single row when there is no detail.
struct CardMetrics {
    float font, title, small, padX, padY, gap;

    explicit CardMetrics(float s)
        : font(ImGui::GetFontSize() * s), title(font * 1.14f), small(font * 0.92f),
          padX(12.0f * s), padY(9.0f * s), gap(4.0f * s) {}

    float height(bool detail) const {
        return padY * 2.0f + title + (detail ? small + gap : 0.0f);
    }
};

// A notched pointer stays legible at small sizes without a badge around it.
static void DrawDistance(ImDrawList* dl, const Theme& th, float right, float mid,
                         char dir, const char* distance, float size, ImU32 color) {
    const float r = size * 0.43f;
    const float x = right - TextWidth(distance, size);
    const ImVec2 center(x - r * 1.8f, mid);
    const float dx = dir == '>' ? 1.0f : dir == '<' ? -1.0f : 0.0f;
    const float dy = dir == 'v' ? 1.0f : dir == '^' ? -1.0f : 0.0f;
    auto point = [&](float forward, float side) {
        return ImVec2(center.x + r * (forward * dx - side * dy),
                      center.y + r * (forward * dy + side * dx));
    };
    const ImVec2 tip = point(1.0f, 0), notch = point(-0.3f, 0);
    dl->AddTriangleFilled(tip, point(-0.8f, 0.82f), notch, color);
    dl->AddTriangleFilled(tip, notch, point(-0.8f, -0.82f), Mix(color, th.text, 0.36f));
    Text(dl, ImVec2(x, mid - size * 0.5f), distance, size, th.text);
}

// Local pixel portraits stay stable across nickname changes and both render backends.
static void DrawPortrait(ImDrawList* dl, const Theme& th, ImVec2 p, float size, uint64_t id) {
    const ImU32 skin = Mix(Col(255, 215, 177), Col(136, 81, 64), (id & 7) / 8.0f);
    const ImU32 hair = Mix(Col(42, 33, 48), (id & 8) ? th.accent : Col(238, 175, 101),
                           0.12f + ((id >> 4) & 7) * 0.09f);
    const ImU32 shade = Mix(skin, hair, 0.34f);
    const ImU32 eye = Mix(th.accent2, Col(15, 20, 42), 0.58f);
    auto point = [&](int x, int y) {
        return ImVec2(std::round(p.x + size * x / 8), std::round(p.y + size * y / 8));
    };
    auto rect = [&](int x, int y, int w, int h, ImU32 color) {
        dl->AddRectFilled(point(x, y), point(x + w, y + h), color);
    };
    dl->AddRectFilled(point(0, 0), point(8, 8), hair, size * 0.13f);
    rect(1, 2, 6, 6, skin);
    rect(0, 4, 1, 3, shade);
    rect(7, 4, 1, 3, shade);
    rect(1, 7, 6, 1, shade);
    for (int i = 1; i < 7; ++i) {
        if (id & (1ull << (8 + i))) rect(i, 2, 1, 1, hair);
    }
    rect(1, 4, 2, 1, th.text);
    rect(5, 4, 2, 1, th.text);
    rect(2, 4, 1, 1, eye);
    rect(5, 4, 1, 1, eye);
    rect(3, 6, 2, 1, Mix(shade, hair, 0.3f));
    if (id & 128) rect(0, 1, 8, 1, Mix(th.accent, th.text, 0.3f));
}

void DrawClosestPlayerHud(ImDrawList* fg,
                          const Theme& uiTheme,
                          const lc::HudLayout& hudLayout,
                          int winW, int winH,
                          const ClosestPlayerHudInput& input,
                          float time) {
    if (!fg || !input.name) return;
    const bool showHp = input.showHealth && input.healthKnown && std::isfinite(input.health);
    const bool showArmor = input.showArmor && input.armor > 0;
    const bool showItem = input.showHeldItem && input.heldText && *input.heldText;
    const bool hasDetails = showHp || showArmor || showItem;
    const lc::HudElementLayout layout = hudLayout.Resolve(lc::ELEM_CLOSESTPLAYER);
    const float s = layout.scale;
    const CardMetrics m(s);
    const float small = m.small;
    const float icon = small * 0.74f;
    const float valueOffset = icon + 4.0f * s;
    const float gap = 11.0f * s;
    char hp[24], armor[16], distance[24];
    if (showHp) snprintf(hp, sizeof(hp), "%.0f", input.health);
    if (showArmor) snprintf(armor, sizeof(armor), "%d", input.armor);
    snprintf(distance, sizeof(distance), "%.0fm", input.distance);

    const float distanceW = small * 1.3f + TextWidth(distance, small);
    const float titleW = TextWidth(input.name, m.title) + gap + distanceW;
    const float hpW = showHp ? valueOffset + TextWidth(hp, small) : 0.0f;
    const float armorW = showArmor ? valueOffset + TextWidth(armor, small) : 0.0f;
    const float itemW = showItem ? TextWidth(input.heldText, small) : 0.0f;
    const float statsW = hpW + armorW + (showHp && showArmor ? gap : 0.0f);
    const float detailsW = statsW + (showItem && statsW > 0.0f ? gap : 0.0f) + itemW;
    const float h = m.height(hasDetails) + (showHp ? 11.0f * s : 0.0f);
    const float face = input.portrait ? (std::min)(40.0f * s, h - 2 * m.padY) : 0.0f;
    const float inset = input.portrait ? face + gap : 0.0f;
    const float desiredW = 2.0f * m.padX + inset + (std::max)(titleW, detailsW);
    const float w = (std::min)((float)winW, (std::max)(220.0f * s, desiredW));
    const ImVec2 tl = lc::HudElementPixelPos(layout, w, h, winW, winH);
    const float left = tl.x + m.padX + inset;
    const float right = tl.x + w - m.padX;
    float x = left;
    float y = tl.y + m.padY;
    Panel(fg, uiTheme, tl, ImVec2(tl.x + w, tl.y + h), s);
    if (input.portrait)
        DrawPortrait(fg, uiTheme, ImVec2(tl.x + m.padX, tl.y + (h - face) * 0.5f), face, input.id);
    static thread_local HealthMotion motion;
    motion.update(showHp ? input.id : 0, ClosestPlayerHealthFraction((float)input.health), time);
    const bool clipName = titleW > right - left;
    if (clipName) fg->PushClipRect(tl, ImVec2(right - distanceW - gap, tl.y + h), true);
    TextShadowed(fg, ImVec2(x, y), input.name, m.title, uiTheme.text, WithAlpha(uiTheme.shadow, 100), s);
    if (clipName) fg->PopClipRect();
    DrawDistance(fg, uiTheme, right, y + m.title * 0.5f, input.dirArrow, distance, small,
                 Mix(uiTheme.accent, uiTheme.text, 0.18f));

    y += m.title + m.gap;
    const float mid = y + small * 0.5f;
    if (showHp) {
        const bool low = input.health <= 6.0;
        const ImU32 heart = low ? Mix(SemanticBad(), uiTheme.text, 0.18f + 0.18f * std::sin(time * 6.2f))
                                : Col(255, 164, 170);
        Heart(fg, x, mid, icon, heart);
        Text(fg, ImVec2(x + valueOffset, y), hp, small, low ? heart : uiTheme.text);
        x += hpW + gap;
        const float barY = y + small + 7.0f * s;
        DrawHealthBar(fg, uiTheme, ImVec2(left, barY), ImVec2(right, barY + 4.0f * s),
                      motion.fill, motion.trail);
    }
    if (showArmor) {
        const float top = mid - icon * 0.5f;
        const ImVec2 shield[] = {
            ImVec2(x, top + icon * 0.14f), ImVec2(x + icon * 0.5f, top),
            ImVec2(x + icon, top + icon * 0.14f), ImVec2(x + icon * 0.88f, top + icon * 0.68f),
            ImVec2(x + icon * 0.5f, top + icon), ImVec2(x + icon * 0.12f, top + icon * 0.68f)
        };
        fg->AddConvexPolyFilled(shield, 6, Mix(uiTheme.accent, uiTheme.text, 0.38f));
        Text(fg, ImVec2(x + valueOffset, y), armor, small, uiTheme.text);
    }
    if (showItem) {
        const float itemX = statsW > 0.0f ? (std::max)(left + statsW + gap, right - itemW) : left;
        const bool clipItem = itemX + itemW > right;
        if (clipItem) fg->PushClipRect(tl, ImVec2(right, tl.y + h), true);
        Text(fg, ImVec2(itemX, y), input.heldText, small, Mix(uiTheme.textDim, uiTheme.text, 0.24f));
        if (clipItem) fg->PopClipRect();
    }
}

static bool HasPartyStatus(const char* main, const char* status) {
    return status && *status && (!main || std::strcmp(main, status) != 0);
}

PixelPartyCardMetrics MeasurePixelPartyCard(float scale,
                                             const char* mainText,
                                             const char* statusText) {
    const CardMetrics m(scale);
    const bool detail = HasPartyStatus(mainText, statusText);
    // Reserve room for the swatch and the widest trailing state or direction.
    const float trailing = (std::max)(TextWidth("Searching", m.small), TextWidth("999m", m.small) + m.small * 1.3f);
    const float mainW = m.font + 14.0f * scale + TextWidth(mainText ? mainText : "", m.title) + trailing;
    const float detailW = detail ? TextWidth(statusText, m.small) : 0.0f;
    const float width = (std::max)(220.0f * scale, 2.0f * m.padX + (std::max)(mainW, detailW));
    return { width, m.height(detail) };
}

void DrawPixelPartyCard(ImDrawList* fg, const Theme& uiTheme,
                        const PixelPartyCardSpec& spec) {
    const float s = spec.scale;
    const CardMetrics m(s);
    const float x = spec.rx + m.padX;
    const float right = spec.rx + spec.width - m.padX;
    const float y = spec.ry + m.padY;
    const float mid = y + m.title * 0.5f;
    Panel(fg, uiTheme, ImVec2(spec.rx, spec.ry),
          ImVec2(spec.rx + spec.width, spec.ry + spec.height), s);
    const float r = m.font * 0.36f;
    const ImVec2 dot(x + r, mid);
    const float pulse = spec.targetFound ? 0.5f + 0.5f * std::sin(spec.time * 4.4f) : 0.0f;
    fg->AddCircleFilled(dot, r + s * (1.5f + pulse), WithAlpha(uiTheme.text, 55));
    fg->AddCircleFilled(dot, r, spec.partyColor);
    TextShadowed(fg, ImVec2(x + m.font + 3.0f * s, y), spec.mainText ? spec.mainText : "",
                 m.title, uiTheme.text, WithAlpha(uiTheme.shadow, 100), s);
    if (spec.targetFound) {
        char distance[24];
        snprintf(distance, sizeof(distance), "%.0fm", spec.distance);
        DrawDistance(fg, uiTheme, right, mid, spec.dirArrow, distance, m.small,
                     Mix(spec.partyColor, uiTheme.text, 0.5f));
    } else {
        TextRight(fg, ImVec2(right, mid - m.small * 0.5f), spec.holdingValid ? "Searching" : "Idle",
                  m.small, uiTheme.textDim);
    }
    if (HasPartyStatus(spec.mainText, spec.statusText))
        Text(fg, ImVec2(x, y + m.title + m.gap), spec.statusText, m.small, uiTheme.textDim);
}

void DrawFightStatusCard(ImDrawList* fg, int winW, int winH,
                         float feetX, float feetY, float headX, float headY,
                         const fightstatus::FightStatusResult& result,
                         float normalizedAdvantage,
                         const FightStatusColors& colors) {
    const bool onScreen = feetX >= 0.0f && feetX <= (float)winW &&
        headX >= 0.0f && headX <= (float)winW &&
        feetY >= 0.0f && feetY <= (float)winH &&
        headY >= 0.0f && headY <= (float)winH;
    if (!onScreen) return;

    const float rawHeight = std::fabs(feetY - headY);
    const float barHeight = (std::max)(48.0f, (std::min)(110.0f, rawHeight));
    const float centerY = (feetY + headY) * 0.5f;
    const float topY = centerY - barHeight * 0.5f;
    const float bottomY = centerY + barHeight * 0.5f;
    const float bodyX = (feetX + headX) * 0.5f;
    const float bodyHalfWidth = (std::max)(10.0f, rawHeight * (0.6f / 1.8f) * 0.5f);
    const float barWidth = 8.0f;
    const float gap = 7.0f;
    const bool drawRight = bodyX + bodyHalfWidth + gap + barWidth + 221.0f <= (float)winW;
    const float barX0 = drawRight
        ? bodyX + bodyHalfWidth + gap
        : bodyX - bodyHalfWidth - gap - barWidth;
    const float barX1 = barX0 + barWidth;
    const float midY = (topY + bottomY) * 0.5f;
    const float advantage = fightstatus::Clamp(normalizedAdvantage, -1.0f, 1.0f);

    fg->AddRectFilled(ImVec2(barX0, topY), ImVec2(barX1, bottomY), colors.barBg, 2.0f);
    if (advantage > 0.0f) {
        fg->AddRectFilled(
            ImVec2(barX0, midY - barHeight * 0.5f * advantage),
            ImVec2(barX1, midY), colors.advantageFill, 2.0f);
    } else if (advantage < 0.0f) {
        fg->AddRectFilled(
            ImVec2(barX0, midY),
            ImVec2(barX1, midY + barHeight * 0.5f * -advantage),
            colors.disadvantageFill, 2.0f);
    }
    fg->AddLine(ImVec2(barX0 - 1.0f, midY), ImVec2(barX1 + 1.0f, midY),
                colors.midLine, 1.0f);
    fg->AddRect(ImVec2(barX0, topY), ImVec2(barX1, bottomY),
                colors.border, 2.0f, 0, 1.0f);

    const char* stateText = result.state == fightstatus::FIGHT_WINNING
        ? "WINNING" : result.state == fightstatus::FIGHT_LOSING
        ? "LOSING" : "EVEN";
    char prediction[96];
    if (!result.ready) {
        snprintf(prediction, sizeof(prediction), "Gathering data...");
    } else {
        snprintf(prediction, sizeof(prediction),
                 "Predicted winner: %s (%d%%)",
                 result.winner == fightstatus::WINNER_SELF ? "You" : "Opponent",
                 result.confidence);
    }
    const ImU32 stateColor = result.state == fightstatus::FIGHT_WINNING
        ? colors.stateWin
        : result.state == fightstatus::FIGHT_LOSING
        ? colors.stateLose : colors.stateEven;
    const float smallFont = (std::max)(11.0f, ImGui::GetFontSize() * 0.82f);
    auto drawText = [&](const char* value, float y, ImU32 color, float size) {
        ImVec2 textSize = ImGui::CalcTextSize(value);
        textSize.x *= size / ImGui::GetFontSize();
        const float x = drawRight ? barX1 + 5.0f : barX0 - 5.0f - textSize.x;
        fg->AddText(ImGui::GetFont(), size, ImVec2(x + 1.0f, y + 1.0f),
                    colors.textShadow, value);
        fg->AddText(ImGui::GetFont(), size, ImVec2(x, y), color, value);
    };
    drawText(stateText, midY - ImGui::GetFontSize() - 2.0f,
             stateColor, ImGui::GetFontSize());
    drawText(prediction, midY + 3.0f, colors.predictionText, smallFont);
}

} // namespace ui
} // namespace aoko
