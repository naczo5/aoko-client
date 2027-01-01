#pragma once
// Shared 8-corner AABB projection for chest ESP and block ESP. Pure geometry:
// the caller supplies the bridge's camera projection (matrix or angle fallback).

#include <algorithm>
#include <cmath>

namespace aoko {
namespace ui {

struct BoxCorners8Result {
    float x[8];
    float y[8];
    bool valid[8];
    int projectedCorners;
    float minX;
    float minY;
    float maxX;
    float maxY;
};

struct BoxProjectionResult {
    float minX;
    float minY;
    float maxX;
    float maxY;
    int projectedCorners;
};

template <typename ProjectFn>
inline BoxCorners8Result ProjectBoxCorners8(double cx, double cy, double cz,
                                            double halfX, double halfY, double halfZ,
                                            ProjectFn project) {
    static const double offsets[8][3] = {
        {-1.0, -1.0, -1.0}, { 1.0, -1.0, -1.0}, { 1.0,  1.0, -1.0}, {-1.0,  1.0, -1.0},
        {-1.0, -1.0,  1.0}, { 1.0, -1.0,  1.0}, { 1.0,  1.0,  1.0}, {-1.0,  1.0,  1.0}
    };
    BoxCorners8Result out = {};
    out.minX = 1e9f;
    out.minY = 1e9f;
    out.maxX = -1e9f;
    out.maxY = -1e9f;
    for (int i = 0; i < 8; ++i) {
        float sx = 0.0f, sy = 0.0f;
        if (!project(cx + offsets[i][0] * halfX,
                     cy + offsets[i][1] * halfY,
                     cz + offsets[i][2] * halfZ, &sx, &sy) ||
            !std::isfinite(sx) || !std::isfinite(sy)) {
            out.valid[i] = false;
            continue;
        }
        out.x[i] = sx;
        out.y[i] = sy;
        out.valid[i] = true;
        if (sx < out.minX) out.minX = sx;
        if (sy < out.minY) out.minY = sy;
        if (sx > out.maxX) out.maxX = sx;
        if (sy > out.maxY) out.maxY = sy;
        out.projectedCorners++;
    }
    return out;
}

template <typename ProjectFn>
inline BoxProjectionResult ProjectBox8(double cx, double cy, double cz,
                                       double halfX, double halfY, double halfZ,
                                       ProjectFn project) {
    const BoxCorners8Result corners = ProjectBoxCorners8(cx, cy, cz, halfX, halfY, halfZ, project);
    BoxProjectionResult out = { corners.minX, corners.minY, corners.maxX, corners.maxY, corners.projectedCorners };
    return out;
}

// Clamp to viewport and reject degenerate or under-projected boxes.
inline bool ClampBoxProjection(BoxProjectionResult& box, int winW, int winH, int minCorners) {
    if (box.projectedCorners < minCorners) return false;
    box.minX = (std::max)(box.minX, 0.0f);
    box.minY = (std::max)(box.minY, 0.0f);
    box.maxX = (std::min)(box.maxX, (float)winW);
    box.maxY = (std::min)(box.maxY, (float)winH);
    return box.maxX > box.minX && box.maxY > box.minY;
}

} // namespace ui
} // namespace aoko
