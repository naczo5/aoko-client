#pragma once

#include "overlay_ui.h"
#include "visual_events.h"

namespace aoko {
namespace ui {

inline bool FiniteProjection(ImVec2 p) {
    return std::abs(p.x) < 32768.0f && std::abs(p.y) < 32768.0f;
}

// Break the strip at the near plane. The ring is on the world plane and
// foreshortens with the camera, including when the player is inside it.
template<class Project>
inline void WorldRing(ImDrawList* dl, const Project& project, double x, double y, double z,
                      float radius, ImU32 color, float width, int axis = 1) {
    ImVec2 prev;
    bool valid = false;
    for (int i = 0; i <= 56; ++i) {
        const float angle = 6.2831853f * (float)i / 56.0f;
        const double a = radius * std::cos(angle), b = radius * std::sin(angle);
        ImVec2 p;
        bool ok = project(x + (axis == 0 ? 0 : a), y + (axis == 1 ? 0 : axis == 0 ? a : b),
                          z + (axis == 2 ? 0 : b), &p.x, &p.y) && FiniteProjection(p);
        if (ok && valid) dl->AddLine(prev, p, color, width);
        valid = ok;
        if (ok) prev = p;
    }
}

template<class Project>
inline void DrawWorldEffects(ImDrawList* dl, const Theme& th, const EffectFrame& frame,
                             uint64_t now, int count, int shape, float radius, const Project& project) {
    for (const auto& e : frame.jumps) {
        if (!e.born || !radius || now - e.born >= 850) continue;
        const float t = (float)(now - e.born) / 850.0f;
        const float r = radius * (0.12f + 0.88f * (1.0f - (1.0f - t) * (1.0f - t)));
        const float opacity = 1.0f - t * t;
        const ImU32 ink = th.AccentAt(t);
        WorldRing(dl, project, e.x, e.y + 0.025, e.z, r, ScaleAlpha(ink, opacity * 0.22f), 8.0f);
        WorldRing(dl, project, e.x, e.y + 0.025, e.z, r, ScaleAlpha(th.shadow, opacity * 0.65f), 3.8f);
        WorldRing(dl, project, e.x, e.y + 0.025, e.z, r, ScaleAlpha(ink, opacity), 1.8f);
        WorldRing(dl, project, e.x, e.y + 0.025, e.z, r * 0.86f,
                  ScaleAlpha(th.text, opacity * 0.48f), 1.0f);
    }
    for (const auto& e : frame.hits) {
        if (!e.born || now - e.born >= 620) continue;
        const float age = (float)(now - e.born) * 0.001f;
        for (int i = 0; i < count; ++i) {
            // Fixed velocities per burst, integrated analytically so motion is frame-rate independent.
            const float phase = (float)(e.born % 997) + i * 2.399963f;
            const float a = 0.5f + 0.5f * std::sin(phase * 2.7f);
            const float t = age / (0.38f + a * 0.24f);
            if (t >= 1.0f) continue;
            const float travel = age * (2.1f + 0.8f * std::cos(phase * 3.0f));
            const double x = e.x + std::cos(phase) * travel;
            const double y = e.y + age * (a * 4.0f - 0.5f - 4.9f * age);
            const double z = e.z + std::sin(phase) * travel;
            ImVec2 p;
            if (!project(x, y, z, &p.x, &p.y) || !FiniteProjection(p)) continue;
            const float r = (2.6f + a * 3.0f) * (1.0f - t * 0.65f);
            const ImU32 col = ScaleAlpha(Mix(th.AccentAt(a), th.text, i % 3 ? 0.2f : 0.8f), 1.0f - t * t);
            dl->AddCircleFilled(p, r * 1.55f, ScaleAlpha(col, 0.12f), 10);
            const ImU32 shadow = ScaleAlpha(th.shadow, 1.0f - t * t);
            if (shape == 2) {
                dl->AddCircle(p, r * 0.8f, shadow, 12, 2.8f);
                dl->AddCircle(p, r * 0.8f, col, 12, 1.4f);
            } else if (shape == 1) {
                ImVec2 tail;
                const double dt = (std::min)(0.035, (double)age);
                const double speed = 2.1 + 0.8 * std::cos(phase * 3.0f);
                if (project(x - dt * speed * std::cos(phase), y - dt * (a * 4 - 0.5 - 9.8 * age),
                            z - dt * speed * std::sin(phase), &tail.x, &tail.y) && FiniteProjection(tail)) {
                    dl->AddLine(tail, p, shadow, 3.0f);
                    dl->AddLine(tail, p, col, 1.6f);
                }
            } else {
                Spark(dl, p, r + 1.2f, shadow);
                Spark(dl, p, r, col);
            }
        }
    }
}

template <typename PointVec, typename Point, typename Project>
inline void DrawTrajectory(ImDrawList* dl, const Theme& th, const PointVec& points,
                           bool hitBlock, const Point& impact, const Project& project, float glow, float time) {
    if (!dl || points.size() < 2) return;
    ImVec2 prev;
    bool valid = false;
    const size_t last = points.size() - 1;
    double x = impact.x, y = impact.y, z = impact.z;
    int axis = 1;
    if (hitBlock) {
        // Intersect the last flight segment with the entered voxel's near face.
        const auto& from = points[last - 1];
        const double end[] = {impact.x, impact.y, impact.z};
        const double start[] = {from.x, from.y, from.z};
        double entry = 0.0;
        for (int i = 0; i < 3; ++i) {
            const double d = end[i] - start[i];
            if (d == 0.0) continue;
            const double plane = std::floor(end[i]) + (d < 0.0 ? 1.0 : 0.0);
            const double u = (plane - start[i]) / d;
            if (u >= entry && u <= 1.0) { axis = i; entry = u; }
        }
        x = from.x + (impact.x - from.x) * entry;
        y = from.y + (impact.y - from.y) * entry;
        z = from.z + (impact.z - from.z) * entry;
    }
    const float sweep = std::fmod(time * 0.85f, 1.0f);
    for (size_t i = 0; i <= last; ++i) {
        ImVec2 p;
        const bool ok = (i == last && hitBlock
            ? project(x, y, z, &p.x, &p.y)
            : project(points[i].x, points[i].y, points[i].z, &p.x, &p.y)) && FiniteProjection(p);
        if (ok && valid) {
            const float t = (float)i / (float)last;
            const float width = 2.7f - 1.45f * t;
            const ImU32 col = th.AccentAt(t);
            const float shine = Clamp01(1.0f - std::fabs(sweep - t) * 8.0f);
            dl->AddLine(prev, p, WithAlpha(th.shadow, 82), width + 1.8f);
            if (glow > 0) {
                dl->AddLine(prev, p, ScaleAlpha(col, glow * 0.12f), width + 7);
                dl->AddLine(prev, p, ScaleAlpha(col, glow * 0.24f), width + 3);
            }
            dl->AddLine(prev, p, Mix(col, th.text, shine * 0.95f), width + shine);
            const float part = sweep * (float)last - (float)(i - 1);
            if (part >= 0.0f && part < 1.0f)
                dl->AddCircleFilled(ImVec2(prev.x + (p.x - prev.x) * part, prev.y + (p.y - prev.y) * part),
                                    2.4f, th.text);
        }
        valid = ok;
        if (ok) prev = p;
    }
    if (!valid) return;
    if (!hitBlock) {
        dl->AddCircle(prev, 4.0f, SemanticWarn(), 16, 1.5f);
        return;
    }
    const float pulse = std::fmod(time * 1.45f, 1.0f);
    WorldRing(dl, project, x, y, z, 0.24f, WithAlpha(th.shadow, 82), 3.5f, axis);
    WorldRing(dl, project, x, y, z, 0.24f, th.accent2, 1.6f, axis);
    WorldRing(dl, project, x, y, z, 0.24f + 0.32f * pulse, ScaleAlpha(th.accent, 1.0f - pulse), 1.2f, axis);
    ImVec2 center;
    if (project(x, y, z, &center.x, &center.y) && FiniteProjection(center)) {
        dl->AddCircleFilled(center, 4.0f, th.shadow);
        Diamond(dl, center, 3.0f, th.text);
    }
}

inline void DrawFuse(ImDrawList* dl, const Theme& th, ImVec2 c, float seconds, bool pulse) {
    if (!std::isfinite(seconds) || seconds < 0.0f) return;
    const float size = ImGui::GetFontSize();
    const float r = size * 1.22f;
    const ImU32 ink = seconds > 2.0f ? th.accent2 : seconds > 1.0f
        ? Mix(SemanticWarn(), th.accent2, seconds - 1.0f)
        : Mix(SemanticBad(), SemanticWarn(), seconds);
    const float beat = pulse && seconds < 1.0f ? 0.5f + 0.5f * std::cos(seconds * 18.85f) : 0.0f;
    if (beat > 0) dl->AddCircleFilled(c, r + 3 + beat * 4, ScaleAlpha(ink, beat * 0.26f));
    dl->AddCircleFilled(c, r + 1.5f, WithAlpha(th.panel, 226));
    dl->AddCircle(c, r, WithAlpha(th.text, 38), 40, 2.3f);
    if (seconds > 0) {
        dl->PathArcTo(c, r, -1.5707963f, -1.5707963f + 6.2831853f * Clamp01(seconds / 4.0f), 40);
        dl->PathStroke(ink, 0, 2.3f);
    }
    char label[32];
    snprintf(label, sizeof(label), "%.1f", seconds);
    const float fs = size * (std::min)(1.0f, r * 1.65f / (std::max)(1.0f, TextWidth(label, size)));
    TextCentered(dl, c.x, c.y - fs * 0.5f, label, fs, seconds <= 1.0f ? ink : th.text);
}

} // namespace ui
} // namespace aoko
