#pragma once

#include "auto_crystal_core.h"
#include "overlay_ui.h"

namespace autocrystal {

// Project each vertex once. A missing vertex suppresses only adjacent faces
// and edges, so a close pass through the near plane cannot invert the ghost.
template<class Project>
inline void DrawPlacement(ImDrawList* draw, const aoko::ui::Theme& theme,
                          const PlacementPreview& plan, Project project)
{
    using aoko::ui::WithAlpha;
    using aoko::ui::Mix;
    const ImU32 rim = Mix(theme.accent, theme.text, 0.62f);
    const ImU32 glass = theme.gradient ? theme.accent2 : theme.accent;
    const Position face = plan.ClickPoint();
    struct Vertex { ImVec2 p; bool visible; };
    auto vertex = [&](double x, double y, double z) {
        Vertex v = {};
        v.visible = project(Position{face.x + x, face.y + y, face.z + z}, &v.p);
        return v;
    };
    auto edge = [&](const Vertex& a, const Vertex& b, ImU32 color, int alpha, float width) {
        if (!a.visible || !b.visible) return;
        draw->AddLine(a.p, b.p, WithAlpha(theme.shadow, alpha / 2), width + 2.0f);
        draw->AddLine(a.p, b.p, WithAlpha(color, alpha), width);
    };
    // ImGui's antialiased convex fill expects clockwise screen vertices.
    auto facet = [&](const Vertex& a, const Vertex& b, const Vertex& c, ImU32 color) {
        if (!a.visible || !b.visible || !c.visible) return;
        const float area = (b.p.x-a.p.x)*(c.p.y-a.p.y) - (b.p.y-a.p.y)*(c.p.x-a.p.x);
        if (area > 0) draw->AddTriangleFilled(a.p, b.p, c.p, color);
    };

    const double height = plan.blockFirst ? 1.0 : 0.0;
    Vertex floor[4], roof[4], belt[4];
    for (int i = 0; i < 4; ++i) {
        const double x = i == 0 || i == 3 ? -0.5 : 0.5;
        const double z = i < 2 ? -0.5 : 0.5;
        floor[i] = vertex(x, 0, z);
        if (plan.blockFirst) roof[i] = vertex(x, height, z);
        belt[i] = vertex(x * 0.58, height + 0.76, z * 0.58);
    }
    if (plan.blockFirst) {
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            const ImU32 tint = WithAlpha(i % 2 ? glass : theme.accent, i % 2 ? 40 : 64);
            facet(floor[i], roof[i], roof[j], tint);
            facet(floor[i], roof[j], floor[j], tint);
            edge(roof[i], roof[j], glass, 155, 1.2f);
            edge(floor[i], roof[i], theme.accent, 185, 1.4f);
        }
        facet(roof[0], roof[3], roof[2], WithAlpha(rim, 48));
        facet(roof[0], roof[2], roof[1], WithAlpha(rim, 48));
    }
    // A hollow queued crystal gains filled facets and a luminous core
    // when the worker actually sees a valid support.
    const Vertex top = vertex(0, height + 1.32, 0);
    const Vertex tip = vertex(0, height + 0.20, 0);
    const int strength = plan.blockFirst ? 105 : 230;
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        if (!plan.blockFirst) {
            facet(belt[i], top, belt[j], WithAlpha(i % 2 ? rim : glass, 82));
            facet(belt[j], tip, belt[i], WithAlpha(theme.accent, 46));
        }
        edge(belt[i], belt[j], glass, strength / 2, 1.0f);
        edge(belt[i], top, rim, strength, 1.5f);
        edge(belt[i], tip, theme.accent, strength, 1.5f);
    }
    const Vertex core = vertex(0, height + 0.76, 0);
    if (!plan.blockFirst && core.visible) {
        draw->AddCircleFilled(core.p, 9, WithAlpha(theme.accent, 55), 20);
        draw->AddCircleFilled(core.p, 4, WithAlpha(rim, 245), 16);
    }
    for (int i = 0; i < 4; ++i)
        edge(floor[i], floor[(i + 1) % 4], rim, 235, 2.0f);
    const Vertex aim = vertex(0, 0, 0);
    if (aim.visible) {
        draw->AddCircle(aim.p, 5, WithAlpha(theme.shadow, 180), 20, 4.0f);
        draw->AddCircle(aim.p, 5, rim, 20, 2.0f);
    }
}

} // namespace autocrystal
