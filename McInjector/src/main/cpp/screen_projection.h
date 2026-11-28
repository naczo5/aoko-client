#pragma once

#include <cmath>

namespace lc {

// GameRenderer.projectPointToScreen returns normalized device coordinates, not
// framebuffer pixels. Keep the conversion here so every JNI snapshot consumer
// shares the same coordinate contract.
struct ScreenProjection {
    float x = 0.0f;
    float y = 0.0f;
};

inline bool ConvertNdcProjectionToViewport(double ndcX, double ndcY, double ndcZ,
                                           int viewportWidth, int viewportHeight,
                                           ScreenProjection* out)
{
    if (!out || viewportWidth <= 1 || viewportHeight <= 1) return false;
    if (!std::isfinite(ndcX) || !std::isfinite(ndcY) || !std::isfinite(ndcZ)) return false;

    // OpenGL NDC: x/y outside this range cannot appear in the viewport and a
    // z value outside the clip volume is either behind the camera or clipped.
    if (ndcX < -1.0 || ndcX > 1.0 || ndcY < -1.0 || ndcY > 1.0 ||
        ndcZ < -1.0 || ndcZ > 1.0) return false;

    const double pixelX = (ndcX + 1.0) * 0.5 * static_cast<double>(viewportWidth);
    const double pixelY = (1.0 - ndcY) * 0.5 * static_cast<double>(viewportHeight);
    if (!std::isfinite(pixelX) || !std::isfinite(pixelY)) return false;

    out->x = static_cast<float>(pixelX);
    out->y = static_cast<float>(pixelY);
    return std::isfinite(out->x) && std::isfinite(out->y);
}

// View * projection for one camera-relative world point, then the viewport map.
// Both bridges read Minecraft's matrices as float[16] in column-major order, so
// the matrix stays a template parameter and this header needs no per-bridge type.
//
// Acc is the accumulation type of the view stage: 1.8.9 multiplies in double and
// rounds once, 26.x multiplies in float. nearClipW is the clip-space w below
// which the point sits behind the camera - the bridges keep 0.02 and 0.1, so it
// stays a parameter instead of a silent unification.
//
// Unlike ConvertNdcProjectionToViewport this does not reject off-screen points:
// it still maps them, and the caller decides whether to clip.
template <typename Acc, typename Matrix>
inline bool ProjectPointToViewport(double x, double y, double z,
                                   const Matrix& view, const Matrix& proj,
                                   int viewportWidth, int viewportHeight,
                                   float nearClipW, float* outX, float* outY)
{
    if (!outX || !outY) return false;

    // 1. View transformation - the point arrives already camera relative.
    const Acc dx = static_cast<Acc>(x);
    const Acc dy = static_cast<Acc>(y);
    const Acc dz = static_cast<Acc>(z);
    const float clipX = static_cast<float>(dx * view.m[0] + dy * view.m[4] + dz * view.m[8] + view.m[12]);
    const float clipY = static_cast<float>(dx * view.m[1] + dy * view.m[5] + dz * view.m[9] + view.m[13]);
    const float clipZ = static_cast<float>(dx * view.m[2] + dy * view.m[6] + dz * view.m[10] + view.m[14]);
    const float clipW = static_cast<float>(dx * view.m[3] + dy * view.m[7] + dz * view.m[11] + view.m[15]);

    // 2. Projection transformation, then the perspective divide.
    float ndcX = clipX * proj.m[0] + clipY * proj.m[4] + clipZ * proj.m[8] + clipW * proj.m[12];
    float ndcY = clipX * proj.m[1] + clipY * proj.m[5] + clipZ * proj.m[9] + clipW * proj.m[13];
    const float ndcW = clipX * proj.m[3] + clipY * proj.m[7] + clipZ * proj.m[11] + clipW * proj.m[15];

    if (!std::isfinite(ndcW) || ndcW < nearClipW) return false; // Behind the camera.
    ndcX /= ndcW;
    ndcY /= ndcW;
    if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) return false;

    // 3. Viewport map.
    *outX = (ndcX + 1.0f) * 0.5f * static_cast<float>(viewportWidth);
    *outY = (1.0f - ndcY) * 0.5f * static_cast<float>(viewportHeight);
    return std::isfinite(*outX) && std::isfinite(*outY);
}

} // namespace lc
