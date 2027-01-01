#pragma once

#include <algorithm>
#include <cmath>

namespace rotation {

inline double YawDelta(double from, double to) {
    double delta = std::fmod(to - from, 360.0);
    if (delta >= 180.0) delta -= 360.0;
    if (delta < -180.0) delta += 360.0;
    return delta;
}

// Scale both axes together so the camera follows one line to the target.
// Keep yaw continuous across the seam for vanilla frame interpolation.
inline void Step(double& yaw, double& pitch, double targetYaw, double targetPitch,
                 double yawLimit, double pitchLimit) {
    if (!std::isfinite(yaw) || !std::isfinite(pitch) ||
        !std::isfinite(targetYaw) || !std::isfinite(targetPitch) ||
        !std::isfinite(yawLimit) || !std::isfinite(pitchLimit)) {
        return;
    }
    yawLimit = std::max(0.0, yawLimit);
    pitchLimit = std::max(0.0, pitchLimit);
    const double dy = YawDelta(yaw, targetYaw);
    const double dp = std::max(-90.0, std::min(90.0, targetPitch)) - pitch;
    double fraction = 1.0;
    if (std::fabs(dy) > yawLimit) fraction = yawLimit / std::fabs(dy);
    if (std::fabs(dp) > pitchLimit)
        fraction = std::min(fraction, pitchLimit / std::fabs(dp));
    yaw += dy * fraction;
    pitch += dp * fraction;
}

} // namespace rotation
