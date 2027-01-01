#pragma once
#include "mascot_pixels.h"
#include "mascot_sprites.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace aoko { namespace ui { namespace sprites {

using namespace mascot_art;

struct Size { int w, h; };
inline Size dimensions(bool alice) { return {alice ? 35 : 40, 66}; }

struct Span { uint8_t y, x, len, color; };

// The swing foot goes from toe-off through knee lift to forward reach.
// Only the last running pose also lifts the supporting foot.
struct Step {
    int drop, swingLift, supportLift, arm, trail;
};

inline Step gait(FrameId frame) {
    static const Step walk[StrideFrames / 2] = {
        {1, 0, 0, -2,  0}, {1, 2, 0, 0, -1}, {0, 4, 0, 2, -1}, {0, 2, 0, 3, 0}
    };
    static const Step run[StrideFrames / 2] = {
        {1, 4, 0, -4,  1}, {2, 6, 0, 0, -1}, {0, 7, 0, 4, -2}, {-1, 3, 2, 6, -1}
    };
    const int phase = (frame - WalkLeft) % (StrideFrames / 2);
    return frame >= RunLeft ? run[phase] : walk[phase];
}

// Compose on the art grid only on the first use of a pose. Coordinates are
// relative to the center line, with a fixed floor at row 64.
struct Cel {
    char pixels[66][40];
    const Size size;
    const bool alice;

    void row(int x, int y, const char* ink) {
        x += size.w / 2;
        for (; *ink; ++ink, ++x) {
            if (*ink == '.') continue;
            assert(x >= 0 && x < size.w && y >= 0 && y < size.h);
            pixels[y][x] = *ink;
        }
    }

    template<size_t N>
    void piece(int x, int y, const char* const (&rows)[N]) {
        for (const char* line : rows) row(x, y++, line);
    }

    void face(int x, int y, FrameId frame, Eyes eyes) {
        const bool tense = frame == Windup || frame == Strike || frame == MineDown;
        const bool surprised = frame == Fall || frame >= Drag;
        const int gaze = frame == Look ? (alice ? 1 : -1) :
            frame == DragLeft ? -1 : frame == DragRight ? 1 : 0;
        for (int side : {-1, 1}) {
            const int left = x + (side < 0 ? -9 : 2);
            const int top = y + 18;
            if (frame == Hurt) {
                row(left, top+1, side < 0 ? "sKKKsss" : "sssKKKs");
                row(left, top+2, side < 0 ? "sssKKKs" : "sKKKsss");
                row(left, top+3, side < 0 ? "sKKKsss" : "sssKKKs");
            } else if (eyes == Closed || frame == LowHp) {
                row(left, top+2, "KKsssKK");
                row(left, top+3, "ssKKKss");
            } else {
                const int lid = eyes == Half ? 2 : 0;
                for (int j = lid; j < 5; ++j) row(left, top+j, "WWWWWWW");
                const int iris = left + 1 + gaze;
                if (!lid) row(iris, top+1, alice ? "qWqqq" : "uWuuu");
                row(iris, top+2, alice ? "qqqqQ" : "uuuuB");
                row(iris, top+3, alice ? "QqqQQ" : "BuuBB");
                row(iris, top+4, alice ? "QVVVQ" : "BCCCB");
                if (!surprised) row(iris+1, top+5, alice ? "qQq" : "uBu");
                row(left, top+lid, tense ? (side < 0 ? "KKKKsss" : "sssKKKK") : "KKKKKKK");
                if (tense) row(left, top+lid+1, side < 0 ? "....KKK" : "KKK");
                row(left + (side < 0 ? -1 : 6), top+lid+1, "KK");
            }
        }
        if (surprised || frame == LowHp || frame == Inhale || frame == ChatReply) {
            row(x-1, y+25, "mm");
            row(x-1, y+26, "rr");
        } else if (tense || frame == Hurt) {
            row(x-2, y+26, "mmmm");
        } else if (alice && frame != Chat && frame != Jump) {
            row(x-1, y+26, "mm");
        } else {
            row(x-2, y+25, "mmmm");
            row(x-1, y+26, "rr");
        }
    }

    void leg(int side, int spread, int lift) {
        const int ankle = 60 - lift;
        const int hip = side < 0 ? -6 : 1;
        for (int y = 48; y < ankle; ++y) {
            const int bend = side * spread * (y-48) / (ankle-48);
            row(hip+bend, y, alice ? "KndnK" : "KknkK");
        }
        const int toe = hip + side * spread - (side < 0 ? 2 : 0);
        row(toe, ankle, side < 0 ? "..KKKKK" : "KKKKK..");
        row(toe, ankle+1, alice ? ".KglgkK" : ".KRRmDK");
        row(toe, ankle+2, alice ? "KddndkK" : "KmRmmDK");
        row(toe, ankle+3, alice ? "KnnkkkK" : "KDmmmDK");
        row(toe, ankle+4, "KKKKKKK");
    }

    // Keep each shoe under its hip. A tucked heel is shorter and darker,
    // while the forward knee catches the light above the toe.
    void strideLeg(int side, int lift, bool forward) {
        const int x = side < 0 ? -6 : 1;
        const int sole = 64 - lift;
        const int ankle = sole - (lift ? 3 : 4);
        for (int y = 48; y < ankle; ++y)
            row(x, y, alice ? "KndnK" : "KknkK");
        if (lift && !forward) {
            row(x, ankle, "KkkkK");
            row(x, ankle+1, alice ? "KndnK" : "KDmmK");
            row(x, ankle+2, "KkkkK");
            row(x, sole, "KKKKK");
            return;
        }
        if (lift) {
            row(x, ankle-2, alice ? "KdgdK" : "KndnK");
            row(x, ankle-1, "KknkK");
        }
        row(x, ankle, "KKKKK");
        if (!lift) row(x, ankle+1, alice ? "Kdgdk" : "KmRmD");
        const int toe = x - (side < 0 ? 1 : 0);
        row(toe, sole-2, alice ? "KdgldK" : "KmRRDK");
        row(toe, sole-1, alice ? "KnnknK" : "KDmmDK");
        row(toe, sole, "KKKKKK");
    }

    // The leading hand crosses in front of the torso as the elbow bends.
    void frontSleeve(int side, int body, int rise, bool running) {
        const int shoulder = body + 4 - (rise > 1 ? 1 : 0);
        const int elbow = body + (running ? 10 : 12);
        const int wrist = elbow + (running ? 0 : 1) - rise;
        const int reach = 10 - rise;
        for (int y = shoulder; y <= elbow; ++y) {
            const int x = 7 + 3 * (y-shoulder) / (elbow-shoulder);
            row(side*x-2, y, "KndnK");
        }
        for (int j = 0; j <= rise; ++j) {
            const int x = side*(10-j);
            row(x-2, elbow-j, "KndnK");
            row(x-2, elbow-j+1, "KknkK");
            row(x-2, elbow-j+2, ".KKK.");
        }
        const int x = side*reach - 2;
        row(x, wrist, ".KKK.");
        row(x, wrist+1, "KsspK");
        row(x, wrist+2, "KsppK");
        row(x, wrist+3, ".KKK.");
    }

    void sleeve(int x, int y, int dx, int dy) {
        const int length = (std::max)(std::abs(dx), std::abs(dy));
        assert(length > 0);
        for (int i = 0; i <= length; ++i) {
            const int sx = x + dx*i/length;
            const int sy = y + dy*i/length;
            row(sx-2, sy, "KndnK");
            if (std::abs(dx) > std::abs(dy)) {
                row(sx-2, sy-1, "KndnK");
                row(sx-2, sy+1, "KknkK");
            }
        }
        row(x+dx-2, y+dy, "KKKKK");
        row(x+dx-2, y+dy+1, "KsspK");
        row(x+dx-2, y+dy+2, "KsppK");
        row(x+dx-2, y+dy+3, ".KKK.");
    }

    Cel(bool isAlice, FrameId frame, Eyes eyes) : size(dimensions(isAlice)), alice(isAlice) {
        std::memset(pixels, '.', sizeof(pixels));
        const bool moving = frame >= WalkLeft && frame <= RunFlightRight;
        const bool running = moving && frame >= RunLeft;
        const int swingSide = frame < (running ? RunRight : WalkRight) ? -1 : 1;
        const Step step = moving ? gait(frame) : Step{};
        const bool raised = frame == Windup || frame == MineUp;
        const bool strike = frame == Strike || frame == MineDown;
        const bool breathe = frame == Exhale || frame == LowHp;
        const int drop = frame == Crouch ? 5 : frame == Land ? 3 :
            frame == Hurt || frame == MineDown || frame == LowHp ? 2 :
            breathe || raised || frame == Settle ? 1 : step.drop;
        const int lean = strike ? -1 : raised ? 1 : 0;
        const int trail = -swingSide * step.trail;
        const int swing = frame == DragLeft ? -1 : frame == DragRight ? 1 : 0;
        const int head = frame == Look ? (alice ? 1 : -1) : lean;
        const int body = 30 + drop;

        if (!alice) {
            // The ends of the long locks trail the shoulders.
            for (int j = 0; j < 19; ++j) {
                const int lag = (swing * 2 + (breathe ? 1 : 0)) * j / 18 + trail * j / 10;
                const int spread = (std::min)(j/4, 2) - (j > 13 ? j-13 : 0);
                row(lean+lag-15-spread, body+j, j > 14 ? "KbhK.KbhK" : "KbcbbhbhK");
                row(lean+lag+6+spread, body+j, j > 14 ? "KhbK.KhbK" : "KhbhbbcbK");
            }
        }
        for (int side : {-1, 1}) {
            if (moving) {
                const bool swinging = swingSide == side;
                strideLeg(side, swinging ? step.swingLift : step.supportLift, swinging && step.arm > 0);
                continue;
            }
            const int lift = frame == Jump ? (side < 0 ? 5 : 2) :
                frame == Apex ? 5 : frame == Fall || swing == side ? 1 : 0;
            const int spread = frame == Jump || frame == Fall || frame == Land || strike ? 3 :
                frame == Crouch ? 2 : swing * side * 2;
            leg(side, spread, lift);
        }
        const bool air = frame == Jump || frame == Apex || frame == Fall || frame >= Drag;
        const bool rest = frame <= ChatReply;
        const int frontArm = step.arm < 0 ? swingSide : -swingSide;
        const int pump = std::abs(step.arm);
        // The far sleeve passes behind the waist. The shoulders turn toward
        // the raised hand while the hips stay centered between the feet.
        if (pump) sleeve(-frontArm*7, body+4, -frontArm*5, running ? 6 : 8);
        const int turn = pump >= 3 ? frontArm : 0;
        const int hem = (trail > 0) - (trail < 0);
        if (alice) {
            piece(lean-11+hem, body+11, AliceSkirt);
            piece(lean-8+turn, body, AliceJumper);
        } else {
            int j = 0;
            for (const char* line : AokoDress) {
                row(lean-9 + (j < 9 ? turn : j >= 14 ? hem : 0), body+j, line);
                ++j;
            }
        }
        const int reach = air ? 7 : strike ? 6 : 3;
        const int hand = air ? (frame == Fall ? -3 : 2) : 9;
        if (moving) {
            if (!pump) frontSleeve(-frontArm, body, 0, running);
            frontSleeve(frontArm, body, pump, running);
        } else if (rest && alice) {
            for (int j = 4; j <= 9; ++j) row(-9, body+j, "KndnK");
        } else {
            sleeve(lean+7, body+4, reach, hand);
        }
        if (!moving && !(rest && alice) && !raised && !strike && frame != Recover) {
            if (rest) {
                row(-14, body+6, "KndnnndK");
                row(-14, body+7, "KknnnnkK");
                row(-14, body+8, ".KKKKKK.");
            } else {
                sleeve(lean-7, body+4, -reach, hand);
            }
        }
        if (alice) piece(head-16, drop+1, AliceHead);
        else piece(head-16, drop+1, AokoHead);
        face(head, drop+1, frame, eyes);

        if (raised || strike || frame == Recover) {
            sleeve(lean-7, body+5, raised ? -5 : -6,
                   frame == MineUp ? -11 : raised ? -7 : frame == MineDown ? 6 : strike ? -2 : 2);
        } else if (rest && !alice) {
            piece(frame == Look ? -17 : -16, body-2, Peace);
        } else if (rest) {
            const int y = body + (frame == ChatReply ? 0 : 2);
            piece(2, y, Cat);
            if (frame == Look) row(3, y+4, "nnvvnvvnn");
            row(9, y+9, breathe ? "KkkkKK" : "KkkkK");
            row(breathe ? 13 : 12, y+8, "KkK");
            row(breathe ? 14 : 12, y+7, "KK");
            sleeve(-7, body+9, 10, 0);
            sleeve(11, body+8, -3, 1);
        }
    }

    std::vector<Span> spans() const {
        static_assert(sizeof(keys)-1 == sizeof(colors)/sizeof(colors[0]), "mascot palette");
        std::vector<Span> runs;
        for (int y = 0; y < size.h; ++y) {
            for (int x = 0; x < size.w;) {
                const int start = x;
                const char color = pixels[y][x++];
                while (x < size.w && pixels[y][x] == color) ++x;
                if (color == '.') continue;
                const char* key = std::strchr(keys, color);
                assert(key);
                runs.push_back({(uint8_t)y, (uint8_t)start, (uint8_t)(x-start), (uint8_t)(key-keys)});
            }
        }
        return runs;
    }
};

inline const std::vector<Span>& getFrame(bool alice, FrameId frame, Eyes eyes) {
    static thread_local std::vector<Span> cache[2][FrameCount][EyeCount];
    auto& runs = cache[alice][frame][eyes];
    if (runs.empty()) runs = Cel(alice, frame, eyes).spans();
    return runs;
}

}}}
