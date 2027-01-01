#pragma once

#include "game/ownership.h"
#include "kill_aura_core.h"

namespace ka_premotion {

// Client-thread state. Suspension waits for callbacks to drain before cleanup.
class MoveFixTick {
    bool pending_ = false;
    lc::game::Ownership::Lease forward_, look_;

public:
    // Strict turns immediately. Silent waits for this tick's keyboard sample.
    bool begin(int mode) {
        pending_ = mode == killaura::MOVE_FIX_SILENT;
        return mode == killaura::MOVE_FIX_STRICT;
    }

    bool claim(lc::game::Ownership& owners) {
        using namespace lc::game;
        if (!pending_) return false;
        pending_ = false;
        forward_ = owners.acquireLease(Resource::Forward, Owner::KillAura);
        if (!forward_.held()) return false;
        look_ = owners.acquireLease(Resource::Look, Owner::KillAura);
        if (current()) return true;
        finish();
        return false;
    }

    bool claimed() const { return forward_.held(); }
    bool current() const { return forward_.current() && look_.current(); }

    void finish() {
        pending_ = false;
        forward_.release();
        look_.release();
    }
};

} // namespace ka_premotion
