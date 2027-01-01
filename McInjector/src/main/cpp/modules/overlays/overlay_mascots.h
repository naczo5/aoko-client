#pragma once
// Shared animated pixel-art mascot module (Aoko Aozaki & Alice Kuonji).
// Renders directly via ImDrawList horizontal spans (safe on OpenGL and Vulkan).

#include "hud_layout.h"
#include "imgui.h"
#include "modules/overlays/mascot_sprites.h"

namespace aoko {
namespace ui {

enum MascotCharacter {
    kMascotAoko = 0,
    kMascotAlice = 1
};

enum MascotAnimState {
    kMascotIdle = 0,
    kMascotWalk,
    kMascotSprint,
    kMascotCrouch,
    kMascotJump,
    kMascotFall,
    kMascotLand,
    kMascotAttack,
    kMascotMine,
    kMascotHurt,
    kMascotLowHp,
    kMascotChat,
    kMascotDrag
};

struct MascotGameplayInput {
    double timeSec = 0.0;
    float dt = 0.016f;
    bool hasPos = false;
    double posX = 0.0;
    double posY = 0.0;
    double posZ = 0.0;
    bool hasHealth = false;
    float health = 20.0f;
    bool hasFallDistance = false;
    float fallDistance = 0.0f;
    bool hasOnGround = false;
    bool onGround = true;
    bool breakingBlock = false;
    bool holdingBlock = false;
    bool sneaking = false;
    bool sprinting = false;
    bool attacking = false;
    bool guiOpen = false;
};

struct MascotPose {
    MascotAnimState state = kMascotIdle;
    mascot_art::FrameId frame = mascot_art::Idle;
    float offsetX = 0.0f; // in art pixels (snapped when drawn)
    float offsetY = 0.0f;
    mascot_art::Eyes eyes = mascot_art::Open;
    float hurtFlash = 0.0f; // 0..1
};

class MascotAnimator {
public:
    explicit MascotAnimator(MascotCharacter who);

    MascotPose Update(const MascotGameplayInput& in, bool isDragged);

    void Reset();

    MascotAnimState state() const { return lastState_; }

private:
    MascotCharacter who_;
    bool initialized_ = false;
    double prevX_ = 0.0;
    double prevY_ = 0.0;
    double prevZ_ = 0.0;
    double prevTime_ = 0.0;
    float prevHealth_ = 20.0f;
    bool hasPrevHealth_ = false;
    float horizSpeed_ = 0.0f;
    float vertVel_ = 0.0f;
    float hurtTimer_ = 0.0f;
    float attackTimer_ = 0.0f;
    float jumpTimer_ = 0.0f;
    float blinkCycle_ = 0.0f;
    float stride_ = 0.0f;
    float stateTime_ = 0.0f;
    float landingTimer_ = 0.0f;
    bool airborne_ = false;
    bool running_ = false;
    MascotAnimState lastState_ = kMascotIdle;
};

// Screen pixel size of a single mascot given user size slider (1..5) and HUD element scale.
void MeasureMascot(int mascotSize, float elementScale, float& outW, float& outH, int& outPixelPx,
                   MascotCharacter who = kMascotAoko);

// Draws one animated mascot sprite plus optional shadow and hover/drag outline.
void DrawMascot(ImDrawList* dl,
                MascotCharacter who,
                const MascotPose& pose,
                ImVec2 topLeft,
                int pixelPx,
                bool showDragHint,
                bool grabbed,
                ImU32 accentColor);

// Draws enabled mascots using HudLayout anchors and updates their animators.
struct MascotRenderConfig {
    bool enabled = false;
    bool showAoko = true;
    bool showAlice = true;
    int size = 2; // 1..5 px per art pixel
};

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
                   MascotAnimator& aliceAnim);

} // namespace ui
} // namespace aoko
