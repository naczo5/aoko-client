//! Profile persistence, ported from `Aoko/Core/Profile.cs`.
//!
//! Serialisation is `System.Text.Json`-pinned: camelCase keys (`MinCPS` ->
//! `minCPS`, not `minCps`), indented output, unknown fields ignored, missing
//! fields defaulted, and an existing user profile round-trips.
//!
//! Three setter cascades are part of the compatibility contract and are
//! reproduced here, including on load:
//!
//! * `chestStealerMenuCheck` cascades to the three sub-checks unless one of them
//!   was set explicitly, so an older profile that only has the menu flag keeps
//!   its meaning.
//! * `jitterEnabled` derives `randomizationMode` unless the mode was set
//!   explicitly.
//! * `autoRodSlotMode` clamps to `[0, 9]` and `autoRodExtensionTicks` to
//!   `[1, 40]`.
//!
//! The managed host loads through the setters in document order, so this crate
//! deserialises into an all-optional wire struct and applies the present values
//! through the same setters.
//!
//! # Kill Aura flat fields and `killAuraSettings`
//!
//! The settings card edits the flat `killAura*` fields while the wire and the
//! nested `killAuraSettings` object carry the same switches in OpenMyau's
//! vocabulary. The nine flat fields the card owns (range, min/max CPS, FOV,
//! rotation mode, require-press, weapons-only, target mode and click mode) are
//! authoritative for the nested fields they represent: loading a document
//! mirrors them into `killAuraSettings`, keeping the nested fields they do not
//! represent (auto-block, move-fix, smoothing, targets, ...) untouched. Saving
//! mirrors the nested values back onto the flat fields after programmatic
//! nested edits, so the two halves in a saved file agree.
//!
//! # Reading a document
//!
//! Three rules keep a profile file recoverable:
//!
//! * **Versioned.** Every save writes [`SCHEMA_VERSION_KEY`], and the one-way
//!   migrations run only for a document older than [`PROFILE_SCHEMA_VERSION`].
//!   A file with no version is a v1 file, which is what the managed host wrote.
//! * **Keys this build does not know survive.** They are kept on
//!   [`Profile::unknown_keys`] and written back verbatim, so a file a newer build
//!   or a hand edit gave extra keys is not pruned by saving it here.
//! * **A bad field costs one field.** Each key is decoded on its own: a value of
//!   the wrong type falls back to the field's default and is reported through
//!   [`ProfileLoad::problems`], where the whole document used to fail to load.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

use serde::de::DeserializeOwned;
use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::block_esp::BlockEspTargetData;
use crate::hud::{HudLayout, KNOWN_ELEMENT_IDS};
use crate::kill_aura::KillAuraSettings;

/// The profile schema this build writes and understands.
///
/// `1` is the shape the managed host shipped, which wrote no version at all: a document
/// with no [`SCHEMA_VERSION_KEY`] is read as v1 and migrated. `2` adds the key itself and
/// keeps the keys this build does not know, so a later shape change can tell a saved v2 file
/// from a hand-edited one instead of re-running every key heuristics. `3` makes the flat
/// Kill Aura fields the settings card owns authoritative and keeps the nested
/// `killAuraSettings` object reconciled with them.
pub const PROFILE_SCHEMA_VERSION: i64 = 3;

/// The top-level key that records [`PROFILE_SCHEMA_VERSION`].
///
/// The managed reader ignores a key it does not know, so the `dev` host loads a file this
/// build wrote; the reverse is what the migrations cover.
pub const SCHEMA_VERSION_KEY: &str = "schemaVersion";

/// Click randomisation mode. Serialised as a number, matching the managed enum.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ClickRandomizationMode {
    Basic = 0,
    #[default]
    Medium = 1,
    Advanced = 2,
}

impl ClickRandomizationMode {
    #[must_use]
    pub fn as_i32(self) -> i32 {
        self as i32
    }

    #[must_use]
    pub fn from_i64(value: i64) -> Option<Self> {
        match value {
            0 => Some(Self::Basic),
            1 => Some(Self::Medium),
            2 => Some(Self::Advanced),
            _ => None,
        }
    }
}

impl Serialize for ClickRandomizationMode {
    fn serialize<S>(&self, serializer: S) -> Result<S::Ok, S::Error>
    where
        S: serde::Serializer,
    {
        serializer.serialize_i32(self.as_i32())
    }
}

impl<'de> Deserialize<'de> for ClickRandomizationMode {
    fn deserialize<D>(deserializer: D) -> Result<Self, D::Error>
    where
        D: serde::Deserializer<'de>,
    {
        let raw = i64::deserialize(deserializer)?;
        Self::from_i64(raw).ok_or_else(|| serde::de::Error::custom("unknown randomization mode"))
    }
}

/// One HUD element entry as stored inside a profile.
///
/// All three fields default to `0`, matching the managed `double` defaults, so a
/// hand-edited entry with a missing `scale` reaches the clamp rules as `0.0` and
/// is then replaced by the element's canonical scale — exactly as
/// `ProfileManager.BuildHudLayout` behaves.
#[derive(Debug, Clone, PartialEq, Default, Serialize, Deserialize)]
pub struct HudElementLayoutValue {
    #[serde(default)]
    pub x: f64,
    #[serde(default)]
    pub y: f64,
    #[serde(default)]
    pub scale: f64,
    /// Keys this build does not know on this element, written back on save.
    ///
    /// An element is the likeliest place for a newer writer to add a setting, because the
    /// bridge sends the layout it renders back through `hudLayout`.
    #[serde(flatten)]
    pub unknown: BTreeMap<String, Value>,
}

/// Horizontal and vertical correction speeds with sample counts, split into
/// fine and broad movements. No positions or individual events are retained.
pub type AimMemory = [[(f64, u32); 2]; 2];

/// A saved configuration.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Profile {
    #[serde(rename = "name")]
    pub name: String,
    #[serde(rename = "guiTheme")]
    pub gui_theme: String,
    #[serde(rename = "moduleListStyle")]
    pub module_list_style: String,
    /// Animate the watermark and active module rows while they are visible.
    #[serde(rename = "moduleListEffects")]
    pub module_list_effects: bool,
    #[serde(rename = "showLogo")]
    pub show_logo: bool,
    #[serde(rename = "devMode")]
    pub dev_mode: bool,
    #[serde(rename = "discordRpcEnabled")]
    pub discord_rpc_enabled: bool,
    #[serde(rename = "isArmed")]
    pub is_armed: bool,
    #[serde(rename = "minCPS")]
    pub min_cps: f32,
    #[serde(rename = "maxCPS")]
    pub max_cps: f32,
    #[serde(rename = "leftClickEnabled")]
    pub left_click_enabled: bool,
    #[serde(rename = "rightClickEnabled")]
    pub right_click_enabled: bool,
    #[serde(rename = "rightMinCPS")]
    pub right_min_cps: f32,
    #[serde(rename = "rightMaxCPS")]
    pub right_max_cps: f32,
    #[serde(rename = "rightClickOnlyBlock")]
    pub right_click_only_block: bool,
    #[serde(rename = "breakBlocksEnabled")]
    pub break_blocks_enabled: bool,
    #[serde(rename = "clickInChests")]
    pub click_in_chests: bool,
    #[serde(rename = "aimAssistEnabled")]
    pub aim_assist_enabled: bool,
    #[serde(rename = "aimAssistFov")]
    pub aim_assist_fov: f32,
    #[serde(rename = "aimAssistRange")]
    pub aim_assist_range: f32,
    #[serde(rename = "aimAssistStrength")]
    pub aim_assist_strength: i32,
    #[serde(rename = "aimAssistPriority")]
    pub aim_assist_priority: i32,
    #[serde(rename = "aimAssistArea")]
    pub aim_assist_area: i32,
    #[serde(rename = "aimAssistSwitchDelayMs")]
    pub aim_assist_switch_delay_ms: i32,
    #[serde(rename = "aimAssistIgnoreTeams")]
    pub aim_assist_ignore_teams: bool,
    #[serde(rename = "aimAssistIgnoreInvisible")]
    pub aim_assist_ignore_invisible: bool,
    #[serde(rename = "aimAssistVisibleOnly")]
    pub aim_assist_visible_only: bool,
    #[serde(rename = "aimAssistIgnoreFriends")]
    pub aim_assist_ignore_friends: bool,
    #[serde(rename = "friends")]
    pub friends: Vec<String>,
    #[serde(rename = "aimAssistRemember")]
    pub aim_assist_remember: bool,
    #[serde(rename = "aimAssistReset")]
    pub aim_assist_reset: u32,
    #[serde(rename = "aimAssistMemory")]
    pub aim_assist_memory: AimMemory,
    #[serde(rename = "aimAssistAdvanced")]
    pub aim_assist_advanced: bool,
    #[serde(rename = "aimAssistLearning")]
    pub aim_assist_learning: bool,
    #[serde(rename = "aimAssistInfluence")]
    pub aim_assist_influence: i32,
    #[serde(rename = "aimAssistVertical")]
    pub aim_assist_vertical: i32,
    #[serde(rename = "triggerbotEnabled")]
    pub triggerbot_enabled: bool,
    #[serde(rename = "triggerbotOnlyCrosshair")]
    pub triggerbot_only_crosshair: bool,
    #[serde(rename = "triggerbotOnlyIfCanAttack")]
    pub triggerbot_only_if_can_attack: bool,
    #[serde(rename = "triggerbotCooldownThreshold")]
    pub triggerbot_cooldown_threshold: i32,
    #[serde(rename = "triggerbotHitChance")]
    pub triggerbot_hit_chance: i32,
    #[serde(rename = "triggerbotRequireClick")]
    pub triggerbot_require_click: bool,
    /// Triggerbot v2 attack-strength gate. Off is the shipping behavior.
    #[serde(rename = "triggerbotCooldownAware")]
    pub triggerbot_cooldown_aware: bool,
    /// Minimum attack strength scale x100 for that gate, clamped to `[10, 100]`.
    #[serde(rename = "triggerbotMinCooldownScale")]
    pub triggerbot_min_cooldown_scale: i32,
    /// Fire only inside the vanilla crit window.
    #[serde(rename = "triggerbotOnlyCrit")]
    pub triggerbot_only_crit: bool,
    /// Extra reaction time drawn from the loop RNG, clamped to `[0, 250]` ms.
    #[serde(rename = "triggerbotReactionJitterMs")]
    pub triggerbot_reaction_jitter_ms: i32,
    #[serde(rename = "killAuraEnabled")]
    pub kill_aura_enabled: bool,
    #[serde(rename = "killAuraSettings")]
    pub kill_aura_settings: KillAuraSettings,
    #[serde(rename = "killAuraRange")]
    pub kill_aura_range: f32,
    #[serde(rename = "killAuraAimRange")]
    pub kill_aura_aim_range: f32,
    #[serde(rename = "killAuraMinTurnSpeed")]
    pub kill_aura_min_turn_speed: f32,
    #[serde(rename = "killAuraMaxTurnSpeed")]
    pub kill_aura_max_turn_speed: f32,
    #[serde(rename = "killAuraTargetMode")]
    pub kill_aura_target_mode: String,
    #[serde(rename = "killAuraSwitchDelayMs")]
    pub kill_aura_switch_delay_ms: i32,
    #[serde(rename = "killAuraRandomization")]
    pub kill_aura_randomization: i32,
    #[serde(rename = "killAuraClickMode")]
    pub kill_aura_click_mode: String,
    #[serde(rename = "killAuraMinCps")]
    pub kill_aura_min_cps: f32,
    #[serde(rename = "killAuraMaxCps")]
    pub kill_aura_max_cps: f32,
    #[serde(rename = "killAuraFov")]
    pub kill_aura_fov: i32,
    #[serde(rename = "killAuraRotMode")]
    pub kill_aura_rot_mode: String,
    #[serde(rename = "killAuraRequirePress")]
    pub kill_aura_require_press: bool,
    #[serde(rename = "killAuraWeaponsOnly")]
    pub kill_aura_weapons_only: bool,
    #[serde(rename = "speedBridgeEnabled")]
    pub speed_bridge_enabled: bool,
    #[serde(rename = "speedBridgeBlockOnly")]
    pub speed_bridge_block_only: bool,
    #[serde(rename = "speedBridgeDelayMs")]
    pub speed_bridge_delay_ms: i32,
    #[serde(rename = "speedBridgeHoldingShiftOnly")]
    pub speed_bridge_holding_shift_only: bool,
    #[serde(rename = "speedBridgeLookingDownOnly")]
    pub speed_bridge_looking_down_only: bool,
    #[serde(rename = "gtbHelperEnabled")]
    pub gtb_helper_enabled: bool,
    #[serde(rename = "pixelPartyAssistEnabled")]
    pub pixel_party_assist_enabled: bool,
    #[serde(rename = "pixelPartyScanRadius")]
    pub pixel_party_scan_radius: i32,
    #[serde(rename = "pixelPartyAutoLookEnabled")]
    pub pixel_party_auto_look_enabled: bool,
    #[serde(rename = "pixelPartyAutoWalkEnabled")]
    pub pixel_party_auto_walk_enabled: bool,
    #[serde(rename = "nametagsEnabled")]
    pub nametags_enabled: bool,
    #[serde(rename = "nickHiderEnabled")]
    pub nick_hider_enabled: bool,
    #[serde(rename = "nickHiderAlias")]
    pub nick_hider_alias: String,
    #[serde(rename = "showModuleList")]
    pub show_module_list: bool,
    #[serde(rename = "notificationsEnabled")]
    pub notifications_enabled: bool,
    #[serde(rename = "notificationsLevel")]
    pub notifications_level: String,
    #[serde(rename = "closestPlayerInfoEnabled")]
    pub closest_player_info_enabled: bool,
    #[serde(rename = "fightStatusEnabled")]
    pub fight_status_enabled: bool,
    #[serde(rename = "nametagShowHealth")]
    pub nametag_show_health: bool,
    #[serde(rename = "nametagShowArmor")]
    pub nametag_show_armor: bool,
    #[serde(rename = "nametagShowHeldItem")]
    pub nametag_show_held_item: bool,
    #[serde(rename = "nametagHideVanilla")]
    pub nametag_hide_vanilla: bool,
    #[serde(rename = "nametagOpacity")]
    pub nametag_opacity: i32,
    #[serde(rename = "nametagRange")]
    pub nametag_range: i32,
    #[serde(rename = "chestEspEnabled")]
    pub chest_esp_enabled: bool,
    #[serde(rename = "chestEspRange")]
    pub chest_esp_range: i32,
    #[serde(rename = "chestStealerEnabled")]
    pub chest_stealer_enabled: bool,
    #[serde(rename = "chestStealerDelayMs")]
    pub chest_stealer_delay_ms: i32,
    #[serde(rename = "refillEnabled")]
    pub refill_enabled: bool,
    #[serde(rename = "refillDelayMs")]
    pub refill_delay_ms: i32,
    #[serde(rename = "blockEspEnabled")]
    pub block_esp_enabled: bool,
    #[serde(rename = "blockEspBoxes")]
    pub block_esp_boxes: bool,
    #[serde(rename = "blockEsp3d")]
    pub block_esp_3d: bool,
    #[serde(rename = "chestEsp3d")]
    pub chest_esp_3d: bool,
    #[serde(rename = "playerEsp3d")]
    pub player_esp_3d: bool,
    #[serde(rename = "blockEspTracers")]
    pub block_esp_tracers: bool,
    #[serde(rename = "blockEspHud")]
    pub block_esp_hud: bool,
    #[serde(rename = "blockEspMaxCount")]
    pub block_esp_max_count: i32,
    #[serde(rename = "blockEspRange")]
    pub block_esp_range: i32,
    #[serde(rename = "blockEspTargets")]
    pub block_esp_targets: Vec<BlockEspTargetData>,
    #[serde(rename = "bedPlatesEnabled")]
    pub bed_plates_enabled: bool,
    #[serde(rename = "bedPlatesShowDistance")]
    pub bed_plates_show_distance: bool,
    #[serde(rename = "bedPlatesRange")]
    pub bed_plates_range: i32,
    #[serde(rename = "backtrackEnabled")]
    pub backtrack_enabled: bool,
    #[serde(rename = "backtrackDelayMs")]
    pub backtrack_delay_ms: i32,
    #[serde(rename = "backtrackMinRange")]
    pub backtrack_min_range: f32,
    #[serde(rename = "backtrackMaxRange")]
    pub backtrack_max_range: f32,
    #[serde(rename = "backtrackCooldownMs")]
    pub backtrack_cooldown_ms: i32,
    #[serde(rename = "backtrackRetreatOnly")]
    pub backtrack_retreat_only: bool,
    #[serde(rename = "backtrackReleaseOnHit")]
    pub backtrack_release_on_hit: bool,
    #[serde(rename = "backtrackWeaponOnly")]
    pub backtrack_weapon_only: bool,
    #[serde(rename = "backtrackShowPosition")]
    pub backtrack_show_position: bool,
    #[serde(rename = "reachEnabled")]
    pub reach_enabled: bool,
    #[serde(rename = "reachMin")]
    pub reach_min: f32,
    #[serde(rename = "reachMax")]
    pub reach_max: f32,
    #[serde(rename = "reachChance")]
    pub reach_chance: i32,
    #[serde(rename = "reachChanceMode")]
    pub reach_chance_mode: i32,
    #[serde(rename = "reachOnlyWhileSprinting")]
    pub reach_only_while_sprinting: bool,
    #[serde(rename = "reachDisableInWater")]
    pub reach_disable_in_water: bool,
    #[serde(rename = "reachVerticalCheck")]
    pub reach_vertical_check: bool,
    #[serde(rename = "velocityEnabled")]
    pub velocity_enabled: bool,
    #[serde(rename = "velocityHorizontal")]
    pub velocity_horizontal: i32,
    #[serde(rename = "velocityVertical")]
    pub velocity_vertical: i32,
    #[serde(rename = "velocityChance")]
    pub velocity_chance: i32,
    #[serde(rename = "autoTotemEnabled")]
    pub auto_totem_enabled: bool,
    #[serde(rename = "autoTotemMode")]
    pub auto_totem_mode: i32,
    #[serde(rename = "autoTotemHealth")]
    pub auto_totem_health: i32,
    #[serde(rename = "autoTotemElytra")]
    pub auto_totem_elytra: bool,
    #[serde(rename = "autoTotemDelay")]
    pub auto_totem_delay: i32,
    #[serde(rename = "autoTotemBehaviorMode")]
    pub auto_totem_behavior_mode: i32,
    /// AutoTotem v2 damage-spike prediction. Off is the shipping behavior.
    #[serde(rename = "autoTotemPrediction")]
    pub auto_totem_prediction: bool,
    /// Extra band on the predicted spike, clamped to `[0, 20]` half-hearts.
    #[serde(rename = "autoTotemPredictionMargin")]
    pub auto_totem_prediction_margin: i32,
    /// `0` keeps the offhand for totems; `1` fills an empty offhand with a
    /// gapple or shield at full raw health.
    #[serde(rename = "autoTotemOffhandMode")]
    pub auto_totem_offhand_mode: i32,
    /// Re-place a totem after the offhand loses one, even once health has
    /// recovered above the threshold.
    #[serde(rename = "autoTotemRefill")]
    pub auto_totem_refill: bool,
    #[serde(rename = "autoMaceEnabled")]
    pub auto_mace_enabled: bool,
    #[serde(rename = "autoMaceMinFallDistance")]
    auto_mace_min_fall_distance: i32,
    #[serde(rename = "autoMaceOnlyWithMace")]
    pub auto_mace_only_with_mace: bool,
    #[serde(rename = "autoMaceCooldownAware")]
    pub auto_mace_cooldown_aware: bool,
    #[serde(rename = "autoMaceMinCooldownScale")]
    auto_mace_min_cooldown_scale: i32,
    #[serde(rename = "autoMaceOncePerFall")]
    pub auto_mace_once_per_fall: bool,
    #[serde(rename = "autoRodEnabled")]
    pub auto_rod_enabled: bool,
    #[serde(rename = "throwpotEnabled")]
    pub throwpot_enabled: bool,
    /// Single, efficient, or top off.
    #[serde(rename = "throwpotMode")]
    pub throwpot_mode: i32,
    /// Maximum potions per press.
    #[serde(rename = "throwpotMaxThrows")]
    pub throwpot_max_throws: i32,
    /// Minimum ticks between confirmed potion throws.
    #[serde(rename = "throwpotIntervalTicks")]
    pub throwpot_interval_ticks: i32,
    /// Require looking steeply down (75-90 deg) before throwing in any mode.
    #[serde(rename = "throwpotRequireLookDown")]
    pub throwpot_require_look_down: bool,
    #[serde(rename = "autoHealEnabled")]
    pub auto_heal_enabled: bool,
    #[serde(rename = "autoHealHealth")]
    pub auto_heal_health: i32,
    #[serde(rename = "autoHealDelayMs")]
    pub auto_heal_delay_ms: i32,
    #[serde(rename = "autoRodVerifyForcedSlot")]
    pub auto_rod_verify_forced_slot: bool,
    #[serde(rename = "autoRodHoldToExtend")]
    pub auto_rod_hold_to_extend: bool,
    /// Skip casts while pointing at an entity.
    #[serde(rename = "autoRodSkipOnEntity")]
    pub auto_rod_skip_on_entity: bool,
    /// Select the best weapon after a successful input.
    #[serde(rename = "autoRodSwitchToWeapon")]
    pub auto_rod_switch_to_weapon: bool,
    /// Estimate flight time along the current look direction.
    #[serde(rename = "autoRodAdaptiveExtension")]
    pub auto_rod_adaptive_extension: bool,
    /// Retract when the bobber hooks an entity, lands, or disappears after spawning.
    #[serde(rename = "autoRodReleaseOnHitMiss")]
    pub auto_rod_release_on_hit_miss: bool,
    /// Rod only, throwable fallback, or prefer throwables.
    #[serde(rename = "autoRodProjectileMode")]
    pub auto_rod_projectile_mode: i32,
    /// Maximum extra ticks per timed step.
    #[serde(rename = "autoRodDelayVariation")]
    pub auto_rod_delay_variation: i32,
    /// Cast delay in player ticks.
    #[serde(rename = "autoRodCastDelayTicks")]
    pub auto_rod_cast_delay_ticks: i32,
    #[serde(rename = "autoRodActionKey")]
    pub auto_rod_action_key: i32,
    #[serde(rename = "throwpotActionKey")]
    pub throwpot_action_key: i32,
    #[serde(rename = "blockInActionKey")]
    pub block_in_action_key: i32,
    #[serde(rename = "clutchActionKey")]
    pub clutch_action_key: i32,
    #[serde(rename = "autoCrystalEnabled")]
    pub auto_crystal_enabled: bool,
    #[serde(rename = "autoCrystalMinDamage")]
    pub auto_crystal_min_damage: f32,
    #[serde(rename = "autoCrystalMaxSelfDamage")]
    pub auto_crystal_max_self_damage: f32,
    #[serde(rename = "autoCrystalPlaceRange")]
    pub auto_crystal_place_range: f32,
    #[serde(rename = "autoCrystalBreakRange")]
    pub auto_crystal_break_range: f32,
    #[serde(rename = "autoCrystalDelayTicks")]
    pub auto_crystal_delay_ticks: i32,
    #[serde(rename = "autoCrystalSequential")]
    pub auto_crystal_sequential: bool,
    #[serde(rename = "autoCrystalFacePlace")]
    pub auto_crystal_face_place: bool,
    #[serde(rename = "autoCrystalAntiSuicide")]
    pub auto_crystal_anti_suicide: bool,
    #[serde(rename = "autoCrystalPlayersOnly")]
    pub auto_crystal_players_only: bool,
    #[serde(rename = "autoCrystalRotate")]
    pub auto_crystal_rotate: bool,
    /// AutoCrystal rotation mode.
    #[serde(rename = "autoCrystalRotationMode")]
    pub auto_crystal_rotation_mode: String,
    #[serde(rename = "autoCrystalMaxRotationDegrees")]
    pub auto_crystal_max_rotation_degrees: f32,
    #[serde(rename = "autoCrystalObsidianBase")]
    pub auto_crystal_obsidian_base: bool,
    #[serde(rename = "anchorAuraEnabled")]
    pub anchor_aura_enabled: bool,
    #[serde(rename = "anchorAuraTargetRange")]
    pub anchor_aura_target_range: f32,
    #[serde(rename = "anchorAuraMinDamage")]
    pub anchor_aura_min_damage: f32,
    #[serde(rename = "anchorAuraMaxSelfDamage")]
    pub anchor_aura_max_self_damage: f32,
    #[serde(rename = "anchorAuraPlaceRange")]
    pub anchor_aura_place_range: f32,
    #[serde(rename = "anchorAuraBreakRange")]
    pub anchor_aura_break_range: f32,
    #[serde(rename = "anchorAuraDelayTicks")]
    pub anchor_aura_delay_ticks: i32,
    /// Anchor Aura rotation toggle.
    #[serde(rename = "anchorAuraRotate")]
    pub anchor_aura_rotate: bool,
    /// Anchor Aura rotation mode.
    #[serde(rename = "anchorAuraRotationMode")]
    pub anchor_aura_rotation_mode: String,
    /// Anchor Aura maximum turn per tick in degrees.
    #[serde(rename = "anchorAuraMaxRotationDegrees")]
    pub anchor_aura_max_rotation_degrees: f32,
    #[serde(rename = "anchorAuraAntiSuicide")]
    pub anchor_aura_anti_suicide: bool,
    #[serde(rename = "autoToolEnabled")]
    pub auto_tool_enabled: bool,
    #[serde(rename = "autoToolSwapWeapon")]
    pub auto_tool_swap_weapon: bool,
    #[serde(rename = "autoToolInstantSwap")]
    pub auto_tool_instant_swap: bool,
    #[serde(rename = "autoToolSwapToDelay")]
    pub auto_tool_swap_to_delay: i32,
    #[serde(rename = "autoToolSwapBack")]
    pub auto_tool_swap_back: bool,
    #[serde(rename = "autoToolSwapBackDelay")]
    pub auto_tool_swap_back_delay: i32,
    #[serde(rename = "autoToolRequireMouseDown")]
    pub auto_tool_require_mouse_down: bool,
    #[serde(rename = "autoToolOnlySneaking")]
    pub auto_tool_only_sneaking: bool,
    #[serde(rename = "autoToolBedwarsMode")]
    pub auto_tool_bedwars_mode: bool,
    #[serde(rename = "antiDebuffEnabled")]
    pub anti_debuff_enabled: bool,
    #[serde(rename = "hitDelayFixEnabled")]
    pub hit_delay_fix_enabled: bool,
    #[serde(rename = "fireballWarningEnabled")]
    pub fireball_warning_enabled: bool,
    #[serde(rename = "fireballWarningBox")]
    pub fireball_warning_box: bool,
    #[serde(rename = "fireballWarning3d")]
    pub fireball_warning_3d: bool,
    #[serde(rename = "fireballWarningArrow")]
    pub fireball_warning_arrow: bool,
    #[serde(rename = "fireballWarningSound")]
    pub fireball_warning_sound: bool,
    #[serde(rename = "fastPlaceEnabled")]
    pub fast_place_enabled: bool,
    #[serde(rename = "blockInEnabled")]
    pub block_in_enabled: bool,
    #[serde(rename = "blockInDelayMs")]
    block_in_delay_ms: i32,
    #[serde(rename = "clutchEnabled")]
    pub clutch_enabled: bool,
    #[serde(rename = "clutchMinDrop")]
    pub clutch_min_drop: i32,
    #[serde(rename = "clutchAutoSelect")]
    pub clutch_auto_select: bool,
    #[serde(rename = "clutchRestoreLook")]
    pub clutch_restore_look: bool,
    #[serde(rename = "clutchDamageOnly")]
    pub clutch_damage_only: bool,
    #[serde(rename = "clutchVoidOnly")]
    pub clutch_void_only: bool,
    #[serde(rename = "clutchLethalFall")]
    pub clutch_lethal_fall: bool,
    #[serde(rename = "clutchRequireBackwards")]
    pub clutch_require_backwards: bool,
    #[serde(rename = "clutchAimSpeed")]
    pub clutch_aim_speed: i32,
    #[serde(rename = "clutchSnapbackDelayTicks")]
    pub clutch_snapback_delay_ticks: i32,
    #[serde(rename = "clutchSnapbackSpeed")]
    pub clutch_snapback_speed: i32,
    #[serde(rename = "clutchSidewaysOnly")]
    pub clutch_sideways_only: bool,
    #[serde(rename = "clutchMaxBlocks")]
    pub clutch_max_blocks: i32,
    #[serde(rename = "clutchBlockSelect")]
    pub clutch_block_select: i32,
    #[serde(rename = "clutchBlockBlacklist")]
    pub clutch_block_blacklist: String,
    #[serde(rename = "clutchRestoreSlot")]
    pub clutch_restore_slot: bool,
    #[serde(rename = "clutchSlotReturnDelayTicks")]
    pub clutch_slot_return_delay_ticks: i32,
    #[serde(rename = "noHurtCamEnabled")]
    pub no_hurt_cam_enabled: bool,
    #[serde(rename = "sprintEnabled")]
    pub sprint_enabled: bool,
    #[serde(rename = "tntTimerEnabled")]
    pub tnt_timer_enabled: bool,
    #[serde(rename = "hitParticlesEnabled")]
    pub hit_particles_enabled: bool,
    #[serde(rename = "jumpCirclesEnabled")]
    pub jump_circles_enabled: bool,
    #[serde(rename = "closestPlayerMode")]
    pub closest_player_mode: i32,
    #[serde(rename = "hitParticleShape")]
    pub hit_particle_shape: i32,
    #[serde(rename = "hitParticleCount")]
    pub hit_particle_count: i32,
    #[serde(rename = "jumpCircleRadius")]
    pub jump_circle_radius: i32,
    #[serde(rename = "trajectoryGlow")]
    pub trajectory_glow: i32,
    #[serde(rename = "closestPlayerPortrait")]
    pub closest_player_portrait: bool,
    #[serde(rename = "tntTimerPulse")]
    pub tnt_timer_pulse: bool,
    #[serde(rename = "wTapEnabled")]
    pub wtap_enabled: bool,
    #[serde(rename = "wTapMode")]
    pub wtap_mode: i32,
    #[serde(rename = "wTapChance")]
    pub wtap_chance: i32,
    #[serde(rename = "wTapDelayTicks")]
    pub wtap_delay_ticks: i32,
    #[serde(rename = "wTapHoldTicks")]
    pub wtap_hold_ticks: i32,
    #[serde(rename = "wTapCooldownTicks")]
    pub wtap_cooldown_ticks: i32,
    #[serde(rename = "wTapOnlyOnGround")]
    pub wtap_only_on_ground: bool,
    #[serde(rename = "wTapPlayersOnly")]
    pub wtap_players_only: bool,
    #[serde(rename = "wTapRequireWeapon")]
    pub wtap_require_weapon: bool,
    #[serde(rename = "jumpResetEnabled")]
    pub jump_reset_enabled: bool,
    #[serde(rename = "hitSelectEnabled")]
    pub hit_select_enabled: bool,
    #[serde(rename = "trajectoriesEnabled")]
    pub trajectories_enabled: bool,
    #[serde(rename = "murderMysteryEnabled")]
    pub murder_mystery_enabled: bool,
    #[serde(rename = "breakProgressEnabled")]
    pub break_progress_enabled: bool,
    #[serde(rename = "radarEnabled")]
    pub radar_enabled: bool,
    #[serde(rename = "playerEspEnabled")]
    pub player_esp_enabled: bool,
    #[serde(rename = "pointersEnabled")]
    pub pointers_enabled: bool,
    #[serde(rename = "fullbrightEnabled")]
    pub fullbright_enabled: bool,
    #[serde(rename = "noJumpDelayEnabled")]
    pub no_jump_delay_enabled: bool,
    #[serde(rename = "freecamEnabled")]
    pub freecam_enabled: bool,
    #[serde(rename = "freecamSpeed")]
    pub freecam_speed: f32,
    #[serde(rename = "freecamStaySneaking")]
    pub freecam_stay_sneaking: bool,
    #[serde(rename = "freecamDisableOnDamage")]
    pub freecam_disable_on_damage: bool,
    #[serde(rename = "freecamAllowInteract")]
    pub freecam_allow_interact: bool,
    #[serde(rename = "freecamShowBody")]
    pub freecam_show_body: bool,
    #[serde(rename = "baseFinderEnabled")]
    pub base_finder_enabled: bool,
    #[serde(rename = "baseFinderRange")]
    pub base_finder_range: i32,
    #[serde(rename = "baseFinderMinScore")]
    pub base_finder_min_score: i32,
    #[serde(rename = "baseFinderMinSpawnDist")]
    pub base_finder_min_spawn_dist: i32,
    #[serde(rename = "baseFinderIgnoreNatural")]
    pub base_finder_ignore_natural: bool,
    #[serde(rename = "baseFinderColumns")]
    pub base_finder_columns: bool,
    #[serde(rename = "baseFinderTracers")]
    pub base_finder_tracers: bool,
    #[serde(rename = "baseFinderHud")]
    pub base_finder_hud: bool,
    #[serde(rename = "baseFinderNotify")]
    pub base_finder_notify: bool,
    #[serde(rename = "baseFinderSaveLog")]
    pub base_finder_save_log: bool,
    #[serde(rename = "baseFinderEntities")]
    pub base_finder_entities: bool,
    #[serde(rename = "baseFinderTunnels")]
    pub base_finder_tunnels: bool,
    #[serde(rename = "baseFinderPersist")]
    pub base_finder_persist: bool,
    #[serde(rename = "baseFinderSectionClues")]
    pub base_finder_section_clues: bool,
    #[serde(rename = "baseFinderLightScan")]
    pub base_finder_light_scan: bool,
    #[serde(rename = "baseFinderGrowthClues")]
    pub base_finder_growth_clues: bool,
    #[serde(rename = "baseFinderInspectCard")]
    pub base_finder_inspect_card: bool,
    #[serde(rename = "baseFinderAutoRtp")]
    pub base_finder_auto_rtp: bool,
    #[serde(rename = "baseFinderRtpDelaySec")]
    pub base_finder_rtp_delay_sec: i32,
    #[serde(rename = "mascotsEnabled")]
    pub mascots_enabled: bool,
    #[serde(rename = "mascotAoko")]
    pub mascot_aoko: bool,
    #[serde(rename = "mascotAlice")]
    pub mascot_alice: bool,
    #[serde(rename = "mascotSize")]
    pub mascot_size: i32,
    #[serde(rename = "jumpResetChance")]
    pub jump_reset_chance: i32,
    #[serde(rename = "jumpResetRandomize")]
    pub jump_reset_randomize: bool,
    #[serde(rename = "jumpResetDelayTicks")]
    pub jump_reset_delay_ticks: i32,
    #[serde(rename = "jumpResetHoldMs")]
    pub jump_reset_hold_ms: i32,
    #[serde(rename = "jumpResetCooldownTicks")]
    pub jump_reset_cooldown_ticks: i32,
    #[serde(rename = "jumpResetRequireForward")]
    pub jump_reset_require_forward: bool,
    #[serde(rename = "jumpResetRequireSprinting")]
    pub jump_reset_require_sprinting: bool,
    #[serde(rename = "jumpResetRequireTarget")]
    pub jump_reset_require_target: bool,
    #[serde(rename = "jumpResetRequireWeapon")]
    pub jump_reset_require_weapon: bool,
    #[serde(rename = "jumpResetRequireMouse")]
    pub jump_reset_require_mouse: bool,
    #[serde(rename = "jumpResetRequireKnockback")]
    pub jump_reset_require_knockback: bool,
    #[serde(rename = "hudLayout")]
    pub hud_layout: Option<BTreeMap<String, HudElementLayoutValue>>,
    #[serde(rename = "moduleKeys")]
    pub module_keys: BTreeMap<String, i32>,
    #[serde(rename = "theme")]
    pub theme: String,

    // Cascading / clamped properties, reached through accessors.
    #[serde(rename = "randomizationMode")]
    randomization_mode: ClickRandomizationMode,
    #[serde(rename = "jitterEnabled")]
    jitter_enabled: bool,
    #[serde(rename = "chestStealerMenuCheck")]
    chest_stealer_menu_check: bool,
    #[serde(rename = "chestStealerTitleCheck")]
    chest_stealer_title_check: bool,
    #[serde(rename = "chestStealerCustomItemsCheck")]
    chest_stealer_custom_items_check: bool,
    #[serde(rename = "chestStealerPhysicalCheck")]
    chest_stealer_physical_check: bool,
    #[serde(rename = "autoRodSlotMode")]
    auto_rod_slot_mode: i32,
    #[serde(rename = "autoRodExtensionTicks")]
    auto_rod_extension_ticks: i32,
    #[serde(skip)]
    pub has_explicit_randomization_mode: bool,
    #[serde(skip)]
    pub has_explicit_sub_checks: bool,

    /// Top-level keys this build does not know, written back unchanged by
    /// [`to_profile_json`].
    ///
    /// A profile written by a newer build, or edited by hand, can carry keys this schema has
    /// no field for. They are kept out of the profile's own behaviour and out of every
    /// payload, and only travel: read from the document, written to the next document, so
    /// saving a config here does not delete them. [`SCHEMA_VERSION_KEY`] is not one of them —
    /// it is written from [`PROFILE_SCHEMA_VERSION`] on every save.
    #[serde(flatten)]
    pub unknown_keys: BTreeMap<String, Value>,
}

/// The managed default module-key map: every keybindable module at key 0.
#[must_use]
pub fn default_module_keys() -> BTreeMap<String, i32> {
    MODULE_KEY_DEFAULTS
        .iter()
        .map(|(id, key)| ((*id).to_owned(), *key))
        .collect()
}

/// Module ids the profile carries a bind for, in the managed declaration order.
pub const MODULE_KEY_DEFAULTS: [(&str, i32); 55] = [
    ("autoclicker", 0),
    ("rightclick", 0),
    ("aimassist", 0),
    ("triggerbot", 0),
    ("killaura", 0),
    ("speedbridge", 0),
    ("gtbhelper", 0),
    ("pixelpartyassist", 0),
    ("nametags", 0),
    ("nickhider", 0),
    ("closestplayer", 0),
    ("fightstatus", 0),
    ("chestesp", 0),
    ("cheststealer", 0),
    ("refill", 0),
    ("blockesp", 0),
    ("bedplates", 0),
    ("backtrack", 0),
    ("reach", 0),
    ("velocity", 0),
    ("autototem", 0),
    ("autorod", 0),
    ("automace", 0),
    ("throwpot", 0),
    ("autoheal", 0),
    ("autotool", 0),
    ("autocrystal", 0),
    ("anchoraura", 0),
    ("blockin", 0),
    ("clutch", 0),
    ("antidebuff", 0),
    ("hitdelayfix", 0),
    ("fireballwarning", 0),
    ("fastplace", 0),
    ("nohurtcam", 0),
    ("sprint", 0),
    ("tnttimer", 0),
    ("hitparticles", 0),
    ("jumpcircles", 0),
    ("wtap", 0),
    ("jumpreset", 0),
    ("hitselect", 0),
    ("trajectories", 0),
    ("murdermystery", 0),
    ("breakprogress", 0),
    ("radar", 0),
    ("playeresp", 0),
    ("pointers", 0),
    ("fullbright", 0),
    ("nojumpdelay", 0),
    ("freecam", 0),
    ("basefinder", 0),
    ("mascots", 0),
    ("panic", 0),
    ("hudeditor", 0),
];

impl Default for Profile {
    fn default() -> Self {
        Self {
            name: "Default".to_owned(),
            gui_theme: "Sundown".to_owned(),
            module_list_style: "Default".to_owned(),
            module_list_effects: false,
            show_logo: true,
            dev_mode: false,
            discord_rpc_enabled: true,
            is_armed: false,
            min_cps: 8.0,
            max_cps: 12.0,
            left_click_enabled: true,
            right_click_enabled: false,
            right_min_cps: 10.0,
            right_max_cps: 14.0,
            right_click_only_block: false,
            break_blocks_enabled: false,
            click_in_chests: false,
            aim_assist_enabled: false,
            aim_assist_fov: 30.0,
            aim_assist_range: 4.5,
            aim_assist_strength: 40,
            aim_assist_priority: 0,
            aim_assist_area: 0,
            aim_assist_switch_delay_ms: 0,
            aim_assist_ignore_teams: false,
            aim_assist_ignore_invisible: false,
            aim_assist_visible_only: false,
            aim_assist_ignore_friends: false,
            friends: Vec::new(),
            aim_assist_remember: false,
            aim_assist_reset: 0,
            aim_assist_memory: AimMemory::default(),
            aim_assist_advanced: false,
            aim_assist_learning: true,
            aim_assist_influence: 65,
            aim_assist_vertical: 70,
            triggerbot_enabled: false,
            triggerbot_only_crosshair: true,
            triggerbot_only_if_can_attack: true,
            triggerbot_cooldown_threshold: 92,
            triggerbot_hit_chance: 100,
            triggerbot_require_click: true,
            triggerbot_cooldown_aware: false,
            triggerbot_min_cooldown_scale: 90,
            triggerbot_only_crit: false,
            triggerbot_reaction_jitter_ms: 0,
            kill_aura_enabled: false,
            kill_aura_settings: KillAuraSettings::default(),
            kill_aura_range: 3.0,
            kill_aura_aim_range: 3.5,
            kill_aura_min_turn_speed: 10.0,
            kill_aura_max_turn_speed: 20.0,
            kill_aura_target_mode: "switch".to_owned(),
            kill_aura_switch_delay_ms: 350,
            kill_aura_randomization: 18,
            kill_aura_click_mode: "normal".to_owned(),
            kill_aura_min_cps: 14.0,
            kill_aura_max_cps: 14.0,
            kill_aura_fov: 360,
            kill_aura_rot_mode: "silent".to_owned(),
            kill_aura_require_press: false,
            kill_aura_weapons_only: true,
            speed_bridge_enabled: false,
            speed_bridge_block_only: true,
            speed_bridge_delay_ms: 85,
            speed_bridge_holding_shift_only: true,
            speed_bridge_looking_down_only: true,
            gtb_helper_enabled: false,
            pixel_party_assist_enabled: false,
            pixel_party_scan_radius: 28,
            pixel_party_auto_look_enabled: false,
            pixel_party_auto_walk_enabled: false,
            nametags_enabled: false,
            nick_hider_enabled: false,
            nick_hider_alias: String::new(),
            show_module_list: true,
            notifications_enabled: true,
            notifications_level: "important".to_owned(),
            closest_player_info_enabled: false,
            fight_status_enabled: false,
            nametag_show_health: true,
            nametag_show_armor: true,
            nametag_show_held_item: true,
            nametag_hide_vanilla: false,
            nametag_opacity: 100,
            nametag_range: 4,
            chest_esp_enabled: false,
            chest_esp_range: 4,
            chest_stealer_enabled: false,
            chest_stealer_delay_ms: 120,
            refill_enabled: false,
            refill_delay_ms: 120,
            block_esp_enabled: false,
            block_esp_boxes: true,
            block_esp_3d: false,
            chest_esp_3d: false,
            player_esp_3d: false,
            block_esp_tracers: false,
            block_esp_hud: true,
            block_esp_max_count: 64,
            block_esp_range: 4,
            block_esp_targets: BlockEspTargetData::build_defaults(),
            bed_plates_enabled: false,
            bed_plates_show_distance: true,
            bed_plates_range: 4,
            backtrack_enabled: false,
            backtrack_delay_ms: 120,
            backtrack_min_range: 2.0,
            backtrack_max_range: 4.5,
            backtrack_cooldown_ms: 250,
            backtrack_retreat_only: true,
            backtrack_release_on_hit: true,
            backtrack_weapon_only: false,
            backtrack_show_position: true,
            reach_enabled: false,
            reach_min: 3.0,
            reach_max: 3.0,
            reach_chance: 100,
            reach_chance_mode: 0,
            reach_only_while_sprinting: false,
            reach_disable_in_water: false,
            reach_vertical_check: false,
            velocity_enabled: false,
            velocity_horizontal: 100,
            velocity_vertical: 100,
            velocity_chance: 100,
            auto_totem_enabled: false,
            auto_totem_mode: 0,
            auto_totem_health: 10,
            auto_totem_elytra: true,
            auto_totem_delay: 0,
            auto_totem_behavior_mode: 0,
            auto_totem_prediction: false,
            auto_totem_prediction_margin: 4,
            auto_totem_offhand_mode: 0,
            auto_totem_refill: false,
            auto_mace_enabled: false,
            auto_mace_min_fall_distance: 15,
            auto_mace_only_with_mace: true,
            auto_mace_cooldown_aware: true,
            auto_mace_min_cooldown_scale: 90,
            auto_mace_once_per_fall: true,
            auto_rod_enabled: false,
            throwpot_enabled: false,
            throwpot_mode: 1,
            throwpot_max_throws: 9,
            throwpot_interval_ticks: 4,
            throwpot_require_look_down: false,
            auto_heal_enabled: false,
            auto_heal_health: 17,
            auto_heal_delay_ms: 500,
            auto_rod_verify_forced_slot: true,
            auto_rod_hold_to_extend: false,
            auto_rod_skip_on_entity: false,
            auto_rod_switch_to_weapon: false,
            auto_rod_adaptive_extension: false,
            auto_rod_release_on_hit_miss: false,
            auto_rod_projectile_mode: 0,
            auto_rod_delay_variation: 0,
            auto_rod_cast_delay_ticks: 2,
            auto_rod_action_key: 0,
            throwpot_action_key: 0,
            block_in_action_key: 0,
            clutch_action_key: 0,
            auto_crystal_enabled: false,
            auto_crystal_min_damage: 6.0,
            auto_crystal_max_self_damage: 6.0,
            auto_crystal_place_range: 4.5,
            auto_crystal_break_range: 4.5,
            auto_crystal_delay_ticks: 2,
            auto_crystal_sequential: false,
            auto_crystal_face_place: false,
            auto_crystal_anti_suicide: true,
            auto_crystal_players_only: true,
            auto_crystal_rotate: true,
            auto_crystal_rotation_mode: "silent".to_owned(),
            auto_crystal_max_rotation_degrees: 180.0,
            auto_crystal_obsidian_base: true,
            anchor_aura_enabled: false,
            anchor_aura_target_range: 10.0,
            anchor_aura_min_damage: 6.0,
            anchor_aura_max_self_damage: 6.0,
            anchor_aura_place_range: 4.5,
            anchor_aura_break_range: 4.5,
            anchor_aura_delay_ticks: 2,
            anchor_aura_rotate: true,
            anchor_aura_rotation_mode: "silent".to_owned(),
            anchor_aura_max_rotation_degrees: 180.0,
            anchor_aura_anti_suicide: true,
            auto_tool_enabled: false,
            auto_tool_swap_weapon: true,
            auto_tool_instant_swap: true,
            auto_tool_swap_to_delay: 50,
            auto_tool_swap_back: false,
            auto_tool_swap_back_delay: 350,
            auto_tool_require_mouse_down: true,
            auto_tool_only_sneaking: false,
            auto_tool_bedwars_mode: true,
            anti_debuff_enabled: false,
            hit_delay_fix_enabled: false,
            fireball_warning_enabled: false,
            fireball_warning_box: true,
            fireball_warning_3d: false,
            fireball_warning_arrow: true,
            fireball_warning_sound: true,
            fast_place_enabled: false,
            block_in_enabled: false,
            block_in_delay_ms: 200,
            clutch_enabled: false,
            clutch_min_drop: 3,
            clutch_auto_select: true,
            clutch_restore_look: true,
            clutch_damage_only: false,
            clutch_void_only: false,
            clutch_lethal_fall: false,
            clutch_require_backwards: false,
            clutch_aim_speed: 90,
            clutch_snapback_delay_ticks: 0,
            clutch_snapback_speed: 180,
            clutch_sideways_only: false,
            clutch_max_blocks: 1,
            clutch_block_select: 0,
            clutch_block_blacklist: String::new(),
            clutch_restore_slot: true,
            clutch_slot_return_delay_ticks: 0,
            no_hurt_cam_enabled: false,
            sprint_enabled: false,
            tnt_timer_enabled: false,
            hit_particles_enabled: false,
            jump_circles_enabled: false,
            closest_player_mode: 0,
            hit_particle_shape: 0,
            hit_particle_count: 14,
            jump_circle_radius: 2,
            trajectory_glow: 65,
            closest_player_portrait: true,
            tnt_timer_pulse: true,
            wtap_enabled: false,
            wtap_mode: 0,
            wtap_chance: 100,
            wtap_delay_ticks: 0,
            wtap_hold_ticks: 2,
            wtap_cooldown_ticks: 0,
            wtap_only_on_ground: false,
            wtap_players_only: true,
            wtap_require_weapon: false,
            jump_reset_enabled: false,
            jump_reset_randomize: true,
            hit_select_enabled: false,
            trajectories_enabled: false,
            murder_mystery_enabled: false,
            break_progress_enabled: false,
            radar_enabled: false,
            player_esp_enabled: false,
            pointers_enabled: false,
            fullbright_enabled: false,
            no_jump_delay_enabled: false,
            freecam_enabled: false,
            freecam_speed: 1.0,
            freecam_stay_sneaking: true,
            freecam_disable_on_damage: true,
            freecam_allow_interact: false,
            freecam_show_body: true,
            base_finder_enabled: false,
            base_finder_range: 8,
            base_finder_min_score: 6,
            base_finder_min_spawn_dist: 0,
            base_finder_ignore_natural: true,
            base_finder_columns: true,
            base_finder_tracers: true,
            base_finder_hud: true,
            base_finder_notify: true,
            base_finder_save_log: false,
            base_finder_entities: true,
            base_finder_tunnels: false,
            base_finder_persist: true,
            base_finder_section_clues: true,
            base_finder_light_scan: true,
            base_finder_growth_clues: false,
            base_finder_inspect_card: true,
            base_finder_auto_rtp: false,
            base_finder_rtp_delay_sec: 20,
            mascots_enabled: false,
            mascot_aoko: true,
            mascot_alice: true,
            mascot_size: 2,
            jump_reset_chance: 80,
            jump_reset_delay_ticks: 0,
            jump_reset_hold_ms: 70,
            jump_reset_cooldown_ticks: 0,
            jump_reset_require_forward: true,
            jump_reset_require_sprinting: false,
            jump_reset_require_target: false,
            jump_reset_require_weapon: false,
            jump_reset_require_mouse: false,
            jump_reset_require_knockback: true,
            hud_layout: None,
            module_keys: default_module_keys(),
            theme: "Slate".to_owned(),
            randomization_mode: ClickRandomizationMode::Medium,
            jitter_enabled: true,
            chest_stealer_menu_check: true,
            chest_stealer_title_check: true,
            chest_stealer_custom_items_check: true,
            chest_stealer_physical_check: true,
            auto_rod_slot_mode: 0,
            auto_rod_extension_ticks: 4,
            has_explicit_randomization_mode: false,
            has_explicit_sub_checks: false,
            unknown_keys: BTreeMap::new(),
        }
    }
}

impl Profile {
    /// Finite, ordered Backtrack bounds for both saved profiles and bridge updates.
    #[must_use]
    pub fn backtrack_range(&self) -> (f32, f32) {
        let min = if self.backtrack_min_range.is_finite() {
            self.backtrack_min_range.clamp(0.0, 6.0)
        } else {
            2.0
        };
        let max = if self.backtrack_max_range.is_finite() {
            self.backtrack_max_range.clamp(1.0, 6.0)
        } else {
            4.5
        };
        (min, max.max(min))
    }

    /// The bind already holding `vk`, as `module:<id>` or `action:<name>`.
    ///
    /// The managed rule, in one place: `InputHooks.SetAutoRodActionKey` (`:136-145`) and
    /// `SetThrowpotActionKey` (`:147-156`) refuse a key that is already a module bind, and the
    /// module binder refuses a key an action holds. Block In obeys the same rule as the third
    /// action bind. Both hosts ask this rather than each carrying half the rule — a key bound
    /// twice dispatches the first match and leaves the other control looking broken, which is
    /// the defect the managed check existed to prevent.
    ///
    /// `0` is "unbound" in every bind table, so it never owns anything. Two modules on one key
    /// is reported by id, sorted, so the message is stable.
    #[must_use]
    pub fn keybind_owner(&self, vk: i32) -> Option<String> {
        if vk <= 0 {
            return None;
        }
        if self.auto_rod_action_key == vk {
            return Some("action:autoRod".to_owned());
        }
        if self.throwpot_action_key == vk {
            return Some("action:throwpot".to_owned());
        }
        if self.block_in_action_key == vk {
            return Some("action:blockIn".to_owned());
        }
        if self.clutch_action_key == vk {
            return Some("action:clutch".to_owned());
        }
        let mut owners: Vec<&str> = self
            .module_keys
            .iter()
            .filter(|(_, code)| **code == vk)
            .map(|(id, _)| id.as_str())
            .collect();
        owners.sort_unstable();
        owners.first().map(|id| format!("module:{id}"))
    }

    /// Click randomisation mode actually applied.
    #[must_use]
    pub fn randomization_mode(&self) -> ClickRandomizationMode {
        self.randomization_mode
    }

    /// Sets the mode and marks it explicit, so `jitterEnabled` stops deriving it.
    pub fn set_randomization_mode(&mut self, mode: ClickRandomizationMode) -> bool {
        self.has_explicit_randomization_mode = true;
        if self.randomization_mode == mode {
            return false;
        }
        self.randomization_mode = mode;
        true
    }

    #[must_use]
    pub fn jitter_enabled(&self) -> bool {
        self.jitter_enabled
    }

    /// Setting jitter derives the randomisation mode (Medium/Basic) unless the
    /// mode was set explicitly.
    pub fn set_jitter_enabled(&mut self, value: bool) -> bool {
        self.jitter_enabled = value;
        if !self.has_explicit_randomization_mode {
            self.randomization_mode = if value {
                ClickRandomizationMode::Medium
            } else {
                ClickRandomizationMode::Basic
            };
        }
        true
    }

    #[must_use]
    pub fn chest_stealer_menu_check(&self) -> bool {
        self.chest_stealer_menu_check
    }

    /// The legacy single flag: setting it cascades to the three sub-checks unless
    /// one was set explicitly.
    pub fn set_chest_stealer_menu_check(&mut self, value: bool) -> bool {
        self.chest_stealer_menu_check = value;
        if !self.has_explicit_sub_checks {
            self.chest_stealer_title_check = value;
            self.chest_stealer_custom_items_check = value;
            self.chest_stealer_physical_check = value;
        }
        true
    }

    #[must_use]
    pub fn chest_stealer_title_check(&self) -> bool {
        self.chest_stealer_title_check
    }

    pub fn set_chest_stealer_title_check(&mut self, value: bool) -> bool {
        self.chest_stealer_title_check = value;
        self.has_explicit_sub_checks = true;
        true
    }

    #[must_use]
    pub fn chest_stealer_custom_items_check(&self) -> bool {
        self.chest_stealer_custom_items_check
    }

    pub fn set_chest_stealer_custom_items_check(&mut self, value: bool) -> bool {
        self.chest_stealer_custom_items_check = value;
        self.has_explicit_sub_checks = true;
        true
    }

    #[must_use]
    pub fn chest_stealer_physical_check(&self) -> bool {
        self.chest_stealer_physical_check
    }

    pub fn set_chest_stealer_physical_check(&mut self, value: bool) -> bool {
        self.chest_stealer_physical_check = value;
        self.has_explicit_sub_checks = true;
        true
    }

    /// Clears the dedicated Auto Rod, Throwpot and Block In action binds when they collide
    /// with a general module bind.
    ///
    /// Mirrors the ordering in `Profile.ApplyTo`: the general module binds are
    /// applied first and win, so a dedicated bind that duplicates any module bind is
    /// refused and the stored value reset to `0`. The general bind is always
    /// preserved. A zero or negative action key never collides, which is also why the
    /// fresh profile state is a no-op here.
    ///
    /// The app layer calls this once, right after it has applied `module_keys` and
    /// the three action binds; loading a document does not normalise it, so a profile
    /// file round-trips as stored.
    ///
    /// Returns whether anything changed.
    pub fn normalize_action_binds(&mut self) -> bool {
        let collides = |key: i32, module_keys: &BTreeMap<String, i32>| {
            key > 0 && module_keys.values().any(|value| *value == key)
        };

        let mut changed = false;
        if collides(self.auto_rod_action_key, &self.module_keys) {
            self.auto_rod_action_key = 0;
            changed = true;
        }
        if collides(self.throwpot_action_key, &self.module_keys) {
            self.throwpot_action_key = 0;
            changed = true;
        }
        if collides(self.block_in_action_key, &self.module_keys) {
            self.block_in_action_key = 0;
            changed = true;
        }
        if collides(self.clutch_action_key, &self.module_keys) {
            self.clutch_action_key = 0;
            changed = true;
        }
        changed
    }

    /// Whether a dedicated action bind currently collides with a module bind.
    #[must_use]
    pub fn has_action_bind_collision(&self) -> bool {
        let collides = |key: i32| key > 0 && self.module_keys.values().any(|value| *value == key);
        collides(self.auto_rod_action_key)
            || collides(self.throwpot_action_key)
            || collides(self.block_in_action_key)
            || collides(self.clutch_action_key)
    }

    /// Minimum fall distance in tenths of a block, clamped to 0..=500.
    #[must_use]
    pub fn auto_mace_min_fall_distance(&self) -> i32 {
        self.auto_mace_min_fall_distance
    }
    /// Update the minimum fall distance.
    pub fn set_auto_mace_min_fall_distance(&mut self, value: i32) -> bool {
        let value = value.clamp(0, 500);
        if self.auto_mace_min_fall_distance == value {
            return false;
        }
        self.auto_mace_min_fall_distance = value;
        true
    }
    /// Minimum attack cooldown percentage, clamped to 0..=100.
    #[must_use]
    pub fn auto_mace_min_cooldown_scale(&self) -> i32 {
        self.auto_mace_min_cooldown_scale
    }
    /// Update the minimum cooldown percentage.
    pub fn set_auto_mace_min_cooldown_scale(&mut self, value: i32) -> bool {
        let value = value.clamp(0, 100);
        if self.auto_mace_min_cooldown_scale == value {
            return false;
        }
        self.auto_mace_min_cooldown_scale = value;
        true
    }

    /// Block-In placement delay, clamped to 0..=1000 ms.
    #[must_use]
    pub fn block_in_delay_ms(&self) -> i32 {
        self.block_in_delay_ms.clamp(0, 1000)
    }

    pub fn set_block_in_delay_ms(&mut self, value: i32) -> bool {
        let clamped = value.clamp(0, 1000);
        if self.block_in_delay_ms == clamped {
            return false;
        }
        self.block_in_delay_ms = clamped;
        true
    }

    /// Forced Auto Rod slot, clamped to `[0, 9]`.
    #[must_use]
    pub fn auto_rod_slot_mode(&self) -> i32 {
        self.auto_rod_slot_mode
    }

    pub fn set_auto_rod_slot_mode(&mut self, value: i32) -> bool {
        let clamped = value.clamp(0, 9);
        if self.auto_rod_slot_mode == clamped {
            return false;
        }
        self.auto_rod_slot_mode = clamped;
        true
    }

    /// Extra Auto Rod hold ticks, clamped to `[1, 40]`.
    #[must_use]
    pub fn auto_rod_extension_ticks(&self) -> i32 {
        self.auto_rod_extension_ticks
    }

    pub fn set_auto_rod_extension_ticks(&mut self, value: i32) -> bool {
        let clamped = value.clamp(1, 40);
        if self.auto_rod_extension_ticks == clamped {
            return false;
        }
        self.auto_rod_extension_ticks = clamped;
        true
    }

    /// AutoTotem v2 spike margin, clamped to `[0, 20]`.
    ///
    /// The same triple is applied by the modern bridge
    /// (`McInjector/src/main/cpp/bridge_261.cpp`, `ParseConfig`) and declared by the
    /// settings card (`ui/src/data/settings.ts`). Changing one means changing all
    /// three, which is why the range lives here as code and not in the UI alone.
    #[must_use]
    pub fn auto_totem_prediction_margin(&self) -> i32 {
        self.auto_totem_prediction_margin.clamp(0, 20)
    }

    /// AutoTotem v2 offhand mode, clamped to `[0, 1]`.
    #[must_use]
    pub fn auto_totem_offhand_mode(&self) -> i32 {
        self.auto_totem_offhand_mode.clamp(0, 1)
    }

    /// Triggerbot v2 minimum attack strength scale x100, clamped to `[10, 100]`.
    #[must_use]
    pub fn triggerbot_min_cooldown_scale(&self) -> i32 {
        self.triggerbot_min_cooldown_scale.clamp(10, 100)
    }

    /// Triggerbot v2 reaction jitter, clamped to `[0, 250]` ms.
    #[must_use]
    pub fn triggerbot_reaction_jitter_ms(&self) -> i32 {
        self.triggerbot_reaction_jitter_ms.clamp(0, 250)
    }

    /// The HUD layout stored in the profile, rebuilt through the clamp rules.
    ///
    /// A profile that predates `hudLayout` yields canonical defaults.
    #[must_use]
    pub fn to_hud_layout(&self) -> HudLayout {
        let Some(stored) = &self.hud_layout else {
            return HudLayout::new();
        };

        let mut json = serde_json::Map::with_capacity(stored.len());
        for (id, value) in stored {
            let mut element = serde_json::Map::with_capacity(3);
            element.insert("x".to_owned(), Value::from(value.x));
            element.insert("y".to_owned(), Value::from(value.y));
            element.insert("scale".to_owned(), Value::from(value.scale));
            json.insert(id.clone(), Value::Object(element));
        }

        HudLayout::from_json(&Value::Object(json))
    }

    /// The stored form of a live layout: all seven element ids.
    #[must_use]
    pub fn hud_layout_map(layout: &HudLayout) -> BTreeMap<String, HudElementLayoutValue> {
        KNOWN_ELEMENT_IDS
            .iter()
            .map(|id| {
                let element = layout.get(id);
                (
                    (*id).to_owned(),
                    HudElementLayoutValue {
                        x: element.x,
                        y: element.y,
                        scale: element.scale,
                        unknown: BTreeMap::new(),
                    },
                )
            })
            .collect()
    }
}

/// Deserialisation shim: every field optional so a profile written by an older or
/// newer build still loads. Present values are applied exactly as the managed
/// property setters would.
///
/// Built key by key by [`ProfileWire::from_root`], which is what keeps one malformed
/// value to one field instead of the whole document.
struct ProfileWire {
    name: Option<String>,
    gui_theme: Option<String>,
    module_list_style: Option<String>,
    module_list_effects: Option<bool>,
    show_logo: Option<bool>,
    dev_mode: Option<bool>,
    discord_rpc_enabled: Option<bool>,
    is_armed: Option<bool>,
    min_cps: Option<f32>,
    max_cps: Option<f32>,
    left_click_enabled: Option<bool>,
    right_click_enabled: Option<bool>,
    right_min_cps: Option<f32>,
    right_max_cps: Option<f32>,
    right_click_only_block: Option<bool>,
    break_blocks_enabled: Option<bool>,
    click_in_chests: Option<bool>,
    aim_assist_enabled: Option<bool>,
    aim_assist_fov: Option<f32>,
    aim_assist_range: Option<f32>,
    aim_assist_strength: Option<i32>,
    aim_assist_priority: Option<i32>,
    aim_assist_area: Option<i32>,
    aim_assist_switch_delay_ms: Option<i32>,
    aim_assist_ignore_teams: Option<bool>,
    aim_assist_ignore_invisible: Option<bool>,
    aim_assist_visible_only: Option<bool>,
    aim_assist_ignore_friends: Option<bool>,
    friends: Option<Vec<String>>,
    aim_assist_remember: Option<bool>,
    aim_assist_reset: Option<u32>,
    aim_assist_memory: Option<AimMemory>,
    aim_assist_advanced: Option<bool>,
    aim_assist_learning: Option<bool>,
    aim_assist_influence: Option<i32>,
    aim_assist_vertical: Option<i32>,
    triggerbot_enabled: Option<bool>,
    triggerbot_only_crosshair: Option<bool>,
    triggerbot_only_if_can_attack: Option<bool>,
    triggerbot_cooldown_threshold: Option<i32>,
    triggerbot_hit_chance: Option<i32>,
    triggerbot_require_click: Option<bool>,
    triggerbot_cooldown_aware: Option<bool>,
    triggerbot_min_cooldown_scale: Option<i32>,
    triggerbot_only_crit: Option<bool>,
    triggerbot_reaction_jitter_ms: Option<i32>,
    kill_aura_enabled: Option<bool>,
    kill_aura_settings: Option<KillAuraSettings>,
    kill_aura_range: Option<f32>,
    kill_aura_aim_range: Option<f32>,
    kill_aura_min_turn_speed: Option<f32>,
    kill_aura_max_turn_speed: Option<f32>,
    kill_aura_target_mode: Option<String>,
    kill_aura_switch_delay_ms: Option<i32>,
    kill_aura_randomization: Option<i32>,
    kill_aura_click_mode: Option<String>,
    kill_aura_min_cps: Option<f32>,
    kill_aura_max_cps: Option<f32>,
    kill_aura_fov: Option<i32>,
    kill_aura_rot_mode: Option<String>,
    kill_aura_require_press: Option<bool>,
    kill_aura_weapons_only: Option<bool>,
    speed_bridge_enabled: Option<bool>,
    speed_bridge_block_only: Option<bool>,
    speed_bridge_delay_ms: Option<i32>,
    speed_bridge_holding_shift_only: Option<bool>,
    speed_bridge_looking_down_only: Option<bool>,
    gtb_helper_enabled: Option<bool>,
    pixel_party_assist_enabled: Option<bool>,
    pixel_party_scan_radius: Option<i32>,
    pixel_party_auto_look_enabled: Option<bool>,
    pixel_party_auto_walk_enabled: Option<bool>,
    nametags_enabled: Option<bool>,
    nick_hider_enabled: Option<bool>,
    nick_hider_alias: Option<String>,
    show_module_list: Option<bool>,
    notifications_enabled: Option<bool>,
    notifications_level: Option<String>,
    closest_player_info_enabled: Option<bool>,
    fight_status_enabled: Option<bool>,
    nametag_show_health: Option<bool>,
    nametag_show_armor: Option<bool>,
    nametag_show_held_item: Option<bool>,
    nametag_hide_vanilla: Option<bool>,
    nametag_opacity: Option<i32>,
    nametag_range: Option<i32>,
    chest_esp_enabled: Option<bool>,
    chest_esp_range: Option<i32>,
    chest_stealer_enabled: Option<bool>,
    chest_stealer_delay_ms: Option<i32>,
    refill_enabled: Option<bool>,
    refill_delay_ms: Option<i32>,
    block_esp_enabled: Option<bool>,
    block_esp_boxes: Option<bool>,
    block_esp_3d: Option<bool>,
    chest_esp_3d: Option<bool>,
    player_esp_3d: Option<bool>,
    block_esp_tracers: Option<bool>,
    block_esp_hud: Option<bool>,
    block_esp_max_count: Option<i32>,
    block_esp_range: Option<i32>,
    block_esp_targets: Option<Vec<BlockEspTargetData>>,
    bed_plates_enabled: Option<bool>,
    bed_plates_show_distance: Option<bool>,
    bed_plates_range: Option<i32>,
    backtrack_enabled: Option<bool>,
    backtrack_delay_ms: Option<i32>,
    backtrack_min_range: Option<f32>,
    backtrack_max_range: Option<f32>,
    backtrack_cooldown_ms: Option<i32>,
    backtrack_retreat_only: Option<bool>,
    backtrack_release_on_hit: Option<bool>,
    backtrack_weapon_only: Option<bool>,
    backtrack_show_position: Option<bool>,
    reach_enabled: Option<bool>,
    reach_min: Option<f32>,
    reach_max: Option<f32>,
    reach_chance: Option<i32>,
    reach_chance_mode: Option<i32>,
    reach_only_while_sprinting: Option<bool>,
    reach_disable_in_water: Option<bool>,
    reach_vertical_check: Option<bool>,
    velocity_enabled: Option<bool>,
    velocity_horizontal: Option<i32>,
    velocity_vertical: Option<i32>,
    velocity_chance: Option<i32>,
    auto_totem_enabled: Option<bool>,
    auto_totem_mode: Option<i32>,
    auto_totem_health: Option<i32>,
    auto_totem_elytra: Option<bool>,
    auto_totem_delay: Option<i32>,
    auto_totem_behavior_mode: Option<i32>,
    auto_totem_prediction: Option<bool>,
    auto_totem_prediction_margin: Option<i32>,
    auto_totem_offhand_mode: Option<i32>,
    auto_totem_refill: Option<bool>,
    auto_mace_enabled: Option<bool>,
    auto_mace_min_fall_distance: Option<i32>,
    auto_mace_only_with_mace: Option<bool>,
    auto_mace_cooldown_aware: Option<bool>,
    auto_mace_min_cooldown_scale: Option<i32>,
    auto_mace_once_per_fall: Option<bool>,
    auto_rod_enabled: Option<bool>,
    throwpot_enabled: Option<bool>,
    throwpot_mode: Option<i32>,
    throwpot_max_throws: Option<i32>,
    throwpot_interval_ticks: Option<i32>,
    throwpot_require_look_down: Option<bool>,
    auto_heal_enabled: Option<bool>,
    auto_heal_health: Option<i32>,
    auto_heal_delay_ms: Option<i32>,
    auto_rod_verify_forced_slot: Option<bool>,
    auto_rod_hold_to_extend: Option<bool>,
    auto_rod_skip_on_entity: Option<bool>,
    auto_rod_switch_to_weapon: Option<bool>,
    auto_rod_adaptive_extension: Option<bool>,
    auto_rod_release_on_hit_miss: Option<bool>,
    auto_rod_projectile_mode: Option<i32>,
    auto_rod_delay_variation: Option<i32>,
    auto_rod_cast_delay_ticks: Option<i32>,
    auto_rod_action_key: Option<i32>,
    throwpot_action_key: Option<i32>,
    block_in_action_key: Option<i32>,
    clutch_action_key: Option<i32>,
    auto_crystal_enabled: Option<bool>,
    auto_crystal_min_damage: Option<f32>,
    auto_crystal_max_self_damage: Option<f32>,
    auto_crystal_place_range: Option<f32>,
    auto_crystal_break_range: Option<f32>,
    auto_crystal_delay_ticks: Option<i32>,
    auto_crystal_sequential: Option<bool>,
    auto_crystal_face_place: Option<bool>,
    auto_crystal_anti_suicide: Option<bool>,
    auto_crystal_players_only: Option<bool>,
    auto_crystal_rotate: Option<bool>,
    auto_crystal_rotation_mode: Option<String>,
    auto_crystal_max_rotation_degrees: Option<f32>,
    auto_crystal_obsidian_base: Option<bool>,
    anchor_aura_enabled: Option<bool>,
    anchor_aura_target_range: Option<f32>,
    anchor_aura_min_damage: Option<f32>,
    anchor_aura_max_self_damage: Option<f32>,
    anchor_aura_place_range: Option<f32>,
    anchor_aura_break_range: Option<f32>,
    anchor_aura_delay_ticks: Option<i32>,
    anchor_aura_rotate: Option<bool>,
    anchor_aura_rotation_mode: Option<String>,
    anchor_aura_max_rotation_degrees: Option<f32>,
    anchor_aura_anti_suicide: Option<bool>,
    auto_tool_enabled: Option<bool>,
    auto_tool_swap_weapon: Option<bool>,
    auto_tool_instant_swap: Option<bool>,
    auto_tool_swap_to_delay: Option<i32>,
    auto_tool_swap_back: Option<bool>,
    auto_tool_swap_back_delay: Option<i32>,
    auto_tool_require_mouse_down: Option<bool>,
    auto_tool_only_sneaking: Option<bool>,
    auto_tool_bedwars_mode: Option<bool>,
    anti_debuff_enabled: Option<bool>,
    hit_delay_fix_enabled: Option<bool>,
    fireball_warning_enabled: Option<bool>,
    fireball_warning_box: Option<bool>,
    fireball_warning_3d: Option<bool>,
    fireball_warning_arrow: Option<bool>,
    fireball_warning_sound: Option<bool>,
    fast_place_enabled: Option<bool>,
    block_in_enabled: Option<bool>,
    block_in_delay_ms: Option<i32>,
    clutch_enabled: Option<bool>,
    clutch_min_drop: Option<i32>,
    clutch_auto_select: Option<bool>,
    clutch_restore_look: Option<bool>,
    clutch_damage_only: Option<bool>,
    clutch_void_only: Option<bool>,
    clutch_lethal_fall: Option<bool>,
    clutch_require_backwards: Option<bool>,
    clutch_aim_speed: Option<i32>,
    clutch_snapback_delay_ticks: Option<i32>,
    clutch_snapback_speed: Option<i32>,
    clutch_sideways_only: Option<bool>,
    clutch_max_blocks: Option<i32>,
    clutch_block_select: Option<i32>,
    clutch_block_blacklist: Option<String>,
    clutch_restore_slot: Option<bool>,
    clutch_slot_return_delay_ticks: Option<i32>,
    no_hurt_cam_enabled: Option<bool>,
    sprint_enabled: Option<bool>,
    tnt_timer_enabled: Option<bool>,
    hit_particles_enabled: Option<bool>,
    jump_circles_enabled: Option<bool>,
    closest_player_mode: Option<i32>,
    hit_particle_shape: Option<i32>,
    hit_particle_count: Option<i32>,
    jump_circle_radius: Option<i32>,
    trajectory_glow: Option<i32>,
    closest_player_portrait: Option<bool>,
    tnt_timer_pulse: Option<bool>,
    wtap_enabled: Option<bool>,
    wtap_mode: Option<i32>,
    wtap_chance: Option<i32>,
    wtap_delay_ticks: Option<i32>,
    wtap_hold_ticks: Option<i32>,
    wtap_cooldown_ticks: Option<i32>,
    wtap_only_on_ground: Option<bool>,
    wtap_players_only: Option<bool>,
    wtap_require_weapon: Option<bool>,
    jump_reset_enabled: Option<bool>,
    hit_select_enabled: Option<bool>,
    trajectories_enabled: Option<bool>,
    murder_mystery_enabled: Option<bool>,
    break_progress_enabled: Option<bool>,
    radar_enabled: Option<bool>,
    player_esp_enabled: Option<bool>,
    pointers_enabled: Option<bool>,
    fullbright_enabled: Option<bool>,
    no_jump_delay_enabled: Option<bool>,
    freecam_enabled: Option<bool>,
    freecam_speed: Option<f32>,
    freecam_stay_sneaking: Option<bool>,
    freecam_disable_on_damage: Option<bool>,
    freecam_allow_interact: Option<bool>,
    freecam_show_body: Option<bool>,
    base_finder_enabled: Option<bool>,
    base_finder_range: Option<i32>,
    base_finder_min_score: Option<i32>,
    base_finder_min_spawn_dist: Option<i32>,
    base_finder_ignore_natural: Option<bool>,
    base_finder_columns: Option<bool>,
    base_finder_tracers: Option<bool>,
    base_finder_hud: Option<bool>,
    base_finder_notify: Option<bool>,
    base_finder_save_log: Option<bool>,
    base_finder_entities: Option<bool>,
    base_finder_tunnels: Option<bool>,
    base_finder_persist: Option<bool>,
    base_finder_section_clues: Option<bool>,
    base_finder_light_scan: Option<bool>,
    base_finder_growth_clues: Option<bool>,
    base_finder_inspect_card: Option<bool>,
    base_finder_auto_rtp: Option<bool>,
    base_finder_rtp_delay_sec: Option<i32>,
    mascots_enabled: Option<bool>,
    mascot_aoko: Option<bool>,
    mascot_alice: Option<bool>,
    mascot_size: Option<i32>,
    jump_reset_chance: Option<i32>,
    jump_reset_randomize: Option<bool>,
    jump_reset_delay_ticks: Option<i32>,
    jump_reset_hold_ms: Option<i32>,
    jump_reset_cooldown_ticks: Option<i32>,
    jump_reset_require_forward: Option<bool>,
    jump_reset_require_sprinting: Option<bool>,
    jump_reset_require_target: Option<bool>,
    jump_reset_require_weapon: Option<bool>,
    jump_reset_require_mouse: Option<bool>,
    jump_reset_require_knockback: Option<bool>,
    hud_layout: Option<Option<BTreeMap<String, HudElementLayoutValue>>>,
    module_keys: Option<BTreeMap<String, i32>>,
    theme: Option<String>,
    randomization_mode: Option<ClickRandomizationMode>,
    jitter_enabled: Option<bool>,
    chest_stealer_menu_check: Option<bool>,
    chest_stealer_title_check: Option<bool>,
    chest_stealer_custom_items_check: Option<bool>,
    chest_stealer_physical_check: Option<bool>,
    auto_rod_slot_mode: Option<i32>,
    auto_rod_extension_ticks: Option<i32>,
}

impl ProfileWire {
    /// Reads every key this schema knows, taking each one out of `fields`.
    ///
    /// What no `take` claims is left behind as the document's unknown keys, and a value
    /// that does not fit its field is reported and skipped, so the rest of the document
    /// still loads.
    fn from_root(fields: &mut ProfileFields) -> Self {
        Self {
            name: fields.take("name"),
            gui_theme: fields.take("guiTheme"),
            module_list_style: fields.take("moduleListStyle"),
            module_list_effects: fields.take("moduleListEffects"),
            show_logo: fields.take("showLogo"),
            dev_mode: fields.take("devMode"),
            discord_rpc_enabled: fields.take("discordRpcEnabled"),
            is_armed: fields.take("isArmed"),
            min_cps: fields.take("minCPS"),
            max_cps: fields.take("maxCPS"),
            left_click_enabled: fields.take("leftClickEnabled"),
            right_click_enabled: fields.take("rightClickEnabled"),
            right_min_cps: fields.take("rightMinCPS"),
            right_max_cps: fields.take("rightMaxCPS"),
            right_click_only_block: fields.take("rightClickOnlyBlock"),
            break_blocks_enabled: fields.take("breakBlocksEnabled"),
            click_in_chests: fields.take("clickInChests"),
            aim_assist_enabled: fields.take("aimAssistEnabled"),
            aim_assist_fov: fields.take("aimAssistFov"),
            aim_assist_range: fields.take("aimAssistRange"),
            aim_assist_strength: fields.take("aimAssistStrength"),
            aim_assist_priority: fields.take("aimAssistPriority"),
            aim_assist_area: fields.take("aimAssistArea"),
            aim_assist_switch_delay_ms: fields.take("aimAssistSwitchDelayMs"),
            aim_assist_ignore_teams: fields.take("aimAssistIgnoreTeams"),
            aim_assist_ignore_invisible: fields.take("aimAssistIgnoreInvisible"),
            aim_assist_visible_only: fields.take("aimAssistVisibleOnly"),
            aim_assist_ignore_friends: fields.take("aimAssistIgnoreFriends"),
            friends: fields.take("friends"),
            aim_assist_remember: fields.take("aimAssistRemember"),
            aim_assist_reset: fields.take("aimAssistReset"),
            aim_assist_memory: fields.take("aimAssistMemory"),
            aim_assist_advanced: fields.take("aimAssistAdvanced"),
            aim_assist_learning: fields.take("aimAssistLearning"),
            aim_assist_influence: fields.take("aimAssistInfluence"),
            aim_assist_vertical: fields.take("aimAssistVertical"),
            triggerbot_enabled: fields.take("triggerbotEnabled"),
            triggerbot_only_crosshair: fields.take("triggerbotOnlyCrosshair"),
            triggerbot_only_if_can_attack: fields.take("triggerbotOnlyIfCanAttack"),
            triggerbot_cooldown_threshold: fields.take("triggerbotCooldownThreshold"),
            triggerbot_hit_chance: fields.take("triggerbotHitChance"),
            triggerbot_require_click: fields.take("triggerbotRequireClick"),
            triggerbot_cooldown_aware: fields.take("triggerbotCooldownAware"),
            triggerbot_min_cooldown_scale: fields.take("triggerbotMinCooldownScale"),
            triggerbot_only_crit: fields.take("triggerbotOnlyCrit"),
            triggerbot_reaction_jitter_ms: fields.take("triggerbotReactionJitterMs"),
            kill_aura_enabled: fields.take("killAuraEnabled"),
            kill_aura_settings: fields.take("killAuraSettings"),
            kill_aura_range: fields.take("killAuraRange"),
            kill_aura_aim_range: fields.take("killAuraAimRange"),
            kill_aura_min_turn_speed: fields.take("killAuraMinTurnSpeed"),
            kill_aura_max_turn_speed: fields.take("killAuraMaxTurnSpeed"),
            kill_aura_target_mode: fields.take("killAuraTargetMode"),
            kill_aura_switch_delay_ms: fields.take("killAuraSwitchDelayMs"),
            kill_aura_randomization: fields.take("killAuraRandomization"),
            kill_aura_click_mode: fields.take("killAuraClickMode"),
            kill_aura_min_cps: fields.take("killAuraMinCps"),
            kill_aura_max_cps: fields.take("killAuraMaxCps"),
            kill_aura_fov: fields.take("killAuraFov"),
            kill_aura_rot_mode: fields.take("killAuraRotMode"),
            kill_aura_require_press: fields.take("killAuraRequirePress"),
            kill_aura_weapons_only: fields.take("killAuraWeaponsOnly"),
            speed_bridge_enabled: fields.take("speedBridgeEnabled"),
            speed_bridge_block_only: fields.take("speedBridgeBlockOnly"),
            speed_bridge_delay_ms: fields.take("speedBridgeDelayMs"),
            speed_bridge_holding_shift_only: fields.take("speedBridgeHoldingShiftOnly"),
            speed_bridge_looking_down_only: fields.take("speedBridgeLookingDownOnly"),
            gtb_helper_enabled: fields.take("gtbHelperEnabled"),
            pixel_party_assist_enabled: fields.take("pixelPartyAssistEnabled"),
            pixel_party_scan_radius: fields.take("pixelPartyScanRadius"),
            pixel_party_auto_look_enabled: fields.take("pixelPartyAutoLookEnabled"),
            pixel_party_auto_walk_enabled: fields.take("pixelPartyAutoWalkEnabled"),
            nametags_enabled: fields.take("nametagsEnabled"),
            nick_hider_enabled: fields.take("nickHiderEnabled"),
            nick_hider_alias: fields.take("nickHiderAlias"),
            show_module_list: fields.take("showModuleList"),
            notifications_enabled: fields.take("notificationsEnabled"),
            notifications_level: fields.take("notificationsLevel"),
            closest_player_info_enabled: fields.take("closestPlayerInfoEnabled"),
            fight_status_enabled: fields.take("fightStatusEnabled"),
            nametag_show_health: fields.take("nametagShowHealth"),
            nametag_show_armor: fields.take("nametagShowArmor"),
            nametag_show_held_item: fields.take("nametagShowHeldItem"),
            nametag_hide_vanilla: fields.take("nametagHideVanilla"),
            nametag_opacity: fields.take("nametagOpacity"),
            nametag_range: fields.take("nametagRange"),
            chest_esp_enabled: fields.take("chestEspEnabled"),
            chest_esp_range: fields.take("chestEspRange"),
            chest_stealer_enabled: fields.take("chestStealerEnabled"),
            chest_stealer_delay_ms: fields.take("chestStealerDelayMs"),
            refill_enabled: fields.take("refillEnabled"),
            refill_delay_ms: fields.take("refillDelayMs"),
            block_esp_enabled: fields.take("blockEspEnabled"),
            block_esp_boxes: fields.take("blockEspBoxes"),
            block_esp_3d: fields.take("blockEsp3d"),
            chest_esp_3d: fields.take("chestEsp3d"),
            player_esp_3d: fields.take("playerEsp3d"),
            block_esp_tracers: fields.take("blockEspTracers"),
            block_esp_hud: fields.take("blockEspHud"),
            block_esp_max_count: fields.take("blockEspMaxCount"),
            block_esp_range: fields.take("blockEspRange"),
            block_esp_targets: fields.take("blockEspTargets"),
            bed_plates_enabled: fields.take("bedPlatesEnabled"),
            bed_plates_show_distance: fields.take("bedPlatesShowDistance"),
            bed_plates_range: fields.take("bedPlatesRange"),
            backtrack_enabled: fields.take("backtrackEnabled"),
            backtrack_delay_ms: fields.take("backtrackDelayMs"),
            backtrack_min_range: fields.take("backtrackMinRange"),
            backtrack_max_range: fields.take("backtrackMaxRange"),
            backtrack_cooldown_ms: fields.take("backtrackCooldownMs"),
            backtrack_retreat_only: fields.take("backtrackRetreatOnly"),
            backtrack_release_on_hit: fields.take("backtrackReleaseOnHit"),
            backtrack_weapon_only: fields.take("backtrackWeaponOnly"),
            backtrack_show_position: fields.take("backtrackShowPosition"),
            reach_enabled: fields.take("reachEnabled"),
            reach_min: fields.take("reachMin"),
            reach_max: fields.take("reachMax"),
            reach_chance: fields.take("reachChance"),
            reach_chance_mode: fields.take("reachChanceMode"),
            reach_only_while_sprinting: fields.take("reachOnlyWhileSprinting"),
            reach_disable_in_water: fields.take("reachDisableInWater"),
            reach_vertical_check: fields.take("reachVerticalCheck"),
            velocity_enabled: fields.take("velocityEnabled"),
            velocity_horizontal: fields.take("velocityHorizontal"),
            velocity_vertical: fields.take("velocityVertical"),
            velocity_chance: fields.take("velocityChance"),
            auto_totem_enabled: fields.take("autoTotemEnabled"),
            auto_totem_mode: fields.take("autoTotemMode"),
            auto_totem_health: fields.take("autoTotemHealth"),
            auto_totem_elytra: fields.take("autoTotemElytra"),
            auto_totem_delay: fields.take("autoTotemDelay"),
            auto_totem_behavior_mode: fields.take("autoTotemBehaviorMode"),
            auto_totem_prediction: fields.take("autoTotemPrediction"),
            auto_totem_prediction_margin: fields.take("autoTotemPredictionMargin"),
            auto_totem_offhand_mode: fields.take("autoTotemOffhandMode"),
            auto_totem_refill: fields.take("autoTotemRefill"),
            auto_mace_enabled: fields.take("autoMaceEnabled"),
            auto_mace_min_fall_distance: fields.take("autoMaceMinFallDistance"),
            auto_mace_only_with_mace: fields.take("autoMaceOnlyWithMace"),
            auto_mace_cooldown_aware: fields.take("autoMaceCooldownAware"),
            auto_mace_min_cooldown_scale: fields.take("autoMaceMinCooldownScale"),
            auto_mace_once_per_fall: fields.take("autoMaceOncePerFall"),
            auto_rod_enabled: fields.take("autoRodEnabled"),
            throwpot_enabled: fields.take("throwpotEnabled"),
            throwpot_mode: fields.take("throwpotMode"),
            throwpot_max_throws: fields.take("throwpotMaxThrows"),
            throwpot_interval_ticks: fields.take("throwpotIntervalTicks"),
            throwpot_require_look_down: fields.take("throwpotRequireLookDown"),
            auto_heal_enabled: fields.take("autoHealEnabled"),
            auto_heal_health: fields.take("autoHealHealth"),
            auto_heal_delay_ms: fields.take("autoHealDelayMs"),
            auto_rod_verify_forced_slot: fields.take("autoRodVerifyForcedSlot"),
            auto_rod_hold_to_extend: fields.take("autoRodHoldToExtend"),
            auto_rod_skip_on_entity: fields.take("autoRodSkipOnEntity"),
            auto_rod_switch_to_weapon: fields.take("autoRodSwitchToWeapon"),
            auto_rod_adaptive_extension: fields.take("autoRodAdaptiveExtension"),
            auto_rod_release_on_hit_miss: fields.take("autoRodReleaseOnHitMiss"),
            auto_rod_projectile_mode: fields.take("autoRodProjectileMode"),
            auto_rod_delay_variation: fields.take("autoRodDelayVariation"),
            auto_rod_cast_delay_ticks: fields.take("autoRodCastDelayTicks"),
            auto_rod_action_key: fields.take("autoRodActionKey"),
            throwpot_action_key: fields.take("throwpotActionKey"),
            block_in_action_key: fields.take("blockInActionKey"),
            clutch_action_key: fields.take("clutchActionKey"),
            auto_crystal_enabled: fields.take("autoCrystalEnabled"),
            auto_crystal_min_damage: fields.take("autoCrystalMinDamage"),
            auto_crystal_max_self_damage: fields.take("autoCrystalMaxSelfDamage"),
            auto_crystal_place_range: fields.take("autoCrystalPlaceRange"),
            auto_crystal_break_range: fields.take("autoCrystalBreakRange"),
            auto_crystal_delay_ticks: fields.take("autoCrystalDelayTicks"),
            auto_crystal_sequential: fields.take("autoCrystalSequential"),
            auto_crystal_face_place: fields.take("autoCrystalFacePlace"),
            auto_crystal_anti_suicide: fields.take("autoCrystalAntiSuicide"),
            auto_crystal_players_only: fields.take("autoCrystalPlayersOnly"),
            auto_crystal_rotate: fields.take("autoCrystalRotate"),
            auto_crystal_rotation_mode: fields.take("autoCrystalRotationMode"),
            auto_crystal_max_rotation_degrees: fields.take("autoCrystalMaxRotationDegrees"),
            auto_crystal_obsidian_base: fields.take("autoCrystalObsidianBase"),
            anchor_aura_enabled: fields.take("anchorAuraEnabled"),
            anchor_aura_target_range: fields.take("anchorAuraTargetRange"),
            anchor_aura_min_damage: fields.take("anchorAuraMinDamage"),
            anchor_aura_max_self_damage: fields.take("anchorAuraMaxSelfDamage"),
            anchor_aura_place_range: fields.take("anchorAuraPlaceRange"),
            anchor_aura_break_range: fields.take("anchorAuraBreakRange"),
            anchor_aura_delay_ticks: fields.take("anchorAuraDelayTicks"),
            anchor_aura_rotate: fields.take("anchorAuraRotate"),
            anchor_aura_rotation_mode: fields.take("anchorAuraRotationMode"),
            anchor_aura_max_rotation_degrees: fields.take("anchorAuraMaxRotationDegrees"),
            anchor_aura_anti_suicide: fields.take("anchorAuraAntiSuicide"),
            auto_tool_enabled: fields.take("autoToolEnabled"),
            auto_tool_swap_weapon: fields.take("autoToolSwapWeapon"),
            auto_tool_instant_swap: fields.take("autoToolInstantSwap"),
            auto_tool_swap_to_delay: fields.take("autoToolSwapToDelay"),
            auto_tool_swap_back: fields.take("autoToolSwapBack"),
            auto_tool_swap_back_delay: fields.take("autoToolSwapBackDelay"),
            auto_tool_require_mouse_down: fields.take("autoToolRequireMouseDown"),
            auto_tool_only_sneaking: fields.take("autoToolOnlySneaking"),
            auto_tool_bedwars_mode: fields.take("autoToolBedwarsMode"),
            anti_debuff_enabled: fields.take("antiDebuffEnabled"),
            hit_delay_fix_enabled: fields.take("hitDelayFixEnabled"),
            fireball_warning_enabled: fields.take("fireballWarningEnabled"),
            fireball_warning_box: fields.take("fireballWarningBox"),
            fireball_warning_3d: fields.take("fireballWarning3d"),
            fireball_warning_arrow: fields.take("fireballWarningArrow"),
            fireball_warning_sound: fields.take("fireballWarningSound"),
            fast_place_enabled: fields.take("fastPlaceEnabled"),
            block_in_enabled: fields.take("blockInEnabled"),
            block_in_delay_ms: fields.take("blockInDelayMs"),
            clutch_enabled: fields.take("clutchEnabled"),
            clutch_min_drop: fields.take("clutchMinDrop"),
            clutch_auto_select: fields.take("clutchAutoSelect"),
            clutch_restore_look: fields.take("clutchRestoreLook"),
            clutch_damage_only: fields.take("clutchDamageOnly"),
            clutch_void_only: fields.take("clutchVoidOnly"),
            clutch_lethal_fall: fields.take("clutchLethalFall"),
            clutch_require_backwards: fields.take("clutchRequireBackwards"),
            clutch_aim_speed: fields.take("clutchAimSpeed"),
            clutch_snapback_delay_ticks: fields.take("clutchSnapbackDelayTicks"),
            clutch_snapback_speed: fields.take("clutchSnapbackSpeed"),
            clutch_sideways_only: fields.take("clutchSidewaysOnly"),
            clutch_max_blocks: fields.take("clutchMaxBlocks"),
            clutch_block_select: fields.take("clutchBlockSelect"),
            clutch_block_blacklist: fields.take("clutchBlockBlacklist"),
            clutch_restore_slot: fields.take("clutchRestoreSlot"),
            clutch_slot_return_delay_ticks: fields.take("clutchSlotReturnDelayTicks"),
            no_hurt_cam_enabled: fields.take("noHurtCamEnabled"),
            sprint_enabled: fields.take("sprintEnabled"),
            tnt_timer_enabled: fields.take("tntTimerEnabled"),
            hit_particles_enabled: fields.take("hitParticlesEnabled"),
            jump_circles_enabled: fields.take("jumpCirclesEnabled"),
            closest_player_mode: fields.take("closestPlayerMode"),
            hit_particle_shape: fields.take("hitParticleShape"),
            hit_particle_count: fields.take("hitParticleCount"),
            jump_circle_radius: fields.take("jumpCircleRadius"),
            trajectory_glow: fields.take("trajectoryGlow"),
            closest_player_portrait: fields.take("closestPlayerPortrait"),
            tnt_timer_pulse: fields.take("tntTimerPulse"),
            wtap_enabled: fields.take("wTapEnabled"),
            wtap_mode: fields.take("wTapMode"),
            wtap_chance: fields.take("wTapChance"),
            wtap_delay_ticks: fields.take("wTapDelayTicks"),
            wtap_hold_ticks: fields.take("wTapHoldTicks"),
            wtap_cooldown_ticks: fields.take("wTapCooldownTicks"),
            wtap_only_on_ground: fields.take("wTapOnlyOnGround"),
            wtap_players_only: fields.take("wTapPlayersOnly"),
            wtap_require_weapon: fields.take("wTapRequireWeapon"),
            jump_reset_enabled: fields.take("jumpResetEnabled"),
            hit_select_enabled: fields.take("hitSelectEnabled"),
            trajectories_enabled: fields.take("trajectoriesEnabled"),
            murder_mystery_enabled: fields.take("murderMysteryEnabled"),
            break_progress_enabled: fields.take("breakProgressEnabled"),
            radar_enabled: fields.take("radarEnabled"),
            player_esp_enabled: fields.take("playerEspEnabled"),
            pointers_enabled: fields.take("pointersEnabled"),
            fullbright_enabled: fields.take("fullbrightEnabled"),
            no_jump_delay_enabled: fields.take("noJumpDelayEnabled"),
            freecam_enabled: fields.take("freecamEnabled"),
            freecam_speed: fields.take("freecamSpeed"),
            freecam_stay_sneaking: fields.take("freecamStaySneaking"),
            freecam_disable_on_damage: fields.take("freecamDisableOnDamage"),
            freecam_allow_interact: fields.take("freecamAllowInteract"),
            freecam_show_body: fields.take("freecamShowBody"),
            base_finder_enabled: fields.take("baseFinderEnabled"),
            base_finder_range: fields.take("baseFinderRange"),
            base_finder_min_score: fields.take("baseFinderMinScore"),
            base_finder_min_spawn_dist: fields.take("baseFinderMinSpawnDist"),
            base_finder_ignore_natural: fields.take("baseFinderIgnoreNatural"),
            base_finder_columns: fields.take("baseFinderColumns"),
            base_finder_tracers: fields.take("baseFinderTracers"),
            base_finder_hud: fields.take("baseFinderHud"),
            base_finder_notify: fields.take("baseFinderNotify"),
            base_finder_save_log: fields.take("baseFinderSaveLog"),
            base_finder_entities: fields.take("baseFinderEntities"),
            base_finder_tunnels: fields.take("baseFinderTunnels"),
            base_finder_persist: fields.take("baseFinderPersist"),
            base_finder_section_clues: fields.take("baseFinderSectionClues"),
            base_finder_light_scan: fields.take("baseFinderLightScan"),
            base_finder_growth_clues: fields.take("baseFinderGrowthClues"),
            base_finder_inspect_card: fields.take("baseFinderInspectCard"),
            base_finder_auto_rtp: fields.take("baseFinderAutoRtp"),
            base_finder_rtp_delay_sec: fields.take("baseFinderRtpDelaySec"),
            mascots_enabled: fields.take("mascotsEnabled"),
            mascot_aoko: fields.take("mascotAoko"),
            mascot_alice: fields.take("mascotAlice"),
            mascot_size: fields.take("mascotSize"),
            jump_reset_chance: fields.take("jumpResetChance"),
            jump_reset_randomize: fields.take("jumpResetRandomize"),
            jump_reset_delay_ticks: fields.take("jumpResetDelayTicks"),
            jump_reset_hold_ms: fields.take("jumpResetHoldMs"),
            jump_reset_cooldown_ticks: fields.take("jumpResetCooldownTicks"),
            jump_reset_require_forward: fields.take("jumpResetRequireForward"),
            jump_reset_require_sprinting: fields.take("jumpResetRequireSprinting"),
            jump_reset_require_target: fields.take("jumpResetRequireTarget"),
            jump_reset_require_weapon: fields.take("jumpResetRequireWeapon"),
            jump_reset_require_mouse: fields.take("jumpResetRequireMouse"),
            jump_reset_require_knockback: fields.take("jumpResetRequireKnockback"),
            hud_layout: fields.take("hudLayout"),
            module_keys: fields.take("moduleKeys"),
            theme: fields.take("theme"),
            randomization_mode: fields.take("randomizationMode"),
            jitter_enabled: fields.take("jitterEnabled"),
            chest_stealer_menu_check: fields.take("chestStealerMenuCheck"),
            chest_stealer_title_check: fields.take("chestStealerTitleCheck"),
            chest_stealer_custom_items_check: fields.take("chestStealerCustomItemsCheck"),
            chest_stealer_physical_check: fields.take("chestStealerPhysicalCheck"),
            auto_rod_slot_mode: fields.take("autoRodSlotMode"),
            auto_rod_extension_ticks: fields.take("autoRodExtensionTicks"),
        }
    }
}

impl From<ProfileWire> for Profile {
    fn from(wire: ProfileWire) -> Self {
        let mut profile = Profile::default();

        // Cascading properties first, in managed declaration order: the mode then
        // jitter, the legacy menu flag then the three sub-checks. This is the
        // order the managed writer emits, so a round-trip is stable.
        if let Some(value) = wire.randomization_mode {
            profile.set_randomization_mode(value);
        }
        if let Some(value) = wire.jitter_enabled {
            profile.set_jitter_enabled(value);
        }
        if let Some(value) = wire.chest_stealer_menu_check {
            profile.set_chest_stealer_menu_check(value);
        }
        if let Some(value) = wire.chest_stealer_title_check {
            profile.set_chest_stealer_title_check(value);
        }
        if let Some(value) = wire.chest_stealer_custom_items_check {
            profile.set_chest_stealer_custom_items_check(value);
        }
        if let Some(value) = wire.chest_stealer_physical_check {
            profile.set_chest_stealer_physical_check(value);
        }
        if let Some(value) = wire.auto_rod_slot_mode {
            profile.set_auto_rod_slot_mode(value);
        }
        if let Some(value) = wire.auto_rod_extension_ticks {
            profile.set_auto_rod_extension_ticks(value);
        }

        if let Some(value) = wire.name {
            profile.name = value;
        }
        if let Some(value) = wire.gui_theme {
            profile.gui_theme = value;
        }
        if let Some(value) = wire.module_list_style {
            profile.module_list_style = value;
        }
        if let Some(value) = wire.module_list_effects {
            profile.module_list_effects = value;
        }
        if let Some(value) = wire.show_logo {
            profile.show_logo = value;
        }
        if let Some(value) = wire.dev_mode {
            profile.dev_mode = value;
        }
        if let Some(value) = wire.discord_rpc_enabled {
            profile.discord_rpc_enabled = value;
        }
        if let Some(value) = wire.is_armed {
            profile.is_armed = value;
        }
        if let Some(value) = wire.min_cps {
            profile.min_cps = value;
        }
        if let Some(value) = wire.max_cps {
            profile.max_cps = value;
        }
        if let Some(value) = wire.left_click_enabled {
            profile.left_click_enabled = value;
        }
        if let Some(value) = wire.right_click_enabled {
            profile.right_click_enabled = value;
        }
        if let Some(value) = wire.right_min_cps {
            profile.right_min_cps = value;
        }
        if let Some(value) = wire.right_max_cps {
            profile.right_max_cps = value;
        }
        if let Some(value) = wire.right_click_only_block {
            profile.right_click_only_block = value;
        }
        if let Some(value) = wire.break_blocks_enabled {
            profile.break_blocks_enabled = value;
        }
        if let Some(value) = wire.click_in_chests {
            profile.click_in_chests = value;
        }
        if let Some(value) = wire.aim_assist_enabled {
            profile.aim_assist_enabled = value;
        }
        if let Some(value) = wire.aim_assist_fov {
            profile.aim_assist_fov = value;
        }
        if let Some(value) = wire.aim_assist_range {
            profile.aim_assist_range = value;
        }
        if let Some(value) = wire.aim_assist_strength {
            profile.aim_assist_strength = value;
        }
        if let Some(value) = wire.aim_assist_priority {
            profile.aim_assist_priority = value.clamp(0, 3);
        }
        if let Some(value) = wire.aim_assist_area {
            profile.aim_assist_area = value.clamp(0, 5);
        }
        if let Some(value) = wire.aim_assist_switch_delay_ms {
            profile.aim_assist_switch_delay_ms = value.clamp(0, 1000);
        }
        if let Some(value) = wire.aim_assist_ignore_teams {
            profile.aim_assist_ignore_teams = value;
        }
        if let Some(value) = wire.aim_assist_ignore_invisible {
            profile.aim_assist_ignore_invisible = value;
        }
        if let Some(value) = wire.aim_assist_visible_only {
            profile.aim_assist_visible_only = value;
        }
        if let Some(value) = wire.aim_assist_ignore_friends {
            profile.aim_assist_ignore_friends = value;
        }
        if let Some(value) = wire.friends {
            profile.friends.clear();
            for entry in value {
                let name = entry.trim();
                if (1..=16).contains(&name.len())
                    && name.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_')
                    && !profile
                        .friends
                        .iter()
                        .any(|old| old.eq_ignore_ascii_case(name))
                {
                    profile.friends.push(name.to_owned());
                }
            }
        }
        profile.aim_assist_remember = wire.aim_assist_remember.unwrap_or_default();
        profile.aim_assist_reset = wire.aim_assist_reset.unwrap_or_default();
        if profile.aim_assist_remember {
            profile.aim_assist_memory = wire.aim_assist_memory.unwrap_or_default().map(|axis| {
                axis.map(|(speed, count)| {
                    if count > 0 && (0.01..=5.0).contains(&speed) {
                        (speed, count)
                    } else {
                        (0.0, 0)
                    }
                })
            });
        }
        if let Some(value) = wire.aim_assist_advanced {
            profile.aim_assist_advanced = value;
        }
        if let Some(value) = wire.aim_assist_learning {
            profile.aim_assist_learning = value;
        }
        if let Some(value) = wire.aim_assist_influence {
            profile.aim_assist_influence = value.clamp(0, 100);
        }
        if let Some(value) = wire.aim_assist_vertical {
            profile.aim_assist_vertical = value.clamp(0, 100);
        }
        if let Some(value) = wire.triggerbot_enabled {
            profile.triggerbot_enabled = value;
        }
        if let Some(value) = wire.triggerbot_only_crosshair {
            profile.triggerbot_only_crosshair = value;
        }
        if let Some(value) = wire.triggerbot_only_if_can_attack {
            profile.triggerbot_only_if_can_attack = value;
        }
        if let Some(value) = wire.triggerbot_cooldown_threshold {
            profile.triggerbot_cooldown_threshold = value;
        }
        if let Some(value) = wire.triggerbot_hit_chance {
            profile.triggerbot_hit_chance = value;
        }
        if let Some(value) = wire.triggerbot_require_click {
            profile.triggerbot_require_click = value;
        }
        if let Some(value) = wire.triggerbot_cooldown_aware {
            profile.triggerbot_cooldown_aware = value;
        }
        if let Some(value) = wire.triggerbot_min_cooldown_scale {
            profile.triggerbot_min_cooldown_scale = value;
        }
        if let Some(value) = wire.triggerbot_only_crit {
            profile.triggerbot_only_crit = value;
        }
        if let Some(value) = wire.triggerbot_reaction_jitter_ms {
            profile.triggerbot_reaction_jitter_ms = value;
        }
        if let Some(value) = wire.kill_aura_enabled {
            profile.kill_aura_enabled = value;
        }
        if let Some(value) = wire.kill_aura_settings {
            profile.kill_aura_settings = value;
        }
        if let Some(value) = wire.kill_aura_range {
            profile.kill_aura_range = value;
        }
        if let Some(value) = wire.kill_aura_aim_range {
            profile.kill_aura_aim_range = value;
        }
        if let Some(value) = wire.kill_aura_min_turn_speed {
            profile.kill_aura_min_turn_speed = value;
        }
        if let Some(value) = wire.kill_aura_max_turn_speed {
            profile.kill_aura_max_turn_speed = value;
        }
        if let Some(value) = wire.kill_aura_target_mode {
            profile.kill_aura_target_mode = value;
        }
        if let Some(value) = wire.kill_aura_switch_delay_ms {
            profile.kill_aura_switch_delay_ms = value;
        }
        if let Some(value) = wire.kill_aura_randomization {
            profile.kill_aura_randomization = value;
        }
        if let Some(value) = wire.kill_aura_click_mode {
            profile.kill_aura_click_mode = value;
        }
        if let Some(value) = wire.kill_aura_min_cps {
            profile.kill_aura_min_cps = value;
        }
        if let Some(value) = wire.kill_aura_max_cps {
            profile.kill_aura_max_cps = value;
        }
        if let Some(value) = wire.kill_aura_fov {
            profile.kill_aura_fov = value;
        }
        if let Some(value) = wire.kill_aura_rot_mode {
            profile.kill_aura_rot_mode = value;
        }
        if let Some(value) = wire.kill_aura_require_press {
            profile.kill_aura_require_press = value;
        }
        if let Some(value) = wire.kill_aura_weapons_only {
            profile.kill_aura_weapons_only = value;
        }
        if let Some(value) = wire.speed_bridge_enabled {
            profile.speed_bridge_enabled = value;
        }
        if let Some(value) = wire.speed_bridge_block_only {
            profile.speed_bridge_block_only = value;
        }
        if let Some(value) = wire.speed_bridge_delay_ms {
            profile.speed_bridge_delay_ms = value;
        }
        if let Some(value) = wire.speed_bridge_holding_shift_only {
            profile.speed_bridge_holding_shift_only = value;
        }
        if let Some(value) = wire.speed_bridge_looking_down_only {
            profile.speed_bridge_looking_down_only = value;
        }
        if let Some(value) = wire.gtb_helper_enabled {
            profile.gtb_helper_enabled = value;
        }
        if let Some(value) = wire.pixel_party_assist_enabled {
            profile.pixel_party_assist_enabled = value;
        }
        if let Some(value) = wire.pixel_party_scan_radius {
            profile.pixel_party_scan_radius = value;
        }
        if let Some(value) = wire.pixel_party_auto_look_enabled {
            profile.pixel_party_auto_look_enabled = value;
        }
        if let Some(value) = wire.pixel_party_auto_walk_enabled {
            profile.pixel_party_auto_walk_enabled = value;
        }
        if let Some(value) = wire.nametags_enabled {
            profile.nametags_enabled = value;
        }
        if let Some(value) = wire.nick_hider_enabled {
            profile.nick_hider_enabled = value;
        }
        if let Some(value) = wire.nick_hider_alias {
            profile.nick_hider_alias = value;
        }
        if let Some(value) = wire.show_module_list {
            profile.show_module_list = value;
        }
        if let Some(value) = wire.notifications_enabled {
            profile.notifications_enabled = value;
        }
        if let Some(value) = wire.notifications_level {
            let normalized = value.trim().to_ascii_lowercase();
            profile.notifications_level = match normalized.as_str() {
                "critical" | "important" | "info" | "debug" => normalized,
                _ => "important".to_owned(),
            };
        }
        if let Some(value) = wire.closest_player_info_enabled {
            profile.closest_player_info_enabled = value;
        }
        if let Some(value) = wire.fight_status_enabled {
            profile.fight_status_enabled = value;
        }
        if let Some(value) = wire.nametag_show_health {
            profile.nametag_show_health = value;
        }
        if let Some(value) = wire.nametag_show_armor {
            profile.nametag_show_armor = value;
        }
        if let Some(value) = wire.nametag_show_held_item {
            profile.nametag_show_held_item = value;
        }
        if let Some(value) = wire.nametag_hide_vanilla {
            profile.nametag_hide_vanilla = value;
        }
        if let Some(value) = wire.nametag_opacity {
            profile.nametag_opacity = value.clamp(0, 100);
        }
        if let Some(value) = wire.nametag_range {
            profile.nametag_range = value;
        }
        if let Some(value) = wire.chest_esp_enabled {
            profile.chest_esp_enabled = value;
        }
        if let Some(value) = wire.chest_esp_range {
            profile.chest_esp_range = value;
        }
        if let Some(value) = wire.chest_stealer_enabled {
            profile.chest_stealer_enabled = value;
        }
        if let Some(value) = wire.chest_stealer_delay_ms {
            profile.chest_stealer_delay_ms = value;
        }
        if let Some(value) = wire.refill_enabled {
            profile.refill_enabled = value;
        }
        if let Some(value) = wire.refill_delay_ms {
            profile.refill_delay_ms = value;
        }
        if let Some(value) = wire.block_esp_enabled {
            profile.block_esp_enabled = value;
        }
        if let Some(value) = wire.block_esp_boxes {
            profile.block_esp_boxes = value;
        }
        if let Some(value) = wire.block_esp_3d {
            profile.block_esp_3d = value;
        }
        if let Some(value) = wire.chest_esp_3d {
            profile.chest_esp_3d = value;
        }
        if let Some(value) = wire.player_esp_3d {
            profile.player_esp_3d = value;
        }
        if let Some(value) = wire.block_esp_tracers {
            profile.block_esp_tracers = value;
        }
        if let Some(value) = wire.block_esp_hud {
            profile.block_esp_hud = value;
        }
        if let Some(value) = wire.block_esp_max_count {
            profile.block_esp_max_count = value;
        }
        if let Some(value) = wire.block_esp_range {
            profile.block_esp_range = value;
        }
        if let Some(value) = wire.block_esp_targets {
            profile.block_esp_targets = value;
        }
        if let Some(value) = wire.bed_plates_enabled {
            profile.bed_plates_enabled = value;
        }
        if let Some(value) = wire.bed_plates_show_distance {
            profile.bed_plates_show_distance = value;
        }
        if let Some(value) = wire.bed_plates_range {
            profile.bed_plates_range = value;
        }
        if let Some(value) = wire.backtrack_enabled {
            profile.backtrack_enabled = value;
        }
        if let Some(value) = wire.backtrack_delay_ms {
            profile.backtrack_delay_ms = value.clamp(10, 500);
        }
        if let Some(value) = wire.backtrack_min_range {
            profile.backtrack_min_range = value;
        }
        if let Some(value) = wire.backtrack_max_range {
            profile.backtrack_max_range = value;
        }
        (profile.backtrack_min_range, profile.backtrack_max_range) = profile.backtrack_range();
        if let Some(value) = wire.backtrack_cooldown_ms {
            profile.backtrack_cooldown_ms = value.clamp(0, 2000);
        }
        if let Some(value) = wire.backtrack_retreat_only {
            profile.backtrack_retreat_only = value;
        }
        if let Some(value) = wire.backtrack_release_on_hit {
            profile.backtrack_release_on_hit = value;
        }
        if let Some(value) = wire.backtrack_weapon_only {
            profile.backtrack_weapon_only = value;
        }
        if let Some(value) = wire.backtrack_show_position {
            profile.backtrack_show_position = value;
        }
        if let Some(value) = wire.reach_enabled {
            profile.reach_enabled = value;
        }
        if let Some(value) = wire.reach_min {
            profile.reach_min = value;
        }
        if let Some(value) = wire.reach_max {
            profile.reach_max = value;
        }
        if let Some(value) = wire.reach_chance {
            profile.reach_chance = value;
        }
        if let Some(value) = wire.reach_chance_mode {
            profile.reach_chance_mode = value;
        }
        if let Some(value) = wire.reach_only_while_sprinting {
            profile.reach_only_while_sprinting = value;
        }
        if let Some(value) = wire.reach_disable_in_water {
            profile.reach_disable_in_water = value;
        }
        if let Some(value) = wire.reach_vertical_check {
            profile.reach_vertical_check = value;
        }
        if let Some(value) = wire.velocity_enabled {
            profile.velocity_enabled = value;
        }
        if let Some(value) = wire.velocity_horizontal {
            profile.velocity_horizontal = value;
        }
        if let Some(value) = wire.velocity_vertical {
            profile.velocity_vertical = value;
        }
        if let Some(value) = wire.velocity_chance {
            profile.velocity_chance = value;
        }
        if let Some(value) = wire.auto_totem_enabled {
            profile.auto_totem_enabled = value;
        }
        if let Some(value) = wire.auto_totem_mode {
            profile.auto_totem_mode = value;
        }
        if let Some(value) = wire.auto_totem_health {
            profile.auto_totem_health = value;
        }
        if let Some(value) = wire.auto_totem_elytra {
            profile.auto_totem_elytra = value;
        }
        if let Some(value) = wire.auto_totem_delay {
            profile.auto_totem_delay = value;
        }
        if let Some(value) = wire.auto_totem_behavior_mode {
            profile.auto_totem_behavior_mode = value;
        }
        if let Some(value) = wire.auto_totem_prediction {
            profile.auto_totem_prediction = value;
        }
        if let Some(value) = wire.auto_totem_prediction_margin {
            profile.auto_totem_prediction_margin = value;
        }
        if let Some(value) = wire.auto_totem_offhand_mode {
            profile.auto_totem_offhand_mode = value;
        }
        if let Some(value) = wire.auto_totem_refill {
            profile.auto_totem_refill = value;
        }
        if let Some(value) = wire.auto_mace_enabled {
            profile.auto_mace_enabled = value;
        }
        if let Some(value) = wire.auto_mace_min_fall_distance {
            profile.set_auto_mace_min_fall_distance(value);
        }
        if let Some(value) = wire.auto_mace_only_with_mace {
            profile.auto_mace_only_with_mace = value;
        }
        if let Some(value) = wire.auto_mace_cooldown_aware {
            profile.auto_mace_cooldown_aware = value;
        }
        if let Some(value) = wire.auto_mace_min_cooldown_scale {
            profile.set_auto_mace_min_cooldown_scale(value);
        }
        if let Some(value) = wire.auto_mace_once_per_fall {
            profile.auto_mace_once_per_fall = value;
        }
        if let Some(value) = wire.auto_rod_enabled {
            profile.auto_rod_enabled = value;
        }
        if let Some(value) = wire.throwpot_enabled {
            profile.throwpot_enabled = value;
        }
        if let Some(value) = wire.throwpot_mode {
            profile.throwpot_mode = value.clamp(0, 2);
        }
        if let Some(value) = wire.throwpot_max_throws {
            profile.throwpot_max_throws = value.clamp(1, 9);
        }
        if let Some(value) = wire.throwpot_interval_ticks {
            profile.throwpot_interval_ticks = value.clamp(4, 10);
        }
        if let Some(value) = wire.throwpot_require_look_down {
            profile.throwpot_require_look_down = value;
        }
        if let Some(value) = wire.auto_heal_enabled {
            profile.auto_heal_enabled = value;
        }
        if let Some(value) = wire.auto_heal_health {
            profile.auto_heal_health = value;
        }
        if let Some(value) = wire.auto_heal_delay_ms {
            profile.auto_heal_delay_ms = value;
        }
        if let Some(value) = wire.auto_rod_verify_forced_slot {
            profile.auto_rod_verify_forced_slot = value;
        }
        if let Some(value) = wire.auto_rod_hold_to_extend {
            profile.auto_rod_hold_to_extend = value;
        }
        if let Some(value) = wire.auto_rod_skip_on_entity {
            profile.auto_rod_skip_on_entity = value;
        }
        if let Some(value) = wire.auto_rod_switch_to_weapon {
            profile.auto_rod_switch_to_weapon = value;
        }
        if let Some(value) = wire.auto_rod_adaptive_extension {
            profile.auto_rod_adaptive_extension = value;
        }
        if let Some(value) = wire.auto_rod_release_on_hit_miss {
            profile.auto_rod_release_on_hit_miss = value;
        }
        if let Some(value) = wire.auto_rod_projectile_mode {
            profile.auto_rod_projectile_mode = value.clamp(0, 2);
        }
        if let Some(value) = wire.auto_rod_delay_variation {
            profile.auto_rod_delay_variation = value.clamp(0, 3);
        }
        if let Some(value) = wire.auto_rod_cast_delay_ticks {
            profile.auto_rod_cast_delay_ticks = value.clamp(2, 10);
        }
        if let Some(value) = wire.auto_rod_action_key {
            profile.auto_rod_action_key = value;
        }
        if let Some(value) = wire.throwpot_action_key {
            profile.throwpot_action_key = value;
        }
        if let Some(value) = wire.block_in_action_key {
            profile.block_in_action_key = value;
        }
        if let Some(value) = wire.clutch_action_key {
            profile.clutch_action_key = value;
        }
        if let Some(value) = wire.auto_crystal_enabled {
            profile.auto_crystal_enabled = value;
        }
        if let Some(value) = wire.auto_crystal_min_damage {
            profile.auto_crystal_min_damage = value.clamp(0.0, 36.0);
        }
        if let Some(value) = wire.auto_crystal_max_self_damage {
            profile.auto_crystal_max_self_damage = value.clamp(0.0, 36.0);
        }
        if let Some(value) = wire.auto_crystal_place_range {
            profile.auto_crystal_place_range = value.clamp(0.0, 6.0);
        }
        if let Some(value) = wire.auto_crystal_break_range {
            profile.auto_crystal_break_range = value.clamp(0.0, 6.0);
        }
        if let Some(value) = wire.auto_crystal_delay_ticks {
            profile.auto_crystal_delay_ticks = value.clamp(0, 20);
        }
        if let Some(value) = wire.auto_crystal_sequential {
            profile.auto_crystal_sequential = value;
        }
        if let Some(value) = wire.auto_crystal_face_place {
            profile.auto_crystal_face_place = value;
        }
        if let Some(value) = wire.auto_crystal_anti_suicide {
            profile.auto_crystal_anti_suicide = value;
        }
        if let Some(value) = wire.auto_crystal_players_only {
            profile.auto_crystal_players_only = value;
        }
        if let Some(value) = wire.auto_crystal_rotate {
            profile.auto_crystal_rotate = value;
        }
        if let Some(value) = wire.auto_crystal_rotation_mode {
            profile.auto_crystal_rotation_mode = match value.as_str() {
                "visible" => "visible",
                _ => "silent",
            }
            .to_owned();
        }
        if let Some(value) = wire.auto_crystal_max_rotation_degrees {
            // Meteor's `yaw-steps` range: 1..180 degrees per tick.
            profile.auto_crystal_max_rotation_degrees = value.clamp(1.0, 180.0);
        }
        if let Some(value) = wire.auto_crystal_obsidian_base {
            profile.auto_crystal_obsidian_base = value;
        }
        if let Some(value) = wire.anchor_aura_enabled {
            profile.anchor_aura_enabled = value;
        }
        if let Some(value) = wire.anchor_aura_target_range {
            profile.anchor_aura_target_range = value.clamp(1.0, 16.0);
        }
        if let Some(value) = wire.anchor_aura_min_damage {
            profile.anchor_aura_min_damage = value.clamp(0.0, 36.0);
        }
        if let Some(value) = wire.anchor_aura_max_self_damage {
            profile.anchor_aura_max_self_damage = value.clamp(0.0, 36.0);
        }
        if let Some(value) = wire.anchor_aura_place_range {
            profile.anchor_aura_place_range = value.clamp(0.0, 6.0);
        }
        if let Some(value) = wire.anchor_aura_break_range {
            profile.anchor_aura_break_range = value.clamp(0.0, 6.0);
        }
        if let Some(value) = wire.anchor_aura_delay_ticks {
            profile.anchor_aura_delay_ticks = value.clamp(0, 20);
        }
        if let Some(value) = wire.anchor_aura_rotate {
            profile.anchor_aura_rotate = value;
        }
        if let Some(value) = wire.anchor_aura_rotation_mode {
            profile.anchor_aura_rotation_mode = match value.as_str() {
                "visible" => "visible",
                _ => "silent",
            }
            .to_owned();
        }
        if let Some(value) = wire.anchor_aura_max_rotation_degrees {
            profile.anchor_aura_max_rotation_degrees = value.clamp(1.0, 180.0);
        }
        if let Some(value) = wire.anchor_aura_anti_suicide {
            profile.anchor_aura_anti_suicide = value;
        }
        if let Some(value) = wire.auto_tool_enabled {
            profile.auto_tool_enabled = value;
        }
        if let Some(value) = wire.auto_tool_swap_weapon {
            profile.auto_tool_swap_weapon = value;
        }
        if let Some(value) = wire.auto_tool_instant_swap {
            profile.auto_tool_instant_swap = value;
        }
        if let Some(value) = wire.auto_tool_swap_to_delay {
            profile.auto_tool_swap_to_delay = value;
        }
        if let Some(value) = wire.auto_tool_swap_back {
            profile.auto_tool_swap_back = value;
        }
        if let Some(value) = wire.auto_tool_swap_back_delay {
            profile.auto_tool_swap_back_delay = value;
        }
        if let Some(value) = wire.auto_tool_require_mouse_down {
            profile.auto_tool_require_mouse_down = value;
        }
        if let Some(value) = wire.auto_tool_only_sneaking {
            profile.auto_tool_only_sneaking = value;
        }
        if let Some(value) = wire.auto_tool_bedwars_mode {
            profile.auto_tool_bedwars_mode = value;
        }
        if let Some(value) = wire.anti_debuff_enabled {
            profile.anti_debuff_enabled = value;
        }
        if let Some(value) = wire.hit_delay_fix_enabled {
            profile.hit_delay_fix_enabled = value;
        }
        if let Some(value) = wire.fireball_warning_enabled {
            profile.fireball_warning_enabled = value;
        }
        if let Some(value) = wire.fireball_warning_box {
            profile.fireball_warning_box = value;
        }
        if let Some(value) = wire.fireball_warning_3d {
            profile.fireball_warning_3d = value;
        }
        if let Some(value) = wire.fireball_warning_arrow {
            profile.fireball_warning_arrow = value;
        }
        if let Some(value) = wire.fireball_warning_sound {
            profile.fireball_warning_sound = value;
        }
        if let Some(value) = wire.fast_place_enabled {
            profile.fast_place_enabled = value;
        }
        if let Some(value) = wire.block_in_enabled {
            profile.block_in_enabled = value;
        }
        if let Some(value) = wire.block_in_delay_ms {
            profile.set_block_in_delay_ms(value);
        }
        if let Some(value) = wire.clutch_enabled {
            profile.clutch_enabled = value;
        }
        if let Some(value) = wire.clutch_min_drop {
            profile.clutch_min_drop = value.clamp(2, 8);
        }
        if let Some(value) = wire.clutch_auto_select {
            profile.clutch_auto_select = value;
        }
        if let Some(value) = wire.clutch_restore_look {
            profile.clutch_restore_look = value;
        }
        if let Some(value) = wire.clutch_damage_only {
            profile.clutch_damage_only = value;
        }
        if let Some(value) = wire.clutch_void_only {
            profile.clutch_void_only = value;
        }
        if let Some(value) = wire.clutch_lethal_fall {
            profile.clutch_lethal_fall = value;
        }
        if let Some(value) = wire.clutch_require_backwards {
            profile.clutch_require_backwards = value;
        }
        if let Some(value) = wire.clutch_aim_speed {
            profile.clutch_aim_speed = value.clamp(5, 180);
        }
        if let Some(value) = wire.clutch_snapback_delay_ticks {
            profile.clutch_snapback_delay_ticks = value.clamp(0, 10);
        }
        if let Some(value) = wire.clutch_snapback_speed {
            profile.clutch_snapback_speed = value.clamp(5, 180);
        }
        if let Some(value) = wire.clutch_sideways_only {
            profile.clutch_sideways_only = value;
        }
        if let Some(value) = wire.clutch_max_blocks {
            profile.clutch_max_blocks = value.clamp(1, 5);
        }
        if let Some(value) = wire.clutch_block_select {
            profile.clutch_block_select = value.clamp(0, 2);
        }
        if let Some(value) = wire.clutch_block_blacklist {
            profile.clutch_block_blacklist = value.trim().chars().take(512).collect();
        }
        if let Some(value) = wire.clutch_restore_slot {
            profile.clutch_restore_slot = value;
        }
        if let Some(value) = wire.clutch_slot_return_delay_ticks {
            profile.clutch_slot_return_delay_ticks = value.clamp(0, 10);
        }
        if let Some(value) = wire.no_hurt_cam_enabled {
            profile.no_hurt_cam_enabled = value;
        }
        if let Some(value) = wire.sprint_enabled {
            profile.sprint_enabled = value;
        }
        if let Some(value) = wire.tnt_timer_enabled {
            profile.tnt_timer_enabled = value;
        }
        if let Some(value) = wire.hit_particles_enabled {
            profile.hit_particles_enabled = value;
        }
        if let Some(value) = wire.jump_circles_enabled {
            profile.jump_circles_enabled = value;
        }
        if let Some(value) = wire.closest_player_mode {
            profile.closest_player_mode = value.clamp(0, 2);
        }
        if let Some(value) = wire.hit_particle_shape {
            profile.hit_particle_shape = value.clamp(0, 2);
        }
        if let Some(value) = wire.hit_particle_count {
            profile.hit_particle_count = value.clamp(4, 32);
        }
        if let Some(value) = wire.jump_circle_radius {
            profile.jump_circle_radius = value.clamp(1, 4);
        }
        if let Some(value) = wire.trajectory_glow {
            profile.trajectory_glow = value.clamp(0, 100);
        }
        if let Some(value) = wire.closest_player_portrait {
            profile.closest_player_portrait = value;
        }
        if let Some(value) = wire.tnt_timer_pulse {
            profile.tnt_timer_pulse = value;
        }
        if let Some(value) = wire.wtap_enabled {
            profile.wtap_enabled = value;
        }
        if let Some(value) = wire.wtap_mode {
            profile.wtap_mode = value.clamp(0, 2);
        }
        if let Some(value) = wire.wtap_chance {
            profile.wtap_chance = value.clamp(0, 100);
        }
        if let Some(value) = wire.wtap_delay_ticks {
            profile.wtap_delay_ticks = value.clamp(0, 10);
        }
        if let Some(value) = wire.wtap_hold_ticks {
            profile.wtap_hold_ticks = value.clamp(1, 10);
        }
        if let Some(value) = wire.wtap_cooldown_ticks {
            profile.wtap_cooldown_ticks = value.clamp(0, 40);
        }
        if let Some(value) = wire.wtap_only_on_ground {
            profile.wtap_only_on_ground = value;
        }
        if let Some(value) = wire.wtap_players_only {
            profile.wtap_players_only = value;
        }
        if let Some(value) = wire.wtap_require_weapon {
            profile.wtap_require_weapon = value;
        }
        if let Some(value) = wire.jump_reset_enabled {
            profile.jump_reset_enabled = value;
        }
        if let Some(value) = wire.hit_select_enabled {
            profile.hit_select_enabled = value;
        }
        if let Some(value) = wire.trajectories_enabled {
            profile.trajectories_enabled = value;
        }
        if let Some(value) = wire.murder_mystery_enabled {
            profile.murder_mystery_enabled = value;
        }
        if let Some(value) = wire.break_progress_enabled {
            profile.break_progress_enabled = value;
        }
        if let Some(value) = wire.radar_enabled {
            profile.radar_enabled = value;
        }
        if let Some(value) = wire.player_esp_enabled {
            profile.player_esp_enabled = value;
        }
        if let Some(value) = wire.pointers_enabled {
            profile.pointers_enabled = value;
        }
        if let Some(value) = wire.fullbright_enabled {
            profile.fullbright_enabled = value;
        }
        if let Some(value) = wire.no_jump_delay_enabled {
            profile.no_jump_delay_enabled = value;
        }
        if let Some(value) = wire.freecam_enabled {
            profile.freecam_enabled = value;
        }
        if let Some(value) = wire.freecam_speed {
            profile.freecam_speed = if value.is_finite() {
                value.clamp(0.2, 5.0)
            } else {
                1.0
            };
        }
        if let Some(value) = wire.freecam_stay_sneaking {
            profile.freecam_stay_sneaking = value;
        }
        if let Some(value) = wire.freecam_disable_on_damage {
            profile.freecam_disable_on_damage = value;
        }
        if let Some(value) = wire.freecam_allow_interact {
            profile.freecam_allow_interact = value;
        }
        if let Some(value) = wire.freecam_show_body {
            profile.freecam_show_body = value;
        }
        if let Some(value) = wire.base_finder_enabled {
            profile.base_finder_enabled = value;
        }
        if let Some(value) = wire.base_finder_range {
            profile.base_finder_range = value.clamp(2, 16);
        }
        if let Some(value) = wire.base_finder_min_score {
            profile.base_finder_min_score = value.clamp(2, 100);
        }
        if let Some(value) = wire.base_finder_min_spawn_dist {
            profile.base_finder_min_spawn_dist = value.clamp(0, 20000);
        }
        if let Some(value) = wire.base_finder_ignore_natural {
            profile.base_finder_ignore_natural = value;
        }
        if let Some(value) = wire.base_finder_columns {
            profile.base_finder_columns = value;
        }
        if let Some(value) = wire.base_finder_tracers {
            profile.base_finder_tracers = value;
        }
        if let Some(value) = wire.base_finder_hud {
            profile.base_finder_hud = value;
        }
        if let Some(value) = wire.base_finder_notify {
            profile.base_finder_notify = value;
        }
        if let Some(value) = wire.base_finder_save_log {
            profile.base_finder_save_log = value;
        }
        if let Some(value) = wire.base_finder_entities {
            profile.base_finder_entities = value;
        }
        if let Some(value) = wire.base_finder_tunnels {
            profile.base_finder_tunnels = value;
        }
        if let Some(value) = wire.base_finder_persist {
            profile.base_finder_persist = value;
        }
        if let Some(value) = wire.base_finder_section_clues {
            profile.base_finder_section_clues = value;
        }
        if let Some(value) = wire.base_finder_light_scan {
            profile.base_finder_light_scan = value;
        }
        if let Some(value) = wire.base_finder_growth_clues {
            profile.base_finder_growth_clues = value;
        }
        if let Some(value) = wire.base_finder_inspect_card {
            profile.base_finder_inspect_card = value;
        }
        if let Some(value) = wire.base_finder_auto_rtp {
            profile.base_finder_auto_rtp = value;
        }
        if let Some(value) = wire.base_finder_rtp_delay_sec {
            profile.base_finder_rtp_delay_sec = value.clamp(10, 120);
        }
        if let Some(value) = wire.mascots_enabled {
            profile.mascots_enabled = value;
        }
        if let Some(value) = wire.mascot_aoko {
            profile.mascot_aoko = value;
        }
        if let Some(value) = wire.mascot_alice {
            profile.mascot_alice = value;
        }
        if let Some(value) = wire.mascot_size {
            profile.mascot_size = value.clamp(1, 5);
        }
        if let Some(value) = wire.jump_reset_chance {
            profile.jump_reset_chance = value.clamp(0, 100);
        }
        if let Some(value) = wire.jump_reset_randomize {
            profile.jump_reset_randomize = value;
        }
        if let Some(value) = wire.jump_reset_delay_ticks {
            profile.jump_reset_delay_ticks = value.clamp(0, 10);
        }
        if let Some(value) = wire.jump_reset_hold_ms {
            profile.jump_reset_hold_ms = value.clamp(20, 500);
        }
        if let Some(value) = wire.jump_reset_cooldown_ticks {
            profile.jump_reset_cooldown_ticks = value.clamp(0, 40);
        }
        if let Some(value) = wire.jump_reset_require_forward {
            profile.jump_reset_require_forward = value;
        }
        if let Some(value) = wire.jump_reset_require_sprinting {
            profile.jump_reset_require_sprinting = value;
        }
        if let Some(value) = wire.jump_reset_require_target {
            profile.jump_reset_require_target = value;
        }
        if let Some(value) = wire.jump_reset_require_weapon {
            profile.jump_reset_require_weapon = value;
        }
        if let Some(value) = wire.jump_reset_require_mouse {
            profile.jump_reset_require_mouse = value;
        }
        if let Some(value) = wire.jump_reset_require_knockback {
            profile.jump_reset_require_knockback = value;
        }
        if let Some(value) = wire.hud_layout {
            profile.hud_layout = value;
        }
        if let Some(value) = wire.module_keys {
            profile.module_keys = value;
        }
        if let Some(value) = wire.theme {
            profile.theme = value;
        }

        profile
    }
}

/// One field of a profile document that could not be read.
///
/// The field keeps its default and the rest of the document loads; this is what the reader
/// saw instead of a value. An empty [`key`](Self::key) means the document itself, not one of
/// its fields.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ProfileProblem {
    /// The document key, spelled as the file spells it (`minCPS`, `killAuraSettings`, ...).
    pub key: String,
    /// What the decoder said about the value.
    pub message: String,
}

impl ProfileProblem {
    /// A problem with the document rather than with one of its fields.
    #[must_use]
    pub fn document(message: impl Into<String>) -> Self {
        Self {
            key: String::new(),
            message: message.into(),
        }
    }
}

impl std::fmt::Display for ProfileProblem {
    fn fmt(&self, formatter: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        if self.key.is_empty() {
            return write!(formatter, "{}", self.message);
        }
        write!(formatter, "{}: {}", self.key, self.message)
    }
}

/// One profile document as read: the profile, its schema version, and everything the reader
/// had to skip.
///
/// [`profile`](Self::profile) is `None` only when the document is not a JSON object, which is
/// the managed `LoadProfile` catch-all. A document with a malformed field still loads — that
/// field at its default — and the field is named in [`problems`](Self::problems), so a caller
/// can report what it cost instead of losing the file.
#[derive(Debug, Clone, PartialEq)]
pub struct ProfileLoad {
    pub profile: Option<Profile>,
    /// The schema version the document declared, `1` when it declared none.
    pub schema_version: i64,
    pub problems: Vec<ProfileProblem>,
}

/// The parts of a document that were not decoded, and the fields that did not fit.
///
/// Every known key is taken out of `remaining` as it is read, so what is left when the wire is
/// built is exactly the part of the document this schema does not know. Reading key by key is
/// also what keeps one malformed value to one field: it is reported and skipped, and the field
/// it belonged to falls back to its default.
struct ProfileFields {
    remaining: serde_json::Map<String, Value>,
    problems: Vec<ProfileProblem>,
}

impl ProfileFields {
    fn new(root: &serde_json::Map<String, Value>) -> Self {
        Self {
            remaining: root.clone(),
            problems: Vec::new(),
        }
    }

    /// The value of `key`, or `None` when it is absent or does not fit `T`.
    ///
    /// `null` reads as absent rather than as a value of the wrong type, which is what the
    /// managed serialiser wrote for an unset property.
    fn take<T: DeserializeOwned>(&mut self, key: &str) -> Option<T> {
        let value = self.remaining.remove(key)?;
        if value.is_null() {
            return None;
        }
        match serde_json::from_value(value) {
            Ok(decoded) => Some(decoded),
            Err(error) => {
                self.problems.push(ProfileProblem {
                    key: key.to_owned(),
                    message: error.to_string(),
                });
                None
            }
        }
    }

    /// The keys no `take` claimed, which are the ones this build does not know.
    ///
    /// [`SCHEMA_VERSION_KEY`] is read separately rather than kept here, so it is written from
    /// [`PROFILE_SCHEMA_VERSION`] and a document cannot carry two of them.
    fn unknown(&mut self) -> BTreeMap<String, Value> {
        self.remaining.remove(SCHEMA_VERSION_KEY);
        std::mem::take(&mut self.remaining).into_iter().collect()
    }
}

/// The schema version a document declares, defaulting to the unversioned v1 shape.
///
/// A `schemaVersion` that is not an integer reads as v1: the migrations are key-shaped, so
/// running them over a document that does not need them is a no-op.
fn schema_version_of(root: &serde_json::Map<String, Value>) -> i64 {
    root.get(SCHEMA_VERSION_KEY)
        .and_then(Value::as_i64)
        .unwrap_or(1)
}

impl<'de> Deserialize<'de> for Profile {
    fn deserialize<D>(deserializer: D) -> Result<Self, D::Error>
    where
        D: serde::Deserializer<'de>,
    {
        let root = Value::deserialize(deserializer)?;
        let Some(object) = root.as_object() else {
            return Err(serde::de::Error::custom("a profile is a JSON object"));
        };
        let mut fields = ProfileFields::new(object);
        let mut profile = Profile::from(ProfileWire::from_root(&mut fields));
        profile.unknown_keys = fields.unknown();
        Ok(profile)
    }
}

/// Name of the internal auto-save slot, hidden from the user-facing config list.
pub const AUTO_SAVE_CONFIG_NAME: &str = "config";

/// Longest config-name stem the manager accepts.
pub const MAX_CONFIG_NAME_LENGTH: usize = 64;

/// Folder name the shipped app used before the rename.
const LEGACY_APP_FOLDER: &str = "LegoClicker";

/// `ProfileManager.GetProfilesDirectory`.
#[must_use]
pub fn get_profiles_directory(app_data: &Path) -> PathBuf {
    app_data.join("Aoko").join("profiles")
}

/// `ProfileManager.GetLegacyProfilesDirectory`.
#[must_use]
pub fn get_legacy_profiles_directory(app_data: &Path) -> PathBuf {
    app_data.join(LEGACY_APP_FOLDER).join("profiles")
}

/// Produces a safe file-name stem from user input.
///
/// Trims, replaces path separators with `_`, strips the characters Windows
/// rejects in a file name (the shipped host is Windows-only), then trims again,
/// drops trailing dots, refuses `.`/`..`, and caps the length at 64.
#[must_use]
pub fn sanitize_config_name(name: Option<&str>) -> String {
    let Some(name) = name else {
        return String::new();
    };
    if name.trim().is_empty() {
        return String::new();
    }

    let replaced = name.trim().replace(['\\', '/'], "_");
    let cleaned: String = replaced
        .chars()
        .filter(|character| !is_invalid_file_name_char(*character))
        .collect();

    let mut cleaned = cleaned.trim().to_owned();
    while cleaned.ends_with('.') {
        cleaned.pop();
    }

    if cleaned == "." || cleaned == ".." {
        return String::new();
    }

    if cleaned.chars().count() > MAX_CONFIG_NAME_LENGTH {
        cleaned = cleaned.chars().take(MAX_CONFIG_NAME_LENGTH).collect();
    }

    cleaned
}

/// `Path.GetInvalidFileNameChars()` on Windows.
fn is_invalid_file_name_char(character: char) -> bool {
    (character as u32) < 32
        || matches!(
            character,
            '"' | '<' | '>' | '|' | ':' | '*' | '?' | '\\' | '/'
        )
}

/// Serialises a profile with camelCase keys and indented output.
///
/// The bytes are **not** reproducible from the managed writer, and chasing that would
/// be wasted work: the eight setter-managed keys are emitted last here (the managed
/// serialiser follows its own property order), and `f32` values print as `8.0` where
/// `.NET` prints `8`. Per section 8 of the migration architecture, key order and float
/// formatting are not part of the profile contract.
///
/// The contract we do hold: every key and every value round-trips. A file written by
/// this function loads back with identical values, a file written by the managed host
/// loads here, and an untouched profile is written identically across saves.
///
/// The document starts with [`SCHEMA_VERSION_KEY`], which the managed reader ignores as an
/// unknown key, and ends with [`Profile::unknown_keys`], so a key this build does not know
/// survives the round trip. A value the profile was loaded with but could not decode is gone:
/// the field it belonged to is at its default by then.
#[must_use]
pub fn to_profile_json(profile: &Profile) -> String {
    // A programmatic nested edit (a `KillAuraSettings` setter) cannot reach the flat fields on
    // the profile, so mirror the nested values onto them before writing. A save therefore
    // writes consistent flat and nested Kill Aura values, and the flat-authoritative load
    // reads back exactly what was written.
    let mut normalized = profile.clone();
    mirror_kill_aura_to_flat(&mut normalized);
    serde_json::to_string_pretty(&ProfileDocument {
        schema_version: PROFILE_SCHEMA_VERSION,
        profile: &normalized,
    })
    .unwrap_or_default()
}

/// The document [`to_profile_json`] writes: the schema version, then the profile's own keys in
/// declaration order, then the keys it does not know.
#[derive(Serialize)]
struct ProfileDocument<'a> {
    #[serde(rename = "schemaVersion")]
    schema_version: i64,
    #[serde(flatten)]
    profile: &'a Profile,
}

/// Reads a profile document and runs the one-way migrations, reporting every field it had to
/// skip.
///
/// The returned [`ProfileLoad::profile`] is `None` only when the document is not a JSON object,
/// matching `LoadProfile`'s catch-all. A field with the wrong type is reported in
/// [`ProfileLoad::problems`] and keeps its default, so one bad value costs one field rather than
/// the file.
///
/// The v1 migrations run only for a versionless document, the shape the managed host wrote;
/// re-running them over a versioned document would rewrite values the user has since changed.
/// The Kill Aura flat-field reconciliation is an invariant rather than a v1 shape migration: it
/// runs on every load from v2 onwards (and after a v1 migration), so a v2 or v3 document whose
/// nested `killAuraSettings` object went stale loads with the flat controls taking effect.
#[must_use]
pub fn load_profile(json: &str) -> ProfileLoad {
    load_profile_document(json, true)
}

/// Loads a document with explicit precedence for the flat Kill Aura fields.
///
/// `flat_kill_aura_wins` is true for ordinary loads, where the settings card's flat fields are
/// authoritative. A patch that replaces `killAuraSettings` without touching a flat field passes
/// false so the nested object it just wrote wins and is then mirrored onto the flat fields.
fn load_profile_document(json: &str, flat_kill_aura_wins: bool) -> ProfileLoad {
    let Ok(root) = serde_json::from_str::<Value>(json) else {
        return ProfileLoad {
            profile: None,
            schema_version: PROFILE_SCHEMA_VERSION,
            problems: vec![ProfileProblem::document("the file is not JSON")],
        };
    };
    let Some(object) = root.as_object() else {
        return ProfileLoad {
            profile: None,
            schema_version: PROFILE_SCHEMA_VERSION,
            problems: vec![ProfileProblem::document(
                "the document is not a JSON object",
            )],
        };
    };

    let schema_version = schema_version_of(object);
    let mut fields = ProfileFields::new(object);
    let mut profile = Profile::from(ProfileWire::from_root(&mut fields));
    profile.unknown_keys = fields.unknown();
    if schema_version < 2 {
        migrate_silent_aura_to_kill_aura(&root, &mut profile);
        migrate_flat_kill_aura_settings(&root, &mut profile);
    }
    let flat_wins = flat_kill_aura_wins && schema_version >= 2;
    normalize_kill_aura_settings(&mut profile, flat_wins);

    ProfileLoad {
        profile: Some(profile),
        schema_version,
        problems: fields.problems,
    }
}

/// Whether a patch key is one of the flat fields the Kill Aura settings card edits.
fn is_flat_kill_aura_key(key: &str) -> bool {
    matches!(
        key,
        "killAuraRange"
            | "killAuraMinCps"
            | "killAuraMaxCps"
            | "killAuraFov"
            | "killAuraRotMode"
            | "killAuraRequirePress"
            | "killAuraWeaponsOnly"
            | "killAuraTargetMode"
            | "killAuraClickMode"
    )
}

/// [`load_profile`] without the report: the profile, or `None` when the document is not a JSON
/// object.
///
/// A malformed field still loads at its default here; a caller that wants to know which field
/// it was, and what the decoder said, uses [`load_profile`].
#[must_use]
pub fn load_profile_from_json(json: &str) -> Option<Profile> {
    load_profile(json).profile
}

/// Carries forward only SilentAura values with identical OpenMyau semantics.
pub fn migrate_silent_aura_to_kill_aura(root: &Value, profile: &mut Profile) {
    profile.module_keys.remove("silentaura");

    let silent_enabled = matches!(root.get("silentAuraEnabled"), Some(Value::Bool(true)));
    if !silent_enabled || profile.kill_aura_enabled {
        return;
    }

    profile.kill_aura_enabled = true;

    if let Some(range) = root.get("silentAuraRange").and_then(Value::as_f64) {
        // The managed `TryGetSingle` refuses a value that is not a float32.
        if let Ok(range) = serde_json::from_value::<f32>(Value::from(range)) {
            profile.kill_aura_settings.set_attack_range(range);
        }
    }
    if let Some(min_cps) = root.get("silentAuraMinCps").and_then(Value::as_f64) {
        if let Ok(min_cps) = serde_json::from_value::<f32>(Value::from(min_cps)) {
            profile
                .kill_aura_settings
                .set_min_cps(round_half_even(min_cps) as i32);
        }
    }
    if let Some(max_cps) = root.get("silentAuraMaxCps").and_then(Value::as_f64) {
        if let Ok(max_cps) = serde_json::from_value::<f32>(Value::from(max_cps)) {
            profile
                .kill_aura_settings
                .set_max_cps(round_half_even(max_cps) as i32);
        }
    }
}

/// Migrates the pre-nesting flat kill-aura fields into `killAuraSettings`, only
/// when the profile has no nested object yet.
pub fn migrate_flat_kill_aura_settings(root: &Value, profile: &mut Profile) {
    if root.get("killAuraSettings").is_some() {
        return;
    }

    let attack_range = profile.kill_aura_range;
    let sort = profile.kill_aura_target_mode.clone();
    let switch_delay = profile.kill_aura_switch_delay_ms;
    let min_cps = profile.kill_aura_min_cps;
    let max_cps = profile.kill_aura_max_cps;
    let fov = profile.kill_aura_fov;
    let rotations = flat_rot_mode_to_nested(&profile.kill_aura_rot_mode).unwrap_or("silent");
    let require_press = profile.kill_aura_require_press;
    let weapons_only = profile.kill_aura_weapons_only;

    let settings = &mut profile.kill_aura_settings;
    settings.set_attack_range(attack_range);
    // Old flat files used `killAuraTargetMode` for the target sort (`distance` / `health`);
    // the current settings card uses the same key for `single` / `switch`, which maps to
    // `mode` in [`normalize_kill_aura_settings`]. An aligned default is no longer a sort
    // value, so only the legacy vocabulary moves `sort`.
    if matches!(
        sort.trim().to_ascii_lowercase().as_str(),
        "distance" | "health" | "hurttime" | "fov"
    ) {
        settings.set_sort(&sort);
    }
    settings.set_switch_delay(switch_delay);
    settings.set_min_cps(round_half_even(min_cps) as i32);
    settings.set_max_cps(round_half_even(max_cps) as i32);
    settings.set_fov(fov);
    settings.set_rotations(rotations);
    settings.set_require_press(require_press);
    settings.set_weapons_only(weapons_only);
}

/// Maps a flat `killAuraRotMode` value to the nested `rotations` allow-list.
///
/// The managed host wrote `legit`, `lock` and `silent`; the settings card offers `silent` and
/// `client`, where `client` is the visible client-side rotation (`legit`). Nested spellings
/// pass through so a programmatic nested edit survives a save/load round trip.
fn flat_rot_mode_to_nested(value: &str) -> Option<&'static str> {
    match value.trim().to_ascii_lowercase().as_str() {
        "none" => Some("none"),
        "legit" | "client" => Some("legit"),
        "silent" => Some("silent"),
        "lock" | "lockview" => Some("lockview"),
        "liquidbounce" => Some("liquidbounce"),
        "hypixel" => Some("hypixel"),
        "grok" => Some("grok"),
        _ => None,
    }
}

/// Maps a flat `killAuraClickMode` value to the nested `cps_mode` allow-list.
///
/// `normal` and `cooldown` both pace attacks over the Min/Max CPS window (`normal`); `record`
/// selects the recorded click pattern. Legacy managed values (`packet`, `click`, `cps`) used
/// the CPS window too.
fn flat_click_mode_to_nested(value: &str) -> Option<&'static str> {
    match value.trim().to_ascii_lowercase().as_str() {
        "record" => Some("record"),
        "cooldown" | "normal" | "packet" | "click" | "cps" => Some("normal"),
        _ => None,
    }
}

/// Applies the nine flat Kill Aura fields the settings card owns to the nested settings.
fn apply_flat_kill_aura_to_nested(profile: &mut Profile) {
    let attack_range = profile.kill_aura_range;
    let min_cps = round_half_even(profile.kill_aura_min_cps) as i32;
    let max_cps = round_half_even(profile.kill_aura_max_cps) as i32;
    let fov = profile.kill_aura_fov;
    let rotations = flat_rot_mode_to_nested(&profile.kill_aura_rot_mode).unwrap_or("silent");
    let require_press = profile.kill_aura_require_press;
    let weapons_only = profile.kill_aura_weapons_only;
    let target_mode = profile.kill_aura_target_mode.clone();
    let click_mode = flat_click_mode_to_nested(&profile.kill_aura_click_mode).unwrap_or("normal");

    let settings = &mut profile.kill_aura_settings;
    settings.set_attack_range(attack_range);
    settings.set_min_cps(min_cps);
    settings.set_max_cps(max_cps);
    settings.set_fov(fov);
    settings.set_rotations(rotations);
    settings.set_require_press(require_press);
    settings.set_weapons_only(weapons_only);
    match target_mode.trim().to_ascii_lowercase().as_str() {
        "single" => {
            settings.set_mode("single");
        }
        "switch" => {
            settings.set_mode("switch");
        }
        // Legacy `distance` / `health` values were handled by
        // `migrate_flat_kill_aura_settings`; never overwrite the nested sort/mode with them.
        _ => {}
    }
    settings.set_cps_mode(click_mode);
}

/// Canonicalises flat fields from the nested settings after a reconciliation or save.
fn mirror_kill_aura_to_flat(profile: &mut Profile) {
    let (
        attack_range,
        min_cps,
        max_cps,
        fov,
        rotations,
        require_press,
        weapons_only,
        mode,
        cps_mode,
    ) = {
        let settings = &profile.kill_aura_settings;
        (
            settings.attack_range(),
            settings.min_cps(),
            settings.max_cps(),
            settings.fov(),
            settings.rotations().to_owned(),
            settings.require_press(),
            settings.weapons_only(),
            settings.mode().to_owned(),
            settings.cps_mode().to_owned(),
        )
    };
    let current_rot = profile.kill_aura_rot_mode.clone();
    let current_click = profile.kill_aura_click_mode.clone();
    let rot_mode = if flat_rot_mode_to_nested(&current_rot) == Some(rotations.as_str()) {
        current_rot
    } else {
        rotations
    };
    let click_mode = if flat_click_mode_to_nested(&current_click) == Some(cps_mode.as_str()) {
        current_click
    } else {
        cps_mode
    };

    profile.kill_aura_range = attack_range;
    profile.kill_aura_min_cps = min_cps as f32;
    profile.kill_aura_max_cps = max_cps as f32;
    profile.kill_aura_fov = fov;
    profile.kill_aura_rot_mode = rot_mode;
    profile.kill_aura_require_press = require_press;
    profile.kill_aura_weapons_only = weapons_only;
    profile.kill_aura_target_mode = mode;
    profile.kill_aura_click_mode = click_mode;
}

/// Keeps the flat Kill Aura controls and the nested `killAuraSettings` object in agreement.
///
/// With `flat_wins`, the nine flat fields are mirrored into the nested object first; either way
/// the nested fields are then mirrored back onto the flat fields so clamps and value cascades
/// show up on both sides. Nested fields the flat controls do not represent are never touched.
fn normalize_kill_aura_settings(profile: &mut Profile, flat_wins: bool) {
    if flat_wins {
        apply_flat_kill_aura_to_nested(profile);
    }
    mirror_kill_aura_to_flat(profile);
}

/// `MathF.Round`, which rounds half to even.
fn round_half_even(value: f32) -> f32 {
    let floor = value.floor();
    let fraction = value - floor;
    if (fraction - 0.5).abs() < f32::EPSILON {
        if (floor as i64) % 2 == 0 {
            floor
        } else {
            floor + 1.0
        }
    } else {
        value.round()
    }
}

/// The result of applying a partial profile document over an existing profile.
///
/// [`profile`](Self::profile) is `None` when the patch was refused — a non-object, or a key
/// this schema does not know — and then [`unknown`](Self::unknown) or
/// [`problems`](Self::problems) says which.
#[derive(Debug, Clone, PartialEq)]
pub struct ProfilePatch {
    /// The clamped profile, or `None` when the patch was refused.
    pub profile: Option<Profile>,
    /// Keys the document does not carry. A patch naming one is refused whole.
    pub unknown: Vec<String>,
    /// What the loader reported while decoding, e.g. a value of the wrong type.
    pub problems: Vec<String>,
}

/// Applies a partial profile document over `current`, clamping exactly like a file load.
///
/// The one path a settings control takes: `aoko-tauri`'s `updateProfile` receives the keys the
/// user moved, merges them into the current document and runs the result through
/// [`load_profile`], so a slider drag is validated by the same code that validates a config
/// file on disk. That is deliberate — a second per-field clamp table would be a second answer
/// to "what is the maximum reach distance", and the two would drift.
///
/// A patch naming a key the document does not carry is refused **whole** rather than applied
/// partially: a typo must not persist the fields around it while the field the user moved is
/// silently dropped.
#[must_use]
pub fn apply_patch(current: &Profile, patch: &Value) -> ProfilePatch {
    let Some(patch) = patch.as_object() else {
        return ProfilePatch {
            profile: None,
            unknown: Vec::new(),
            problems: vec!["the patch is not a JSON object".to_owned()],
        };
    };

    // Start from a document whose two Kill Aura halves agree, so a nested edit made through the
    // Rust setter is not lost to a stale flat copy when this patch moves an unrelated field.
    let mut base = current.clone();
    mirror_kill_aura_to_flat(&mut base);
    let mut document = match serde_json::to_value(ProfileDocument {
        schema_version: PROFILE_SCHEMA_VERSION,
        profile: &base,
    }) {
        Ok(Value::Object(document)) => document,
        _ => {
            return ProfilePatch {
                profile: None,
                unknown: Vec::new(),
                problems: vec!["the current profile did not serialise to an object".to_owned()],
            }
        }
    };

    let touches_nested = patch.contains_key("killAuraSettings");
    let touches_flat = patch.keys().any(|key| is_flat_kill_aura_key(key));
    let known: Vec<String> = document.keys().cloned().collect();
    let mut unknown: Vec<String> = Vec::new();
    for (key, value) in patch {
        if !known.iter().any(|existing| existing == key) {
            unknown.push(key.clone());
            continue;
        }
        document.insert(key.clone(), value.clone());
    }
    if !unknown.is_empty() {
        unknown.sort();
        return ProfilePatch {
            profile: None,
            unknown,
            problems: Vec::new(),
        };
    }
    let text = serde_json::to_string(&Value::Object(document)).unwrap_or_default();
    // Flat keys are the card's controls and win when present; a patch that only replaces the
    // nested object is mirrored onto the flat fields instead of being overwritten by them.
    let flat_wins = !(touches_nested && !touches_flat);
    let loaded = load_profile_document(&text, flat_wins);
    ProfilePatch {
        profile: loaded.profile,
        unknown,
        problems: loaded.problems.iter().map(ToString::to_string).collect(),
    }
}

/// The `updateProfile` patch keys: every key a profile document carries.
///
/// Read from a default profile's own document, so the list cannot drift from the schema. The
/// IPC contract test compares this with the TypeScript `ProfilePatchKey` union.
#[must_use]
pub fn patch_keys() -> Vec<String> {
    match serde_json::to_value(ProfileDocument {
        schema_version: PROFILE_SCHEMA_VERSION,
        profile: &Profile::default(),
    }) {
        Ok(Value::Object(document)) => document.keys().cloned().collect(),
        _ => Vec::new(),
    }
}

#[cfg(test)]
mod keybind_tests {
    use super::*;

    #[test]
    fn default_theme_preserves_saved_choices() {
        assert_eq!(Profile::default().gui_theme, "Sundown");
        assert_eq!(
            load_profile_from_json("{}").expect("old profile").gui_theme,
            "Sundown"
        );
        assert_eq!(
            load_profile_from_json(r#"{"guiTheme":"Frost Night"}"#)
                .expect("saved profile")
                .gui_theme,
            "Frost Night"
        );
    }

    #[test]
    fn throwpot_defaults_and_limits_survive_profile_patches() {
        let old = load_profile_from_json("{}").expect("old profile");
        assert_eq!(old.throwpot_mode, 1);
        assert_eq!(old.throwpot_max_throws, 9);
        assert_eq!(old.throwpot_interval_ticks, 4);
        assert!(!old.throwpot_require_look_down);
        let patch = serde_json::json!({
            "throwpotMode": 9, "throwpotMaxThrows": 0, "throwpotIntervalTicks": 99,
            "throwpotRequireLookDown": true
        });
        let saved = apply_patch(&old, &patch).profile.expect("valid patch");
        let p = apply_patch(&saved, &serde_json::json!({}))
            .profile
            .expect("round trip");
        assert_eq!(p.throwpot_mode, 2);
        assert_eq!(p.throwpot_max_throws, 1);
        assert_eq!(p.throwpot_interval_ticks, 10);
        assert!(p.throwpot_require_look_down);
    }

    #[test]
    fn auto_rod_options_clamp_and_round_trip() {
        let defaults = load_profile_from_json("{}").expect("old profile");
        assert_eq!(defaults.auto_rod_cast_delay_ticks, 2);
        assert_eq!(defaults.auto_rod_projectile_mode, 0);
        assert_eq!(defaults.auto_rod_delay_variation, 0);
        assert!(!defaults.auto_rod_skip_on_entity && !defaults.auto_rod_switch_to_weapon);
        assert!(!defaults.auto_rod_adaptive_extension);
        assert!(!defaults.auto_rod_release_on_hit_miss);
        let patch = serde_json::json!({
            "autoRodCastDelayTicks": 0, "autoRodProjectileMode": 9,
            "autoRodDelayVariation": 99, "autoRodSkipOnEntity": true,
            "autoRodSwitchToWeapon": true, "autoRodAdaptiveExtension": true,
            "autoRodReleaseOnHitMiss": true
        });
        let next = apply_patch(&defaults, &patch).profile.expect("valid patch");
        let p = apply_patch(&next, &serde_json::json!({}))
            .profile
            .expect("round trip");
        assert_eq!(p.auto_rod_cast_delay_ticks, 2);
        assert_eq!(p.auto_rod_projectile_mode, 2);
        assert_eq!(p.auto_rod_delay_variation, 3);
        assert!(p.auto_rod_skip_on_entity && p.auto_rod_switch_to_weapon);
        assert!(p.auto_rod_adaptive_extension);
        assert!(p.auto_rod_release_on_hit_miss);
    }

    #[test]
    fn backtrack_patch_clamps_and_round_trips() {
        let defaults = load_profile_from_json("{}").expect("old profile");
        assert!(!defaults.backtrack_enabled);
        assert!(defaults.backtrack_retreat_only && defaults.backtrack_release_on_hit);
        assert_eq!(defaults.backtrack_delay_ms, 120);
        let patch = serde_json::json!({
            "backtrackEnabled": true, "backtrackDelayMs": 900, "backtrackCooldownMs": -1,
            "backtrackMinRange": 3.5, "backtrackMaxRange": 2.0, "backtrackWeaponOnly": true,
            "backtrackRetreatOnly": false, "backtrackReleaseOnHit": false,
            "backtrackShowPosition": false
        });
        let next = apply_patch(&defaults, &patch)
            .profile
            .expect("accepted patch");
        let saved = load_profile_from_json(&to_profile_json(&next)).expect("saved profile");
        assert!(saved.backtrack_enabled && saved.backtrack_weapon_only);
        assert!(!saved.backtrack_retreat_only && !saved.backtrack_release_on_hit);
        assert!(!saved.backtrack_show_position);
        assert_eq!(saved.backtrack_delay_ms, 500);
        assert_eq!(saved.backtrack_cooldown_ms, 0);
        assert_eq!(
            (saved.backtrack_min_range, saved.backtrack_max_range),
            (3.5, 3.5)
        );
    }

    #[test]
    fn automace_patch_clamps_and_round_trips() {
        let patch = serde_json::json!({
            "autoMaceEnabled": true,
            "autoMaceMinFallDistance": 999,
            "autoMaceMinCooldownScale": -4,
            "autoMaceOnlyWithMace": false
        });
        let next = apply_patch(&Profile::default(), &patch)
            .profile
            .expect("accepted patch");
        assert!(next.auto_mace_enabled);
        assert!(!next.auto_mace_only_with_mace);
        assert_eq!(next.auto_mace_min_fall_distance(), 500);
        assert_eq!(next.auto_mace_min_cooldown_scale(), 0);
        let document = serde_json::to_value(&next).expect("serialize profile");
        assert_eq!(document["autoMaceMinFallDistance"], 500);
        assert_eq!(document["autoMaceMinCooldownScale"], 0);
    }

    #[test]
    fn clutch_patch_clamps_and_round_trips() {
        let start = Profile::default();
        assert!(!start.clutch_enabled && !start.clutch_damage_only);
        assert!(start.clutch_auto_select && start.clutch_restore_look);
        assert!(start.clutch_restore_slot);
        assert!(
            !start.clutch_void_only && !start.clutch_lethal_fall && !start.clutch_require_backwards
        );
        assert!(!start.clutch_sideways_only);
        assert_eq!(start.clutch_min_drop, 3);
        assert_eq!(start.clutch_aim_speed, 90);
        assert_eq!(start.clutch_snapback_delay_ticks, 0);
        assert_eq!(start.clutch_snapback_speed, 180);
        assert_eq!(start.clutch_max_blocks, 1);
        assert_eq!(start.clutch_block_select, 0);
        assert_eq!(start.clutch_block_blacklist, "");
        assert_eq!(start.clutch_slot_return_delay_ticks, 0);
        assert_eq!(start.clutch_action_key, 0);
        let patch = serde_json::json!({
            "clutchEnabled": true, "clutchMinDrop": 12, "clutchDamageOnly": true,
            "clutchAutoSelect": false, "clutchRestoreLook": false,
            "clutchVoidOnly": true, "clutchLethalFall": true, "clutchRequireBackwards": true,
            "clutchAimSpeed": 1, "clutchSnapbackDelayTicks": 99, "clutchSnapbackSpeed": 999,
            "clutchSidewaysOnly": true, "clutchMaxBlocks": 9, "clutchBlockSelect": 7,
            "clutchBlockBlacklist": " obsidian, end_stone ",
            "clutchRestoreSlot": false, "clutchSlotReturnDelayTicks": -3,
            "clutchActionKey": 0x43
        });
        let next = apply_patch(&start, &patch).profile.expect("accepted patch");
        assert_eq!(next.clutch_min_drop, 8);
        assert_eq!(next.clutch_aim_speed, 5);
        assert_eq!(next.clutch_snapback_delay_ticks, 10);
        assert_eq!(next.clutch_snapback_speed, 180);
        assert_eq!(next.clutch_max_blocks, 5);
        assert_eq!(next.clutch_block_select, 2);
        assert_eq!(next.clutch_block_blacklist, "obsidian, end_stone");
        assert_eq!(next.clutch_slot_return_delay_ticks, 0);
        let saved = serde_json::to_value(&next).unwrap();
        let loaded: Profile = serde_json::from_value(saved).unwrap();
        assert!(loaded.clutch_enabled && loaded.clutch_damage_only);
        assert!(
            !loaded.clutch_auto_select
                && !loaded.clutch_restore_look
                && !loaded.clutch_restore_slot
        );
        assert!(
            loaded.clutch_void_only && loaded.clutch_lethal_fall && loaded.clutch_require_backwards
        );
        assert!(loaded.clutch_sideways_only);
        assert_eq!(loaded.clutch_min_drop, 8);
        assert_eq!(loaded.clutch_aim_speed, 5);
        assert_eq!(loaded.clutch_snapback_delay_ticks, 10);
        assert_eq!(loaded.clutch_snapback_speed, 180);
        assert_eq!(loaded.clutch_max_blocks, 5);
        assert_eq!(loaded.clutch_block_select, 2);
        assert_eq!(loaded.clutch_block_blacklist, "obsidian, end_stone");
        assert_eq!(loaded.clutch_slot_return_delay_ticks, 0);
        assert_eq!(loaded.clutch_action_key, 0x43);
    }

    #[test]
    fn blockin_delay_patch_clamps_and_round_trips() {
        let next = apply_patch(
            &Profile::default(),
            &serde_json::json!({ "blockInEnabled": true, "blockInDelayMs": -5 }),
        )
        .profile
        .expect("accepted patch");
        assert!(next.block_in_enabled);
        assert_eq!(next.block_in_delay_ms(), 0);
        let document = serde_json::to_value(&next).expect("serialize profile");
        assert_eq!(document["blockInDelayMs"], 0);

        let low = apply_patch(
            &Profile::default(),
            &serde_json::json!({ "blockInDelayMs": 1 }),
        )
        .profile
        .expect("accepted patch");
        assert_eq!(low.block_in_delay_ms(), 1);
        let document = serde_json::to_value(&low).expect("serialize profile");
        assert_eq!(document["blockInDelayMs"], 1);

        let high = apply_patch(
            &Profile::default(),
            &serde_json::json!({ "blockInDelayMs": 9999 }),
        )
        .profile
        .expect("accepted patch");
        assert_eq!(high.block_in_delay_ms(), 1000);
    }

    #[test]
    fn jump_reset_settings_clamp_and_round_trip() {
        let next = apply_patch(
            &Profile::default(),
            &serde_json::json!({
                "jumpResetChance": 150,
                "jumpResetRandomize": false,
                "jumpResetDelayTicks": 99,
                "jumpResetHoldMs": 1,
                "jumpResetCooldownTicks": 99,
                "jumpResetRequireForward": false,
                "jumpResetRequireSprinting": true,
                "jumpResetRequireTarget": true,
                "jumpResetRequireWeapon": true,
                "jumpResetRequireMouse": true,
                "jumpResetRequireKnockback": false,
            }),
        )
        .profile
        .expect("accepted patch");
        assert_eq!(next.jump_reset_chance, 100);
        assert!(!next.jump_reset_randomize);
        assert_eq!(next.jump_reset_delay_ticks, 10);
        assert_eq!(next.jump_reset_hold_ms, 20);
        assert_eq!(next.jump_reset_cooldown_ticks, 40);
        assert!(!next.jump_reset_require_forward);
        assert!(next.jump_reset_require_sprinting);
        assert!(next.jump_reset_require_target);
        assert!(next.jump_reset_require_weapon);
        assert!(next.jump_reset_require_mouse);
        assert!(!next.jump_reset_require_knockback);

        let document = serde_json::to_value(&next).expect("serialize profile");
        assert_eq!(document["jumpResetChance"], 100);
        assert_eq!(document["jumpResetRandomize"], false);
        assert_eq!(document["jumpResetDelayTicks"], 10);
        assert_eq!(document["jumpResetHoldMs"], 20);
        assert_eq!(document["jumpResetCooldownTicks"], 40);
        assert_eq!(document["jumpResetRequireForward"], false);
        assert_eq!(document["jumpResetRequireKnockback"], false);
    }

    #[test]
    fn a_key_already_held_reports_its_owner_so_a_second_bind_can_be_refused() {
        let mut profile = Profile::default();
        profile.module_keys.insert("autoclicker".to_owned(), 0x41);
        profile.auto_rod_action_key = 0x52;
        profile.block_in_action_key = 0x42;

        assert_eq!(
            profile.keybind_owner(0x41).as_deref(),
            Some("module:autoclicker")
        );
        assert_eq!(
            profile.keybind_owner(0x52).as_deref(),
            Some("action:autoRod")
        );
        assert_eq!(
            profile.keybind_owner(0x42).as_deref(),
            Some("action:blockIn")
        );
        assert_eq!(
            profile.keybind_owner(0x99),
            None,
            "an unbound key owns nothing"
        );
        assert_eq!(
            profile.keybind_owner(0),
            None,
            "zero is the unbind sentinel"
        );
        assert_eq!(profile.keybind_owner(-1), None);
    }

    #[test]
    fn the_block_in_action_key_round_trips_through_a_patch_and_a_saved_document() {
        let patched = apply_patch(
            &Profile::default(),
            &serde_json::json!({ "blockInActionKey": 0x42 }),
        )
        .profile
        .expect("accepted patch");
        assert_eq!(patched.block_in_action_key, 0x42);

        let saved = to_profile_json(&patched);
        let document: Value = serde_json::from_str(&saved).expect("a saved profile is JSON");
        assert_eq!(document["blockInActionKey"], 0x42);
        let reloaded = load_profile(&saved).profile.expect("the save loads");
        assert_eq!(reloaded.block_in_action_key, 0x42);
    }

    #[test]
    fn a_clicked_button_and_a_keyboard_key_share_one_table() {
        // The capture stores `VK_XBUTTON1` for a mouse side button, so the rule has to answer
        // for a code that is a button as well as a keystroke.
        let mut profile = Profile::default();
        profile.module_keys.insert("triggerbot".to_owned(), 0x05);
        assert_eq!(
            profile.keybind_owner(0x05).as_deref(),
            Some("module:triggerbot")
        );
    }
}

#[cfg(test)]
mod apply_patch_tests {
    #[test]
    fn only_opted_in_profiles_restore_valid_learned_speeds() {
        let mut p = Profile::default();
        p.aim_assist_memory[0] = [(0.8, 24), (45.0, 2)];
        let reload = |p: &Profile| load_profile_from_json(&to_profile_json(p)).expect("reload");
        assert_eq!(reload(&p).aim_assist_memory, AimMemory::default());
        p.aim_assist_remember = true;
        assert_eq!(reload(&p).aim_assist_memory[0], [(0.8, 24), (0.0, 0)]);
    }

    #[test]
    fn friends_and_targeting_round_trip() {
        let patch = serde_json::json!({"friends":[" Alice ", "aLiCe", "Bob_2", "not a name", ""],
            "aimAssistIgnoreFriends":true, "aimAssistIgnoreInvisible":true,
            "aimAssistIgnoreTeams":true, "aimAssistVisibleOnly":true,
            "aimAssistPriority":9,"aimAssistArea":8,"aimAssistSwitchDelayMs":1500});
        let first = apply_patch(&Profile::default(), &patch)
            .profile
            .expect("valid patch");
        let p = apply_patch(&first, &serde_json::json!({}))
            .profile
            .expect("reload");
        assert_eq!(p.friends, ["Alice", "Bob_2"]);
        assert!(
            p.aim_assist_ignore_friends
                && p.aim_assist_ignore_teams
                && p.aim_assist_ignore_invisible
                && p.aim_assist_visible_only
        );
        assert_eq!(
            (
                p.aim_assist_priority,
                p.aim_assist_area,
                p.aim_assist_switch_delay_ms
            ),
            (3, 5, 1000)
        );
    }

    #[test]
    fn adaptive_aim_settings_round_trip_and_clamp() {
        let base = Profile::default();
        assert!(!base.aim_assist_advanced);
        let patch = serde_json::json!({"aimAssistAdvanced":true, "aimAssistLearning":false,
            "aimAssistInfluence":125, "aimAssistVertical":-4});
        let next = apply_patch(&base, &patch).profile.expect("valid patch");
        assert!(next.aim_assist_advanced && !next.aim_assist_learning);
        assert_eq!(
            (next.aim_assist_influence, next.aim_assist_vertical),
            (100, 0)
        );
        let saved = apply_patch(&next, &serde_json::json!({}))
            .profile
            .expect("reload");
        assert!(saved.aim_assist_advanced && !saved.aim_assist_learning);
        assert_eq!(
            (saved.aim_assist_influence, saved.aim_assist_vertical),
            (100, 0)
        );
    }

    use super::*;

    #[test]
    fn a_moved_slider_is_clamped_by_the_same_rules_a_file_load_uses() {
        let current = Profile::default();
        let patch = serde_json::json!({ "autoRodExtensionTicks": 999 });
        let applied = apply_patch(&current, &patch);
        let profile = applied.profile.expect("a known key applies");
        assert!(applied.problems.is_empty());
        assert_eq!(
            profile.auto_rod_extension_ticks(),
            40,
            "clamped to the maximum"
        );

        let under = apply_patch(
            &current,
            &serde_json::json!({ "autoRodExtensionTicks": -5 }),
        );
        assert_eq!(
            under
                .profile
                .expect("a known key applies")
                .auto_rod_extension_ticks(),
            1,
            "clamped to the minimum"
        );
    }

    #[test]
    fn a_patch_naming_a_key_the_schema_does_not_carry_is_refused_whole() {
        let current = Profile::default();
        let before = to_profile_json(&current);
        let applied = apply_patch(
            &current,
            &serde_json::json!({ "guiTheme": "Nord", "notAProfileKey": 1 }),
        );
        assert!(applied.profile.is_none(), "nothing is applied");
        assert_eq!(applied.unknown, vec!["notAProfileKey".to_owned()]);
        assert_eq!(
            to_profile_json(&current),
            before,
            "the current profile is untouched"
        );
    }

    #[test]
    fn a_patch_of_the_wrong_shape_is_a_problem_not_a_panic() {
        let applied = apply_patch(&Profile::default(), &serde_json::json!([1, 2, 3]));
        assert!(applied.profile.is_none());
        assert_eq!(applied.problems.len(), 1);
    }

    #[test]
    fn the_patch_keys_are_the_document_keys_and_cover_the_settings_cards() {
        let keys = patch_keys();
        for key in [
            "guiTheme",
            "moduleKeys",
            "autoRodActionKey",
            "throwpotActionKey",
            "blockInActionKey",
        ] {
            assert!(
                keys.iter().any(|existing| existing == key),
                "{key} must be patchable"
            );
        }
        // Every catalog setting's frame key is a document key, which is what lets a settings
        // card patch its own value without a per-field table in the host. The catalog's
        // `property` is the clicker property name and is *not* the document key:
        // `VelocityHorizontal` is stored as `velocityHorizontal`.
        for entry in crate::module_catalog::ALL {
            for setting in entry.settings {
                assert!(
                    keys.iter().any(|existing| existing == setting.wire_key),
                    "{}::{} is not a patch key",
                    entry.id,
                    setting.wire_key
                );
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    /// Every save stamps the version, on the profile's own document rather than around it.
    #[test]
    fn a_saved_document_carries_the_schema_version() {
        let document = serde_json::from_str::<Value>(&to_profile_json(&Profile::default()))
            .expect("a saved profile is JSON");

        assert_eq!(
            document.get(SCHEMA_VERSION_KEY).and_then(Value::as_i64),
            Some(PROFILE_SCHEMA_VERSION)
        );
        assert_eq!(
            document.get("name").and_then(Value::as_str),
            Some("Default"),
            "the version joins the profile's keys instead of wrapping them"
        );
        assert!(
            document.get("unknownKeys").is_none(),
            "the unknown-key map is flattened into the document, not nested under a key"
        );
    }

    /// The eight v2 keys did not exist before this change, so a profile the shipping build
    /// saved carries none of them. This test builds exactly that document - the current
    /// default serialised with the v2 keys removed, which is the pre-v2 shape - loads it,
    /// and pins every v2 setting at its legacy value.
    ///
    /// The removal is what makes it genuine: asserting on a literal that merely omits the
    /// keys would still pass if the keys had never been added, and a document built from
    /// `Profile::default()` would carry every other key the shipping build wrote.
    #[test]
    fn a_pre_v2_profile_loads_with_every_v2_setting_at_its_legacy_value() {
        const V2_KEYS: [&str; 8] = [
            "autoTotemPrediction",
            "autoTotemPredictionMargin",
            "autoTotemOffhandMode",
            "autoTotemRefill",
            "triggerbotCooldownAware",
            "triggerbotMinCooldownScale",
            "triggerbotOnlyCrit",
            "triggerbotReactionJitterMs",
        ];

        let mut document = serde_json::from_str::<Value>(&to_profile_json(&Profile::default()))
            .expect("a saved profile is JSON");
        let object = document
            .as_object_mut()
            .expect("a saved profile is an object");
        for key in V2_KEYS {
            assert!(
                object.remove(key).is_some(),
                "{key} is not in the document this build writes"
            );
            assert!(!object.contains_key(key), "{key} survived its own removal");
        }
        // The rest of the pre-v2 shape is untouched, so the only thing this fixture omits
        // is the change under test.
        assert!(object.contains_key("autoTotemBehaviorMode"));
        assert!(object.contains_key("triggerbotRequireClick"));

        let loaded = load_profile(&document.to_string());
        assert!(loaded.problems.is_empty(), "{:?}", loaded.problems);
        let profile = loaded.profile.expect("a pre-v2 document loads");

        assert!(!profile.auto_totem_prediction, "prediction is opt-in");
        assert_eq!(profile.auto_totem_prediction_margin(), 4);
        assert_eq!(profile.auto_totem_offhand_mode(), 0, "TotemOnly");
        assert!(!profile.auto_totem_refill, "refill is opt-in");
        assert!(!profile.triggerbot_cooldown_aware);
        assert_eq!(profile.triggerbot_min_cooldown_scale(), 90);
        assert!(!profile.triggerbot_only_crit);
        assert_eq!(profile.triggerbot_reaction_jitter_ms(), 0);

        // And the round-trip the save path performs keeps them.
        let saved = to_profile_json(&profile);
        let reloaded = load_profile(&saved).profile.expect("it loads again");
        assert_eq!(
            to_profile_json(&reloaded),
            saved,
            "the v2 defaults survive a save and a load"
        );
    }

    /// A file the managed host wrote declares no version, so it reads as v1 and gets the
    /// migrations.
    #[test]
    fn a_versionless_document_reads_as_v1_and_migrates() {
        let loaded = load_profile(
            r#"{"name":"Legacy","silentAuraEnabled":true,"moduleKeys":{"silentaura":65}}"#,
        );

        assert_eq!(loaded.schema_version, 1);
        assert!(loaded.problems.is_empty(), "{:?}", loaded.problems);
        let profile = loaded.profile.expect("a v1 document loads");
        assert!(profile.kill_aura_enabled, "SilentAura carried over");
        assert!(
            !profile.module_keys.contains_key("silentaura"),
            "the retired module bind is dropped"
        );
    }

    /// The same document stamped v2 or current: the v1 migrations are for the shape the
    /// managed host wrote, and running them again would rewrite values the user has since
    /// changed.
    #[test]
    fn a_current_document_does_not_rerun_the_migrations() {
        for schema_version in [2, PROFILE_SCHEMA_VERSION] {
            let loaded = load_profile(&format!(
                r#"{{"schemaVersion":{schema_version},"silentAuraEnabled":true,"moduleKeys":{{"silentaura":65}}}}"#
            ));

            assert_eq!(loaded.schema_version, schema_version);
            assert!(loaded.problems.is_empty(), "{:?}", loaded.problems);
            let profile = loaded.profile.expect("a versioned document loads");
            assert!(
                !profile.kill_aura_enabled,
                "the SilentAura migration did not run"
            );
            assert_eq!(profile.module_keys.get("silentaura").copied(), Some(65));
            assert!(
                profile.unknown_keys.contains_key("silentAuraEnabled"),
                "the retired key is carried as an unknown one, not acted on"
            );
        }
    }

    /// A key this build does not know comes back unchanged, which is what a config written by a
    /// newer build, or edited by hand, needs from a save here.
    #[test]
    fn unknown_keys_survive_a_load_and_save() {
        let document = json!({
            "schemaVersion": 2,
            "name": "From A Newer Build",
            "minCPS": 9.5,
            "futureToggle": true,
            "futureField": {"nested": 1, "list": [1, 2, 3]},
            "futureTable": {"a": null},
        });

        let loaded = load_profile(&document.to_string());
        assert!(loaded.problems.is_empty(), "{:?}", loaded.problems);
        let profile = loaded.profile.expect("the document loads");
        assert_eq!(profile.min_cps, 9.5, "a known key still lands in its field");
        assert_eq!(
            profile.unknown_keys.get("futureToggle"),
            Some(&Value::Bool(true))
        );

        let saved =
            serde_json::from_str::<Value>(&to_profile_json(&profile)).expect("the save is JSON");
        for key in ["futureToggle", "futureField", "futureTable"] {
            assert_eq!(
                saved.get(key),
                document.get(key),
                "{key} was pruned by the save"
            );
        }
        assert_eq!(saved.get("minCPS"), Some(&json!(9.5)));

        // The document is stable: loading the save and saving again changes nothing, so an
        // untouched config is not rewritten differently on every save.
        let again = load_profile(&saved.to_string())
            .profile
            .expect("the save loads");
        assert_eq!(again.unknown_keys, profile.unknown_keys);
        assert_eq!(to_profile_json(&again), to_profile_json(&profile));

        // The serde path is the same reader, so it keeps them too.
        let direct = serde_json::from_value::<Profile>(document.clone()).expect("serde loads");
        assert_eq!(direct.unknown_keys, profile.unknown_keys);
    }

    /// A key this build does not know *inside* a stored HUD element survives as well: the
    /// bridge is the writer most likely to add one.
    #[test]
    fn a_nested_unknown_key_survives_inside_a_hud_element() {
        let document = json!({
            "hudLayout": {
                "modulelist": {"x": 0.25, "y": 0.5, "scale": 1.5, "pinned": true},
            },
        });

        let loaded = load_profile(&document.to_string());
        assert!(loaded.problems.is_empty(), "{:?}", loaded.problems);
        let profile = loaded.profile.expect("the document loads");
        let element = profile
            .hud_layout
            .as_ref()
            .and_then(|stored| stored.get("modulelist"))
            .expect("the element is stored");
        assert_eq!(element.x, 0.25);
        assert_eq!(element.unknown.get("pinned"), Some(&Value::Bool(true)));
        assert_eq!(
            profile.to_hud_layout().get("modulelist").y,
            0.5,
            "the live layout reads the three known fields"
        );

        let saved =
            serde_json::from_str::<Value>(&to_profile_json(&profile)).expect("the save is JSON");
        assert_eq!(
            saved["hudLayout"]["modulelist"]["pinned"],
            Value::Bool(true)
        );
        assert_eq!(saved["hudLayout"]["modulelist"]["scale"], json!(1.5));
    }

    /// One value of the wrong type costs that field and nothing else, and the reader names the
    /// field it skipped instead of refusing the file.
    #[test]
    fn one_wrong_typed_field_does_not_cost_the_document() {
        let loaded = load_profile(r#"{"name":"Half","minCPS":"9","maxCPS":14}"#);

        assert_eq!(loaded.schema_version, 1);
        assert_eq!(loaded.problems.len(), 1, "{:?}", loaded.problems);
        assert_eq!(loaded.problems[0].key, "minCPS");
        assert!(
            loaded.problems[0].to_string().starts_with("minCPS: "),
            "the report names the field: {}",
            loaded.problems[0]
        );

        let profile = loaded.profile.expect("the document still loads");
        assert_eq!(profile.name, "Half", "a good field is applied");
        assert_eq!(profile.max_cps, 14.0, "its neighbour is applied");
        assert_eq!(
            profile.min_cps,
            Profile::default().min_cps,
            "the bad field falls back to its default"
        );

        // The plain reader is the same load without the report.
        let plain = load_profile_from_json(r#"{"minCPS":"9"}"#).expect("the document loads");
        assert_eq!(plain.min_cps, Profile::default().min_cps);
    }

    /// A document that is not an object is the one case that still refuses to load, and it says
    /// why rather than looking like an empty profile.
    #[test]
    fn a_document_that_is_not_an_object_is_refused() {
        for text in ["[]", "\"profile\"", "{oops"] {
            let loaded = load_profile(text);
            assert!(loaded.profile.is_none(), "{text} is not a profile");
            assert_eq!(loaded.problems.len(), 1, "{text}");
            assert_eq!(
                loaded.problems[0].key, "",
                "the problem is the document's, not a field's"
            );
            assert!(load_profile_from_json(text).is_none());
        }
    }
}
