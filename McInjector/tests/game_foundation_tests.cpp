#include <iostream>
#include <string>
#include <utility>

#include "../src/main/cpp/game/bridge_context.h"
#include "../src/main/cpp/game/ownership.h"

static int g_failures = 0;

static void ExpectTrue(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectFalse(bool value, const char* message) {
    if (value) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

int main() {
    lc::game::Ownership ownership;
    ExpectTrue(ownership.acquire(lc::game::Resource::Hotbar, lc::game::Owner::AutoRod),
               "free resource is acquired");
    ExpectTrue(ownership.holds(lc::game::Resource::Hotbar, lc::game::Owner::AutoRod),
               "owner is recorded");
    ExpectTrue(ownership.acquire(lc::game::Resource::Hotbar, lc::game::Owner::AutoRod),
               "same owner reacquires");
    ExpectFalse(ownership.acquire(lc::game::Resource::Hotbar, lc::game::Owner::ThrowPot),
                "conflicting owner is refused");
    ExpectTrue(ownership.ownerOf(lc::game::Resource::Hotbar) == lc::game::Owner::AutoRod,
               "conflict keeps existing owner");
    ExpectFalse(ownership.release(lc::game::Resource::Hotbar, lc::game::Owner::ThrowPot),
                "non-owner cannot release");
    ExpectTrue(ownership.release(lc::game::Resource::Hotbar, lc::game::Owner::AutoRod),
               "owner releases");
    ExpectTrue(ownership.ownerOf(lc::game::Resource::Hotbar) == lc::game::Owner::None,
               "release frees the resource");

    {
        lc::game::Ownership::Lease lease =
            ownership.acquireLease(lc::game::Resource::Sneak, lc::game::Owner::SpeedBridge);
        ExpectTrue(lease.held(), "lease is held");
        ExpectTrue(ownership.holds(lc::game::Resource::Sneak,
                                   lc::game::Owner::SpeedBridge),
                   "lease records owner");
        lc::game::Ownership::Lease moved = std::move(lease);
        ExpectFalse(lease.held(), "moved-from lease is empty");
        ExpectTrue(moved.held(), "moved-to lease is held");
    }
    ExpectTrue(ownership.ownerOf(lc::game::Resource::Sneak) == lc::game::Owner::None,
               "lease destructor releases");

    ownership.acquire(lc::game::Resource::Forward, lc::game::Owner::WTap);
    ownership.acquire(lc::game::Resource::Sprint, lc::game::Owner::Sprint);
    lc::game::Ownership::Lease stale =
        ownership.acquireLease(lc::game::Resource::Jump, lc::game::Owner::JumpReset);
    ownership.reset();
    ExpectTrue(ownership.ownerOf(lc::game::Resource::Forward) == lc::game::Owner::None,
               "reset clears forward");
    ExpectTrue(ownership.ownerOf(lc::game::Resource::Sprint) == lc::game::Owner::None,
               "reset clears sprint");
    ownership.acquire(lc::game::Resource::Jump, lc::game::Owner::BlockIn);
    stale.release();
    ExpectTrue(ownership.holds(lc::game::Resource::Jump, lc::game::Owner::BlockIn),
               "stale lease cannot release a newer owner");
    ownership.releaseAll(lc::game::Owner::BlockIn);
    ExpectTrue(ownership.ownerOf(lc::game::Resource::Jump) == lc::game::Owner::None,
               "releaseAll clears the owner's resources");

    {
        lc::game::Ownership::Lease beforeReset =
            ownership.acquireLease(lc::game::Resource::Jump, lc::game::Owner::JumpReset);
        ownership.reset();
        lc::game::Ownership::Lease afterReset =
            ownership.acquireLease(lc::game::Resource::Jump, lc::game::Owner::JumpReset);
        ExpectFalse(beforeReset.current(), "old token cannot authorize writes after reset");
        ExpectTrue(afterReset.current(), "new token authorizes writes after reset");
        beforeReset.release();
        ExpectTrue(afterReset.held(),
                   "pre-reset lease cannot release a post-reset same-owner claim");
        ExpectTrue(ownership.holds(lc::game::Resource::Jump,
                                   lc::game::Owner::JumpReset),
                   "post-reset claim survives stale lease release");
    }

    lc::game::BridgeContext context;
    context.setModuleStatus("sprint", "Missing sprint key mapping");
    ExpectTrue(context.moduleStatusJson() ==
                   "{\"sprint\":\"Missing sprint key mapping\"}",
               "module status is exposed as JSON");
    context.setModuleStatus("sprint", "");
    ExpectTrue(context.moduleStatusJson() == "{}", "empty reason clears status");

    if (g_failures != 0) {
        std::cerr << "game_foundation_tests: " << g_failures << " failure(s)"
                  << std::endl;
        return 1;
    }
    std::cout << "game_foundation_tests: all passed" << std::endl;
    return 0;
}
