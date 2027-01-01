#include "modules/overlays/overlay_mascots.h"

#include "mascot_frames.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aoko {
namespace ui {

MascotAnimator::MascotAnimator(MascotCharacter who)
    : who_(who), blinkCycle_(who == kMascotAlice ? 1.8f : 0.0f),
      stride_(who == kMascotAlice ? 0.5f : 0.0f) {}

void MascotAnimator::Reset() {
    *this = MascotAnimator(who_);
}

MascotPose MascotAnimator::Update(const MascotGameplayInput& in, bool isDragged) {
    using namespace mascot_art;
    const bool alice = who_ == kMascotAlice;
    const float dt = std::isfinite(in.dt) ? (std::max)(0.0f, (std::min)(in.dt, 0.25f)) : 0.0f;
    if (initialized_ && (in.timeSec < prevTime_ || in.timeSec - prevTime_ > 1.0)) Reset();
    hurtTimer_ = (std::max)(0.0f, hurtTimer_ - dt);
    attackTimer_ = (std::max)(0.0f, attackTimer_ - dt);
    jumpTimer_ = (std::max)(0.0f, jumpTimer_ - dt);
    landingTimer_ = (std::max)(0.0f, landingTimer_ - dt);

    // Sample across a game tick so repeated render frames don't alternate
    // between zero velocity and a full tick's displacement.
    if (!in.hasPos) {
        initialized_ = false;
        horizSpeed_ = vertVel_ = jumpTimer_ = 0.0f;
    } else if (!initialized_ || in.timeSec - prevTime_ >= 0.05) {
        if (initialized_) {
            const double elapsed = in.timeSec - prevTime_;
            const double dx = in.posX - prevX_, dz = in.posZ - prevZ_;
            const float horiz = (float)(std::sqrt(dx*dx + dz*dz) / elapsed);
            const float vert = (float)((in.posY - prevY_) / elapsed);
            if (horiz < 40.0f && std::fabs(vert) < 60.0f) {
                horizSpeed_ += 0.55f * (horiz - horizSpeed_);
                vertVel_ += 0.65f * (vert - vertVel_);
                if (vert > 2.0f && !in.guiOpen) jumpTimer_ = 0.22f;
            } else {
                horizSpeed_ = vertVel_ = jumpTimer_ = 0.0f;
                airborne_ = false;
            }
        }
        prevX_ = in.posX;
        prevY_ = in.posY;
        prevZ_ = in.posZ;
        prevTime_ = in.timeSec;
        initialized_ = true;
    }

    if (in.hasHealth && std::isfinite(in.health)) {
        if (hasPrevHealth_ && in.health + 0.05f < prevHealth_) hurtTimer_ = 0.45f;
        prevHealth_ = in.health;
        hasPrevHealth_ = true;
    } else {
        hasPrevHealth_ = false;
    }

    // Legacy has no grounded flag. Carry the ascent across the apex until
    // downward velocity takes over, then compress on contact.
    const bool falling = (in.hasFallDistance && in.fallDistance > 1.3f) || vertVel_ < -1.0f;
    const bool airborne = in.hasOnGround ? !in.onGround :
        falling || jumpTimer_ > 0.0f || (airborne_ && vertVel_ < -0.5f);
    if (airborne_ && !airborne) landingTimer_ = 0.13f;
    airborne_ = airborne;
    running_ = (in.sprinting && horizSpeed_ > 0.8f) || horizSpeed_ > (running_ ? 4.5f : 5.0f);

    if (in.breakingBlock || in.guiOpen) attackTimer_ = 0.0f;
    else if (in.attacking && attackTimer_ <= 0.0f) attackTimer_ = 0.32f;

    MascotPose pose;
    if (isDragged) pose.state = kMascotDrag;
    else if (hurtTimer_ > 0.0f) pose.state = kMascotHurt;
    else if (attackTimer_ > 0.0f) pose.state = kMascotAttack;
    else if (in.breakingBlock && !in.guiOpen) pose.state = kMascotMine;
    else if (airborne) pose.state = falling ? kMascotFall : kMascotJump;
    else if (landingTimer_ > 0.0f) pose.state = kMascotLand;
    else if (in.hasHealth && in.health > 0.0f && in.health <= 6.0f && horizSpeed_ < 1.2f)
        pose.state = kMascotLowHp;
    else if (in.guiOpen) pose.state = kMascotChat;
    else if (in.sneaking) pose.state = kMascotCrouch;
    else if (running_) pose.state = kMascotSprint;
    else if (horizSpeed_ > 0.55f) pose.state = kMascotWalk;

    stateTime_ = pose.state == lastState_ ? stateTime_ + dt : 0.0f;
    lastState_ = pose.state;
    const float t = stateTime_;
    const float blinkPeriod = alice ? 4.4f : 3.4f;
    blinkCycle_ = std::fmod(blinkCycle_ + dt, blinkPeriod);
    const float untilBlink = blinkPeriod - blinkCycle_;
    if (untilBlink < 0.18f)
        pose.eyes = untilBlink > 0.14f || untilBlink < 0.055f ? Half : Closed;

    switch (pose.state) {
    case kMascotDrag:
        pose.offsetX = std::sin(t * 6.0f) * (alice ? 0.85f : 1.25f);
        pose.offsetY = -0.5f - 0.5f * std::cos(t * 12.0f);
        pose.frame = pose.offsetX < -0.4f ? DragLeft : pose.offsetX > 0.4f ? DragRight : Drag;
        break;
    case kMascotHurt:
        pose.hurtFlash = hurtTimer_ / 0.45f;
        pose.frame = hurtTimer_ > 0.16f ? Hurt : Land;
        pose.offsetX = std::sin((0.45f - hurtTimer_) * 34.0f) * pose.hurtFlash;
        break;
    case kMascotAttack:
        pose.frame = attackTimer_ > 0.24f ? Windup : attackTimer_ > 0.13f ? Strike : Recover;
        pose.offsetX = pose.frame == Strike ? -0.8f : 0.0f;
        break;
    case kMascotMine: {
        const float phase = std::fmod(t, 0.44f);
        pose.frame = phase < 0.16f ? MineUp : phase < 0.24f ? Strike : phase < 0.35f ? MineDown : Recover;
        break;
    }
    case kMascotJump:
        pose.frame = t < 0.14f ? Jump : Apex;
        pose.offsetY = -(std::min)(1.0f, t * 10.0f);
        break;
    case kMascotFall:
        pose.frame = Fall;
        pose.offsetY = -(std::max)(0.0f, 1.0f - t * 5.0f);
        break;
    case kMascotLand:
        pose.frame = landingTimer_ > 0.055f ? Land : Settle;
        break;
    case kMascotLowHp:
        pose.frame = std::sin(t * (alice ? 4.7f : 5.5f)) > 0.25f ? Inhale : LowHp;
        pose.eyes = pose.frame == Inhale ? Half : Closed;
        break;
    case kMascotChat:
        pose.frame = std::fmod(t + (alice ? 0.6f : 0.0f), 1.6f) < 0.32f ? ChatReply : Chat;
        break;
    case kMascotWalk:
    case kMascotSprint: {
        // Keep the same leading foot across speed changes.
        const float cadence = running_ ? (std::min)(2.6f, 1.1f + 0.19f * horizSpeed_)
                                       : (std::min)(1.65f, 0.7f + 0.20f * horizSpeed_);
        stride_ = std::fmod(stride_ + dt * cadence * (alice ? 0.93f : 1.0f), 1.0f);
        pose.frame = (FrameId)((running_ ? RunLeft : WalkLeft) + (int)(stride_ * StrideFrames));
        break;
    }
    case kMascotCrouch:
        pose.frame = Crouch;
        break;
    case kMascotIdle: {
        const float cycle = std::fmod(t + (alice ? 1.4f : 0.0f), alice ? 8.6f : 6.4f);
        pose.frame = cycle > 2.3f && cycle < 3.0f ? Look :
            std::sin(cycle * (alice ? 1.46f : 1.96f)) > 0.25f ? Exhale : Idle;
        break;
    }
    }
    return pose;
}

void MeasureMascot(int mascotSize, float elementScale, float& outW, float& outH, int& outPixelPx,
                   MascotCharacter who) {
    const int basePx = (std::max)(1, (std::min)(5, mascotSize));
    const float clampedScale = lc::ClampHudScale(elementScale);
    int px = (int)std::floor((float)basePx * clampedScale + 0.5f);
    if (px < 1) px = 1;
    if (px > 10) px = 10;
    outPixelPx = px;
    const auto size = sprites::dimensions(who == kMascotAlice);
    outW = (float)(size.w * px);
    outH = (float)(size.h * px);
}

static ImU32 TintHurt(ImU32 col, float flash) {
    if (flash <= 0.01f) return col;
    const float mix = flash * 0.45f;
    const int r = (int)((col & 0xFF) * (1.0f - mix) + 255.0f * mix);
    const int g = (int)(((col >> 8) & 0xFF) * (1.0f - mix) + 120.0f * mix);
    const int b = (int)(((col >> 16) & 0xFF) * (1.0f - mix) + 120.0f * mix);
    const int a = (int)((col >> 24) & 0xFF);
    return IM_COL32(r, g, b, a);
}

void DrawMascot(ImDrawList* dl,
                MascotCharacter who,
                const MascotPose& pose,
                ImVec2 topLeft,
                int pixelPx,
                bool showDragHint,
                bool grabbed,
                ImU32 accentColor) {
    if (!dl || pixelPx <= 0) return;

    const float px = (float)pixelPx;
    const auto size = sprites::dimensions(who == kMascotAlice);
    const float spriteW = size.w * px;
    const float spriteH = size.h * px;

    // Soft grounded shadow under the mascot's feet (fades/lifts while dragged or jumping).
    const bool lifted = pose.state == kMascotDrag || pose.state == kMascotJump || pose.state == kMascotFall;
    const bool flight = pose.frame == mascot_art::RunFlightLeft || pose.frame == mascot_art::RunFlightRight;
    const float shadowLift = lifted ? 0.55f : flight ? 0.82f : 1.0f;
    const float shW = spriteW * 0.52f * shadowLift;
    const float shH = (std::max)(2.0f, px * 1.4f);
    const float shCx = topLeft.x + spriteW * 0.5f;
    const float shCy = topLeft.y + spriteH - px;
    dl->AddRectFilled(
        ImVec2(std::floor(shCx - shW * 0.5f), std::floor(shCy - shH * 0.5f)),
        ImVec2(std::floor(shCx + shW * 0.5f), std::floor(shCy + shH * 0.5f)),
        IM_COL32(4, 8, 18, (int)(92.0f * shadowLift)),
        shH * 0.5f);

    if (showDragHint || grabbed) {
        const ImU32 border = grabbed
            ? IM_COL32(255, 210, 110, 220)
            : ((accentColor & 0x00FFFFFFu) | (150u << 24));
        const ImU32 fill = grabbed
            ? IM_COL32(255, 210, 110, 24)
            : ((accentColor & 0x00FFFFFFu) | (18u << 24));
        const float pad = 3.0f;
        const ImVec2 a(topLeft.x - pad, topLeft.y - pad);
        const ImVec2 b(topLeft.x + spriteW + pad, topLeft.y + spriteH + pad);
        dl->AddRectFilled(a, b, fill, 4.0f);
        dl->AddRect(a, b, border, 4.0f, 0, grabbed ? 1.5f : 1.0f);
    }

    // Snap after scaling, so larger sprites can move by one screen pixel.
    const float ox = std::round(topLeft.x + pose.offsetX * px);
    const float oy = std::round(topLeft.y + pose.offsetY * px);
    for (const auto& s : sprites::getFrame(who == kMascotAlice, pose.frame, pose.eyes)) {
        ImU32 col = sprites::colors[s.color];
        if (pose.hurtFlash > 0.01f) col = TintHurt(col, pose.hurtFlash);
        const float x0 = ox + (float)s.x * px;
        const float y0 = oy + (float)s.y * px;
        dl->AddRectFilled(
            ImVec2(x0, y0),
            ImVec2(x0 + (float)s.len * px, y0 + px),
            col);
    }
}

void RenderMascots(ImDrawList* fg,
                   const MascotRenderConfig& cfg,
                   const lc::HudLayout& hudLayout,
                   int winW,
                   int winH,
                   const MascotGameplayInput& input,
                   bool cursorAvailable,
                   ImVec2 mousePos,
                   const char* grabbedId,
                   ImU32 accentColor,
                   MascotAnimator& aokoAnim,
                   MascotAnimator& aliceAnim) {
    if (!fg || !cfg.enabled || winW <= 0 || winH <= 0) return;

    auto drawOne = [&](MascotCharacter who, const char* elemId, MascotAnimator& anim) {
        const lc::HudElementLayout el = hudLayout.Resolve(elemId);
        float w = 0.0f, h = 0.0f;
        int px = 3;
        MeasureMascot(cfg.size, el.scale, w, h, px, who);
        const ImVec2 tl = lc::HudElementPixelPos(el, w, h, winW, winH);
        const bool grabbed = (grabbedId && std::strcmp(grabbedId, elemId) == 0);
        const bool hovered = cursorAvailable &&
            mousePos.x >= tl.x && mousePos.x <= tl.x + w &&
            mousePos.y >= tl.y && mousePos.y <= tl.y + h;
        MascotPose pose = anim.Update(input, grabbed);
        DrawMascot(fg, who, pose, tl, px, hovered, grabbed, accentColor);
    };

    if (cfg.showAoko) drawOne(kMascotAoko, lc::ELEM_MASCOT_AOKO, aokoAnim);
    if (cfg.showAlice) drawOne(kMascotAlice, lc::ELEM_MASCOT_ALICE, aliceAnim);
}

} // namespace ui
} // namespace aoko
