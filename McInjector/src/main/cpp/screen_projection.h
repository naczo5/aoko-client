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

// Multiplies two column-major 4x4 matrices (out = a * b) in double precision
// before storing floats, preserving rotation/perspective accuracy.
inline void Multiply4x4(const float a[16], const float b[16], float out[16])
{
    double tmp[16];
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k) {
                sum += static_cast<double>(a[k * 4 + row]) *
                       static_cast<double>(b[col * 4 + k]);
            }
            tmp[col * 4 + row] = sum;
        }
    }
    for (int i = 0; i < 16; ++i) out[i] = static_cast<float>(tmp[i]);
}

// Projects a camera-relative world point through a precomputed column-major
// viewProj = P * V matrix (one mat4 * vec4 multiply per corner).
inline bool ProjectWithViewProj(double relX, double relY, double relZ,
                                const float viewProj[16],
                                int viewportWidth, int viewportHeight,
                                float nearClipW, float* outX, float* outY)
{
    if (!viewProj || !outX || !outY || viewportWidth <= 1 || viewportHeight <= 1) return false;
    if (!std::isfinite(relX) || !std::isfinite(relY) || !std::isfinite(relZ)) return false;
    const double clipX = relX * viewProj[0] + relY * viewProj[4] + relZ * viewProj[8] + viewProj[12];
    const double clipY = relX * viewProj[1] + relY * viewProj[5] + relZ * viewProj[9] + viewProj[13];
    const double clipW = relX * viewProj[3] + relY * viewProj[7] + relZ * viewProj[11] + viewProj[15];
    if (!std::isfinite(clipW) || clipW < static_cast<double>(nearClipW)) return false;
    const double ndcX = clipX / clipW;
    const double ndcY = clipY / clipW;
    if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) return false;
    *outX = static_cast<float>((ndcX + 1.0) * 0.5 * static_cast<double>(viewportWidth));
    *outY = static_cast<float>((1.0 - ndcY) * 0.5 * static_cast<double>(viewportHeight));
    return std::isfinite(*outX) && std::isfinite(*outY);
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

// Camera-relative view rotation (world axes -> OpenGL view axes) for a
// Minecraft camera yaw/pitch in degrees: yaw 0 looks +Z, +90 looks -X, and
// positive pitch looks down. Matrix uses column-major m[16] storage
// (m[column * 4 + row]) like the JOML snapshots the bridges read.
template <typename Matrix>
inline void BuildCameraViewMatrix(float yawDeg, float pitchDeg, Matrix& out)
{
    const float pi = 3.14159265358979323846f;
    const float yaw = yawDeg * (pi / 180.0f);
    const float pitch = pitchDeg * (pi / 180.0f);
    const float sinY = std::sin(yaw), cosY = std::cos(yaw);
    const float sinP = std::sin(pitch), cosP = std::cos(pitch);
    const float fX = -sinY * cosP, fY = -sinP, fZ = cosY * cosP;
    const float rX = -cosY, rY = 0.0f, rZ = -sinY;
    const float uX = -sinY * sinP, uY = cosP, uZ = cosY * sinP;

    // Rows: right, up, -forward, (0, 0, 0, 1).
    out.m[0] = rX;  out.m[1] = uX;  out.m[2] = -fX; out.m[3] = 0.0f;
    out.m[4] = rY;  out.m[5] = uY;  out.m[6] = -fY; out.m[7] = 0.0f;
    out.m[8] = rZ;  out.m[9] = uZ;  out.m[10] = -fZ; out.m[11] = 0.0f;
    out.m[12] = 0.0f; out.m[13] = 0.0f; out.m[14] = 0.0f; out.m[15] = 1.0f;
}

// OpenGL-style vertical-FOV perspective projection in column-major m[16].
template <typename Matrix>
inline bool BuildPerspectiveMatrix(float fovDeg, float aspect, float nearZ, float farZ, Matrix& out)
{
    if (!std::isfinite(fovDeg) || fovDeg <= 0.0f || fovDeg >= 180.0f) return false;
    if (!std::isfinite(aspect) || aspect <= 0.0f) return false;
    if (!(nearZ > 0.0f) || !(farZ > nearZ)) return false;

    const float f = 1.0f / std::tan(fovDeg * (3.14159265358979323846f / 180.0f) * 0.5f);
    for (int i = 0; i < 16; ++i) out.m[i] = 0.0f;
    out.m[0] = f / aspect;
    out.m[5] = f;
    out.m[10] = (farZ + nearZ) / (nearZ - farZ);
    out.m[11] = -1.0f;
    out.m[14] = (2.0f * farZ * nearZ) / (nearZ - farZ);
    return std::isfinite(out.m[0]) && std::isfinite(out.m[5]) &&
           std::isfinite(out.m[10]) && std::isfinite(out.m[14]);
}

// Project a camera-relative world point from camera angles without reading the
// render thread's matrices. Used when JNI matrix capture is unavailable or
// thread-affine; the math matches Minecraft's view/projection pair.
inline bool ProjectCameraAnglesToViewport(double offsetX, double offsetY, double offsetZ,
                                          float yawDeg, float pitchDeg, float fovDeg,
                                          int viewportWidth, int viewportHeight,
                                          float nearClipForward, float* outX, float* outY)
{
    if (!outX || !outY || viewportWidth <= 1 || viewportHeight <= 1) return false;
    if (!std::isfinite(offsetX) || !std::isfinite(offsetY) || !std::isfinite(offsetZ)) return false;
    if (!std::isfinite(yawDeg) || !std::isfinite(pitchDeg) || !std::isfinite(fovDeg)) return false;

    struct LocalMatrix { float m[16]; };
    LocalMatrix view;
    LocalMatrix proj;
    BuildCameraViewMatrix(yawDeg, pitchDeg, view);
    const float aspect = static_cast<float>(viewportWidth) / static_cast<float>(viewportHeight);
    if (!BuildPerspectiveMatrix(fovDeg, aspect, 0.05f, 1024.0f, proj)) return false;
    return ProjectPointToViewport<float>(offsetX, offsetY, offsetZ, view, proj,
                                         viewportWidth, viewportHeight, nearClipForward,
                                         outX, outY);
}

} // namespace lc
