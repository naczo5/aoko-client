#pragma once
// game/mc_121_config.h
// The modern (1.21 / 26.x) bridge configuration. Moved here so the modern-only
// module translation units read the same parsed settings the bridge parses,
// without duplicating field lists or defaults.

#include "../bridge_config.h"
#include "../win_sync.h"

namespace lc {
namespace game {

struct ModernConfig : lc::SharedConfig {
    // 26.1-only fields, plus jitter / reachMax whose defaults differ from 1.8.9.
    // closestPlayer / nametagHealth / nametagArmor are the 26.1 spellings of keys the 1.8.9 bridge names closestPlayerInfo / nametagShowHealth / nametagShowArmor.
    bool  jitter         = false;
    bool  closestPlayer  = false;
    bool  nametagHealth  = true;
    bool  nametagArmor   = true;
    bool  supportsStatePatches = false;
    float reachMax       = 6.0f;
    int   reloadMappingsNonce = 0;
    bool autoCrystalEnabled = false;
    float autoCrystalMinDamage = 6.0f;
    float autoCrystalMaxSelfDamage = 6.0f;
    float autoCrystalPlaceRange = 4.5f;
    float autoCrystalBreakRange = 4.5f;
    int autoCrystalDelayTicks = 2;
    bool autoCrystalSequential = false;
    bool autoCrystalFacePlace = false;
    bool autoCrystalAntiSuicide = true;
    bool autoCrystalPlayersOnly = true;
    bool autoCrystalRotate = true;
    bool autoCrystalRotationMode = false; // true selects visible rotation
    float autoCrystalMaxRotationDegrees = 180.0f;
    bool autoCrystalObsidianBase = true;
    bool anchorAuraEnabled = false;
    float anchorAuraTargetRange = 10.0f;
    float anchorAuraMinDamage = 6.0f;
    float anchorAuraMaxSelfDamage = 6.0f;
    float anchorAuraPlaceRange = 4.5f;
    float anchorAuraBreakRange = 4.5f;
    int anchorAuraDelayTicks = 2;
    bool anchorAuraRotate = true;
    bool anchorAuraRotationMode = false; // true selects visible rotation
    float anchorAuraMaxRotationDegrees = 180.0f;
    bool anchorAuraAntiSuicide = true;
    bool  autoMaceEnabled = false;
    int   autoMaceMinFallDistance = 15; // tenths of a block
    bool  autoMaceOnlyWithMace = true;
    bool  autoMaceCooldownAware = true;
    int   autoMaceMinCooldownScale = 90; // percent
    bool  autoMaceOncePerFall = true;
    bool  autoTotemEnabled = false;
    int   autoTotemMode = 0; // 0=Smart, 1=Strict
    int   autoTotemHealth = 10;
    bool  autoTotemElytra = true;
    int   autoTotemDelay = 0;
    int   autoTotemBehaviorMode = 0; // 0=Legit (opens the inventory), 1=Packet (silent)
    // AutoTotem v2. Each default is the shipping behavior; `v2Engaged` in
    // `UpdateAutoTotem` is what keeps the legacy call sequence untouched when all
    // four sit at their defaults.
    bool  autoTotemPrediction = false;      // damage-spike gate
    int   autoTotemPredictionMargin = 4;    // extra band on the predicted spike, 0..20
    int   autoTotemOffhandMode = 0;         // 0=TotemOnly (legacy), 1=SmartOffhand
    bool  autoTotemRefill = false;          // post-pop refill
    // The triggerbot v2 keys are deliberately absent: the loop that reads them is
    // Rust-side (`crates/aoko-core/src/loops/triggerbot.rs`), and the bridge has no
    // attack gate at all - parsing them here would be a key nothing reads.
};

} // namespace game
} // namespace lc

// Parsed modern config and the lock that guards updates from the socket thread.
extern lc::game::ModernConfig g_config;
extern Mutex g_configMutex;
