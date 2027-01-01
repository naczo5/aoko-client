#pragma once

namespace aoko { namespace ui { namespace mascot_art {

// Eyelids are independent so a blink never resets the rest of the pose.
enum Eyes { Open, Half, Closed, EyeCount };

enum FrameId {
    Idle, Exhale, Look, Chat, ChatReply,
    WalkLeft, WalkLiftLeft, WalkPassLeft, WalkReachLeft,
    WalkRight, WalkLiftRight, WalkPassRight, WalkReachRight,
    RunLeft, RunLiftLeft, RunPassLeft, RunFlightLeft,
    RunRight, RunLiftRight, RunPassRight, RunFlightRight,
    Crouch, Jump, Apex, Fall, Land, Settle,
    Windup, Strike, Recover, MineUp, MineDown,
    Hurt, LowHp, Inhale, Drag, DragLeft, DragRight,
    FrameCount
};

static const int StrideFrames = RunLeft - WalkLeft;
static_assert(RunFlightRight - RunLeft + 1 == StrideFrames, "matching walk and run phases");

}}}
