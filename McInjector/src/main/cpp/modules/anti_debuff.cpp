// modules/anti_debuff.cpp
// Shared AntiDebuff implementation used by both native bridges.

#include "anti_debuff.h"

namespace lc {
namespace game {

bool AntiDebuffModule::fogSuppress() const {
    LockGuard lock(fogMutex_);
    return fogSuppress_;
}

void AntiDebuffModule::setFogSuppress(bool suppress) {
    LockGuard lock(fogMutex_);
    fogSuppress_ = suppress;
}

void AntiDebuffModule::tick(BridgeContext& ctx, GameView& view,
                            const lc::SharedConfig& cfg) {
    if (!cfg.antiDebuffEnabled) {
        // Module off: stop overriding so blindness renders normally.
        setFogSuppress(false);
        ctx.setModuleStatus("antidebuff", "");
        return;
    }

    const RuntimeFlags flags = view.runtimeFlags();
    if (!flags.mapped || !flags.inWorld || flags.worldTransitionActive) {
        setFogSuppress(false);
        return;
    }

    const DWORD nowMs = GetTickCount();
    if (nowMs - lastTickMs_ < 50) return; // ~20 tps
    lastTickMs_ = nowMs;

    // Blindness deliberately stays in the effect map so sprint and critical-hit
    // checks remain synchronized with the server. Its fog is suppressed render-only.
    const bool nauseaOk = view.removePotionEffect(PotionEffect::Nausea);
    const bool darknessOk = view.removePotionEffect(PotionEffect::Darkness);
    const bool removalUnavailable = !nauseaOk && !darknessOk;
    if (removalUnavailable) {
        ctx.setModuleStatus("antidebuff", "Missing potion effect removal mapping");
        ctx.logRateLimited("antidebuff-remove",
            "AntiDebuff: potion-effect removal mapping unavailable; module idle until resolved.",
            5000);
    }

    bool fogUnavailable = false;
    if (!fogHookArmed_) {
        if (view.armAntiDebuffFogHook()) {
            fogHookArmed_ = true;
            setFogSuppress(false);
            if (!loggedHookArmed_) {
                loggedHookArmed_ = true;
                ctx.log("AntiDebuff: blindness fog render hook armed; blindness stays active.");
            }
        } else {
            // The renderer hook is not ready yet: drive the legacy glFogf flag from
            // the blindness effect query instead.
            PotionEffectStatus blindness;
            const bool queried = view.queryPotionEffect(PotionEffect::Blindness, blindness);
            const bool available = blindness.queryAvailable && blindness.holderAvailable;
            setFogSuppress(queried && blindness.active);
            if (!available && !blindness.active) {
                fogUnavailable = true;
                ctx.logRateLimited("antidebuff-fog",
                    "AntiDebuff: blindness-fog detection mappings unavailable; "
                    "fog suppression idle until resolved.",
                    5000);
            }
        }
    } else {
        // The renderer hook receives false for the blindness query itself; do not
        // also override ordinary world fog through the glFogf fallback.
        setFogSuppress(false);
    }

    if (!removalUnavailable) {
        ctx.setModuleStatus("antidebuff",
            fogUnavailable ? "Missing blindness fog mapping" : "");
    }
}

void AntiDebuffModule::reset() {
    lastTickMs_ = 0;
    fogHookArmed_ = false;
    loggedHookArmed_ = false;
    setFogSuppress(false);
}

void AntiDebuffModule::clearState(BridgeContext& ctx) {
    reset();
    ctx.setModuleStatus("antidebuff", "");
}

} // namespace game
} // namespace lc
