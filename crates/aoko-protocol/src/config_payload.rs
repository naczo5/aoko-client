//! The outbound `config` frame and the `moduleAction` frames.
//!
//! Ported from the payload builders in `Aoko/Core/GameStateClient.cs`.
//!
//! Object key order is **not** part of the wire contract (`ParseConfig` on both
//! bridges is key-based), but the framing is: one JSON document per line, LF
//! terminated, every scalar key always present, `hudLayout` always present.
//! Writing the line by hand rather than through `serde` is deliberate — a
//! `serde_json` float prints `8.0` where `System.Text.Json` prints `8`, and the
//! managed writer is the byte-for-byte reference.
//!
//! The payload is a *shape*: `aoko-core` fills every field from the profile, and this crate
//! deliberately does not duplicate the settings. A caller that sends `ConfigPayload::default()`
//! unchanged is sending an all-zero frame rather than state; the builder that reads live state
//! is `aoko_core::app::AppController::config_payload`, which is where every field —
//! `fightStatus`, the keybinds, and the rest of the settings — comes from the profile. The
//! mapping itself lives in `aoko_core::config_map`, so the tables that name a profile field are
//! not duplicated here.

use crate::hud::HudLayout;

/// Emits one table field using the matching scalar writer on `ConfigPayload`.
macro_rules! emit_config_field {
    ($self:ident, $out:ident, $key:literal, $field:ident, bool) => {
        $self.push_bool(&mut $out, $key, $self.$field);
    };
    ($self:ident, $out:ident, $key:literal, $field:ident, int) => {
        $self.push_int(&mut $out, $key, $self.$field);
    };
    ($self:ident, $out:ident, $key:literal, $field:ident, float) => {
        $self.push_float(&mut $out, $key, $self.$field);
    };
    ($self:ident, $out:ident, $key:literal, $field:ident, text) => {
        $self.push_text(&mut $out, $key, &$self.$field);
    };
}

/// The single field table behind [`ConfigPayload`]: one entry defines the struct field, its
/// default, the line writer and the `CONFIG_KEYS` entry, in emission order.
///
/// An entry is `field: wireKey, Type, default, emitKind`, where `emitKind` is one of `bool`,
/// `int`, `float` or `text`. The `@ key = value` marker emits a non-field literal at that point
/// in the line and in `CONFIG_KEYS` (used for `supportsStatePatches`).
macro_rules! config_payload_fields {
    (
        $(
            $(#[$meta:meta])*
            $field:ident: $key:literal, $ty:ty, $default:expr, $emit:ident;
        )*
        @ $literal_key:literal = $literal_value:literal;
        $(
            $(#[$meta_after:meta])*
            $field_after:ident: $key_after:literal, $ty_after:ty, $default_after:expr, $emit_after:ident;
        )*
    ) => {
        #[derive(Debug, Clone, PartialEq)]
        pub struct ConfigPayload {
            $(
                $(#[$meta])*
                pub $field: $ty,
            )*
            $(
                $(#[$meta_after])*
                pub $field_after: $ty_after,
            )*
        }

        impl Default for ConfigPayload {
            /// The empty frame: every scalar zero, every string empty except the two GTB placeholders,
            /// every keybind unbound.
            ///
            /// This is a starting point, not the managed connect-time frame. The managed host's values
            /// live on `Profile::default()` — `minCPS` 8, `maxCPS` 12, `guiTheme` `"Sundown"`, and so on —
            /// and `aoko_core::config_map` copies them onto these fields, so a caller that sends this
            /// value unchanged is telling the bridge the settings are all zero.
            ///
            /// `GtbCurrentHint` and `GtbMatchesPreview` start as `"-"`, not `""`: the shipped UI
            /// renders a dash until the solver has something to show, and the bridge parses the config
            /// it is given rather than re-deriving a default.
            fn default() -> Self {
                Self {
                    $(
                        $field: $default,
                    )*
                    $(
                        $field_after: $default_after,
                    )*
                }
            }
        }

        impl ConfigPayload {
            /// Emits the full `config` line, LF-terminated.
            #[must_use]
            pub fn to_line(&self, hud_layout: &HudLayout) -> String {
                let mut out = String::with_capacity(4096);
                out.push_str("{\"type\":\"config\"");
                $(
                    emit_config_field!(self, out, $key, $field, $emit);
                )*
                out.push_str(concat!(",\"", $literal_key, "\":", $literal_value));
                $(
                    emit_config_field!(self, out, $key_after, $field_after, $emit_after);
                )*
                out.push_str(",\"hudLayout\":");
                hud_layout.write_wire(&mut out);
                out.push_str("}\n");
                out
            }
        }

        /// Every scalar key the payload emits, in emission order.
        pub const CONFIG_KEYS: &[&str] = &[
            $($key,)*
            $literal_key,
            $($key_after,)*
        ];
    };
}

config_payload_fields! {
    /// `_transportDiagnostics.Enabled`
    perf_diagnostics: "perfDiagnostics", bool, Default::default(), bool;
    /// `clicker.IsArmed`
    armed: "armed", bool, Default::default(), bool;
    /// `clicker.IsClicking`
    clicking: "clicking", bool, Default::default(), bool;
    /// `clicker.MinCPS`
    min_cps: "minCPS", f32, Default::default(), float;
    /// `clicker.MaxCPS`
    max_cps: "maxCPS", f32, Default::default(), float;
    /// `clicker.LeftClickEnabled`
    left: "left", bool, Default::default(), bool;
    /// `clicker.RightClickEnabled`
    right: "right", bool, Default::default(), bool;
    /// `clicker.RightMinCPS`
    right_min_cps: "rightMinCPS", f32, Default::default(), float;
    /// `clicker.RightMaxCPS`
    right_max_cps: "rightMaxCPS", f32, Default::default(), float;
    /// `clicker.RightClickOnlyBlock`
    right_block: "rightBlock", bool, Default::default(), bool;
    /// `clicker.BreakBlocksEnabled`
    break_blocks: "breakBlocks", bool, Default::default(), bool;
    /// `clicker.JitterEnabled`
    jitter: "jitter", bool, Default::default(), bool;
    /// `(int)clicker.RandomizationMode`
    randomization_mode: "randomizationMode", i32, Default::default(), int;
    /// `clicker.ClickInChests`
    click_in_chests: "clickInChests", bool, Default::default(), bool;
    /// `clicker.AimAssistEnabled`
    aim_assist: "aimAssist", bool, Default::default(), bool;
    /// `clicker.AimAssistFov`
    aim_assist_fov: "aimAssistFov", f32, Default::default(), float;
    /// `clicker.AimAssistRange`
    aim_assist_range: "aimAssistRange", f32, Default::default(), float;
    /// `clicker.AimAssistStrength`
    aim_assist_strength: "aimAssistStrength", i32, Default::default(), int;
    /// Aim Assist priority.
    aim_assist_priority: "aimAssistPriority", i32, Default::default(), int;
    /// Aim Assist area.
    aim_assist_area: "aimAssistArea", i32, Default::default(), int;
    /// Aim Assist ignore teams.
    aim_assist_ignore_teams: "aimAssistIgnoreTeams", bool, Default::default(), bool;
    /// Aim Assist ignore invisible.
    aim_assist_ignore_invisible: "aimAssistIgnoreInvisible", bool, Default::default(), bool;
    /// Aim Assist visible only.
    aim_assist_visible_only: "aimAssistVisibleOnly", bool, Default::default(), bool;
    /// Aim Assist ignore friends.
    aim_assist_ignore_friends: "aimAssistIgnoreFriends", bool, Default::default(), bool;
    /// Aim Assist friends.
    aim_assist_friends: "aimAssistFriends", String, Default::default(), text;
    /// `clicker.TriggerbotEnabled`
    triggerbot: "triggerbot", bool, Default::default(), bool;
    /// `triggerbotCooldownAware` - the bridge has no attack gate, so this rides the
    /// frame for symmetry and for the config-map contract, not for the bridge to read.
    triggerbot_cooldown_aware: "triggerbotCooldownAware", bool, Default::default(), bool;
    /// `triggerbotMinCooldownScale`, x100 of the attack strength scale.
    triggerbot_min_cooldown_scale: "triggerbotMinCooldownScale", i32, Default::default(), int;
    /// `triggerbotOnlyCrit`. The two crit inputs (`fallDistance`, `onGround`) arrive on
    /// the state frame, not on this one.
    triggerbot_only_crit: "triggerbotOnlyCrit", bool, Default::default(), bool;
    /// `triggerbotReactionJitterMs`.
    triggerbot_reaction_jitter_ms: "triggerbotReactionJitterMs", i32, Default::default(), int;
    /// `clicker.KillAuraEnabled`
    kill_aura: "killAura", bool, Default::default(), bool;
    /// `ka.CpsMode`
    kill_aura_cps_mode: "killAuraCpsMode", String, Default::default(), text;
    /// `ka.Mode`
    kill_aura_mode: "killAuraMode", String, Default::default(), text;
    /// `ka.Sort`
    kill_aura_sort: "killAuraSort", String, Default::default(), text;
    /// `ka.AutoBlock`
    kill_aura_auto_block: "killAuraAutoBlock", String, Default::default(), text;
    /// `ka.AttackTick`
    kill_aura_attack_tick: "killAuraAttackTick", i32, Default::default(), int;
    /// `ka.AutoBlockRequirePress`
    kill_aura_auto_block_require_press: "killAuraAutoBlockRequirePress", bool, Default::default(), bool;
    /// `ka.AutoBlockCps`
    kill_aura_auto_block_cps: "killAuraAutoBlockCps", f32, Default::default(), float;
    /// `ka.AutoBlockRange`
    kill_aura_auto_block_range: "killAuraAutoBlockRange", f32, Default::default(), float;
    /// `ka.SwingRange`
    kill_aura_swing_range: "killAuraSwingRange", f32, Default::default(), float;
    /// `ka.AttackRange`
    kill_aura_attack_range: "killAuraAttackRange", f32, Default::default(), float;
    /// `ka.Fov`
    kill_aura_fov: "killAuraFov", i32, Default::default(), int;
    /// `ka.MinCps`
    kill_aura_min_cps: "killAuraMinCps", i32, Default::default(), int;
    /// `ka.MaxCps`
    kill_aura_max_cps: "killAuraMaxCps", i32, Default::default(), int;
    /// `ka.SwitchDelay`
    kill_aura_switch_delay: "killAuraSwitchDelay", i32, Default::default(), int;
    /// `ka.Rotations`
    kill_aura_rotations: "killAuraRotations", String, Default::default(), text;
    /// `ka.DeadZoneSize`
    kill_aura_dead_zone: "killAuraDeadZone", f32, Default::default(), float;
    /// `ka.MaxTurnSpeed`
    kill_aura_max_turn_speed: "killAuraMaxTurnSpeed", f32, Default::default(), float;
    /// `ka.MinTurnSpeed`
    kill_aura_min_turn_speed: "killAuraMinTurnSpeed", f32, Default::default(), float;
    /// `ka.Acceleration`
    kill_aura_acceleration: "killAuraAcceleration", f32, Default::default(), float;
    /// `ka.Deceleration`
    kill_aura_deceleration: "killAuraDeceleration", f32, Default::default(), float;
    /// `ka.UseOvershoot`
    kill_aura_use_overshoot: "killAuraUseOvershoot", bool, Default::default(), bool;
    /// `ka.OvershootStrength`
    kill_aura_overshoot_strength: "killAuraOvershootStrength", f32, Default::default(), float;
    /// `ka.OvershootRecovery`
    kill_aura_overshoot_recovery: "killAuraOvershootRecovery", f32, Default::default(), float;
    /// `ka.NoiseStrength`
    kill_aura_noise_strength: "killAuraNoiseStrength", f32, Default::default(), float;
    /// `ka.VisualizeAim`
    kill_aura_visualize_aim: "killAuraVisualizeAim", bool, Default::default(), bool;
    /// `ka.SmoothBack`
    kill_aura_smooth_back: "killAuraSmoothBack", bool, Default::default(), bool;
    /// `ka.MoveFix`
    kill_aura_move_fix: "killAuraMoveFix", String, Default::default(), text;
    /// `ka.Smoothing`
    kill_aura_smoothing: "killAuraSmoothing", i32, Default::default(), int;
    /// `ka.RavenSmoothing`
    kill_aura_raven_smoothing: "killAuraRavenSmoothing", i32, Default::default(), int;
    /// `ka.RavenPredictTicks`
    kill_aura_raven_predict_ticks: "killAuraRavenPredictTicks", i32, Default::default(), int;
    /// `ka.RavenYawRandom`
    kill_aura_raven_yaw_random: "killAuraRavenYawRandom", i32, Default::default(), int;
    /// `ka.GrokMaxSkew`
    kill_aura_grok_max_skew: "killAuraGrokMaxSkew", f32, Default::default(), float;
    /// `ka.AngleStep`
    kill_aura_angle_step: "killAuraAngleStep", i32, Default::default(), int;
    /// `ka.ThroughWalls`
    kill_aura_through_walls: "killAuraThroughWalls", bool, Default::default(), bool;
    /// `ka.RequirePress`
    kill_aura_require_press: "killAuraRequirePress", bool, Default::default(), bool;
    /// `ka.AllowMining`
    kill_aura_allow_mining: "killAuraAllowMining", bool, Default::default(), bool;
    /// `ka.WeaponsOnly`
    kill_aura_weapons_only: "killAuraWeaponsOnly", bool, Default::default(), bool;
    /// `ka.AllowTools`
    kill_aura_allow_tools: "killAuraAllowTools", bool, Default::default(), bool;
    /// `ka.InventoryCheck`
    kill_aura_inventory_check: "killAuraInventoryCheck", bool, Default::default(), bool;
    /// `ka.BotCheck`
    kill_aura_bot_check: "killAuraBotCheck", bool, Default::default(), bool;
    /// `ka.Players`
    kill_aura_players: "killAuraPlayers", bool, Default::default(), bool;
    /// `ka.Bosses`
    kill_aura_bosses: "killAuraBosses", bool, Default::default(), bool;
    /// `ka.Mobs`
    kill_aura_mobs: "killAuraMobs", bool, Default::default(), bool;
    /// `ka.Animals`
    kill_aura_animals: "killAuraAnimals", bool, Default::default(), bool;
    /// `ka.Golems`
    kill_aura_golems: "killAuraGolems", bool, Default::default(), bool;
    /// `ka.Silverfish`
    kill_aura_silverfish: "killAuraSilverfish", bool, Default::default(), bool;
    /// `ka.Teams`
    kill_aura_teams: "killAuraTeams", bool, Default::default(), bool;
    /// `ka.ShowTarget`
    kill_aura_show_target: "killAuraShowTarget", String, Default::default(), text;
    /// `ka.DebugLog`
    kill_aura_debug: "killAuraDebug", String, Default::default(), text;
    /// `ka.Randomize`
    kill_aura_randomize: "killAuraRandomize", bool, Default::default(), bool;
    /// `ka.RandomizeRange`
    kill_aura_randomize_range: "killAuraRandomizeRange", f32, Default::default(), float;
    /// `ka.YRandomizeStrength`
    kill_aura_y_randomize: "killAuraYRandomize", f32, Default::default(), float;
    /// `ka.LiquidBounceHorizontalSpeed`
    kill_aura_lb_horizontal_speed: "killAuraLbHorizontalSpeed", f32, Default::default(), float;
    /// `ka.LiquidBounceVerticalSpeed`
    kill_aura_lb_vertical_speed: "killAuraLbVerticalSpeed", f32, Default::default(), float;
    /// `ka.LiquidBounceSmoothFactor`
    kill_aura_lb_smooth: "killAuraLbSmooth", f32, Default::default(), float;
    /// `ka.LiquidBouncePredict`
    kill_aura_lb_predict: "killAuraLbPredict", bool, Default::default(), bool;
    /// `ka.LiquidBouncePredictSize`
    kill_aura_lb_predict_size: "killAuraLbPredictSize", f32, Default::default(), float;
    /// `ka.LiquidBounceRandomize`
    kill_aura_lb_randomize: "killAuraLbRandomize", bool, Default::default(), bool;
    /// `ka.LiquidBounceRandomizeRange`
    kill_aura_lb_random_range: "killAuraLbRandomRange", f32, Default::default(), float;
    /// `ka.LiquidBounceHorizontalSearch`
    kill_aura_lb_horizontal_search: "killAuraLbHorizontalSearch", f32, Default::default(), float;
    /// `ka.LiquidBounceBodyPointMin`
    kill_aura_lb_body_min: "killAuraLbBodyMin", f32, Default::default(), float;
    /// `ka.LiquidBounceBodyPointMax`
    kill_aura_lb_body_max: "killAuraLbBodyMax", f32, Default::default(), float;
    /// `clicker.SpeedBridgeEnabled`
    speed_bridge: "speedBridge", bool, Default::default(), bool;
    /// `clicker.SpeedBridgeBlockOnly`
    speed_bridge_block_only: "speedBridgeBlockOnly", bool, Default::default(), bool;
    /// `clicker.SpeedBridgeDelayMs`, milliseconds (`Clicker.cs:2490`: `int`, default 85)
    speed_bridge_delay_ms: "speedBridgeDelayMs", i32, Default::default(), int;
    /// `clicker.SpeedBridgeHoldingShiftOnly`
    speed_bridge_holding_shift_only: "speedBridgeHoldingShiftOnly", bool, Default::default(), bool;
    /// `clicker.SpeedBridgeLookingDownOnly`
    speed_bridge_looking_down_only: "speedBridgeLookingDownOnly", bool, Default::default(), bool;
    /// `clicker.GtbHelperEnabled`
    gtb_helper: "gtbHelper", bool, Default::default(), bool;
    /// `clicker.PixelPartyAssistEnabled`
    pixel_party_assist: "pixelPartyAssist", bool, Default::default(), bool;
    /// `clicker.PixelPartyScanRadius`
    pixel_party_scan_radius: "pixelPartyScanRadius", i32, Default::default(), int;
    /// `clicker.PixelPartyAutoLookEnabled`
    pixel_party_auto_look: "pixelPartyAutoLook", bool, Default::default(), bool;
    /// `clicker.PixelPartyAutoWalkEnabled`
    pixel_party_auto_walk: "pixelPartyAutoWalk", bool, Default::default(), bool;
    /// `clicker.GtbCurrentHint`
    gtb_hint: "gtbHint", String, "-".to_owned(), text;
    /// `clicker.GtbMatchCount`
    gtb_count: "gtbCount", i32, Default::default(), int;
    /// `clicker.GtbMatchesPreview`
    gtb_preview: "gtbPreview", String, "-".to_owned(), text;
    /// `clicker.NametagsEnabled`
    nametags: "nametags", bool, Default::default(), bool;
    /// `clicker.IsNickHiderActive`
    nick_hider_enabled: "nickHiderEnabled", bool, Default::default(), bool;
    /// `NickHiderConfig.NormalizeAlias(clicker.NickHiderAlias)`
    nick_hider_alias: "nickHiderAlias", String, Default::default(), text;
    /// `clicker.ShowModuleList`
    show_module_list: "showModuleList", bool, Default::default(), bool;
    /// `ModuleListStyleToIndex(clicker.ModuleListStyle)`
    module_list_style: "moduleListStyle", i32, Default::default(), int;
    /// Enable continuous effects on the module list and logo.
    module_list_effects: "moduleListEffects", bool, Default::default(), bool;
    /// `clicker.ShowLogo`
    show_logo: "showLogo", bool, Default::default(), bool;
    /// Whether in-game notifications are displayed.
    notifications_enabled: "notificationsEnabled", bool, true, bool;
    /// Maximum notification verbosity (0=critical, 1=important, 2=info, 3=debug).
    notifications_level: "notificationsLevel", i32, 1, int;
    /// `clicker.GuiTheme`
    gui_theme: "guiTheme", String, Default::default(), text;

    // Not a field: the host writes `true` unconditionally, at this point in the line.
    @ "supportsStatePatches" = "true";

    /// `clicker.ClosestPlayerInfoEnabled`
    closest_player_info: "closestPlayerInfo", bool, Default::default(), bool;
    /// `clicker.FightStatusEnabled`, which the managed host loaded from the profile.
    ///
    /// The truth is [`crate::profile::Profile::fight_status_enabled`]; `aoko-core`'s
    /// `AppController::config_payload` fills this field from it when the payload is built.
    /// Nothing else should write it, or the payload becomes a second copy of the flag.
    fight_status: "fightStatus", bool, Default::default(), bool;
    /// `clicker.NametagShowHealth`
    nametag_show_health: "nametagShowHealth", bool, Default::default(), bool;
    /// `clicker.NametagShowArmor`
    nametag_show_armor: "nametagShowArmor", bool, Default::default(), bool;
    /// `clicker.NametagShowHeldItem`
    nametag_show_held_item: "nametagShowHeldItem", bool, Default::default(), bool;
    /// `clicker.NametagHideVanilla`
    nametag_hide_vanilla: "nametagHideVanilla", bool, Default::default(), bool;
    /// `clicker.NametagOpacity`, backdrop percent (0-100, 0 transparent, 100 solid).
    nametag_opacity: "nametagOpacity", i32, 100, int;
    /// `Volatile.Read(ref _reloadMappingsNonce)`
    reload_mappings_nonce: "reloadMappingsNonce", i32, Default::default(), int;
    /// `clicker.NametagRange`
    nametag_range: "nametagRange", i32, Default::default(), int;
    /// `clicker.ChestEspEnabled`
    chest_esp: "chestEsp", bool, Default::default(), bool;
    /// `clicker.ChestEspRange`
    chest_esp_range: "chestEspRange", i32, Default::default(), int;
    /// `clicker.ChestStealerEnabled`
    chest_stealer_enabled: "chestStealerEnabled", bool, Default::default(), bool;
    /// `clicker.ChestStealerDelayMs`
    chest_stealer_delay_ms: "chestStealerDelayMs", i32, Default::default(), int;
    /// `clicker.ChestStealerMenuCheck`
    chest_stealer_menu_check: "chestStealerMenuCheck", bool, Default::default(), bool;
    /// `clicker.ChestStealerTitleCheck`
    chest_stealer_title_check: "chestStealerTitleCheck", bool, Default::default(), bool;
    /// `clicker.ChestStealerCustomItemsCheck`
    chest_stealer_custom_items_check: "chestStealerCustomItemsCheck", bool, Default::default(), bool;
    /// `clicker.ChestStealerPhysicalCheck`
    chest_stealer_physical_check: "chestStealerPhysicalCheck", bool, Default::default(), bool;
    /// `clicker.RefillEnabled`
    refill_enabled: "refillEnabled", bool, Default::default(), bool;
    /// `clicker.RefillDelayMs`
    refill_delay_ms: "refillDelayMs", i32, Default::default(), int;
    /// `clicker.BlockEspEnabled`
    block_esp_enabled: "blockEspEnabled", bool, Default::default(), bool;
    /// `clicker.BlockEspBoxes`
    block_esp_boxes: "blockEspBoxes", bool, Default::default(), bool;
    block_esp_3d: "blockEsp3d", bool, Default::default(), bool;
    chest_esp_3d: "chestEsp3d", bool, Default::default(), bool;
    player_esp_3d: "playerEsp3d", bool, Default::default(), bool;
    /// `clicker.BlockEspTracers`
    block_esp_tracers: "blockEspTracers", bool, Default::default(), bool;
    /// `clicker.BlockEspHud`
    block_esp_hud: "blockEspHud", bool, Default::default(), bool;
    /// `clicker.BlockEspMaxCount`
    block_esp_max_count: "blockEspMaxCount", i32, Default::default(), int;
    /// `clicker.BlockEspRange`
    block_esp_range: "blockEspRange", i32, Default::default(), int;
    /// `clicker.BlockEspBlocksSerialized`
    block_esp_blocks: "blockEspBlocks", String, Default::default(), text;
    /// `clicker.BedPlatesEnabled`
    bed_plates_enabled: "bedPlatesEnabled", bool, Default::default(), bool;
    /// `clicker.BedPlatesShowDistance`
    bed_plates_show_distance: "bedPlatesShowDistance", bool, Default::default(), bool;
    /// `clicker.BedPlatesRange`
    bed_plates_range: "bedPlatesRange", i32, Default::default(), int;
    /// Backtrack enabled.
    backtrack_enabled: "backtrackEnabled", bool, Default::default(), bool;
    /// Backtrack delay ms.
    backtrack_delay_ms: "backtrackDelayMs", i32, Default::default(), int;
    /// Backtrack min range.
    backtrack_min_range: "backtrackMinRange", f32, Default::default(), float;
    /// Backtrack max range.
    backtrack_max_range: "backtrackMaxRange", f32, Default::default(), float;
    /// Backtrack cooldown ms.
    backtrack_cooldown_ms: "backtrackCooldownMs", i32, Default::default(), int;
    /// Backtrack retreat only.
    backtrack_retreat_only: "backtrackRetreatOnly", bool, Default::default(), bool;
    /// Backtrack release on hit.
    backtrack_release_on_hit: "backtrackReleaseOnHit", bool, Default::default(), bool;
    /// Backtrack weapon only.
    backtrack_weapon_only: "backtrackWeaponOnly", bool, Default::default(), bool;
    /// Backtrack show position.
    backtrack_show_position: "backtrackShowPosition", bool, Default::default(), bool;
    /// `clicker.ReachEnabled`
    reach_enabled: "reachEnabled", bool, Default::default(), bool;
    /// `clicker.ReachMin`
    reach_min: "reachMin", f32, Default::default(), float;
    /// `clicker.ReachMax`
    reach_max: "reachMax", f32, Default::default(), float;
    /// `clicker.ReachChance`
    reach_chance: "reachChance", i32, Default::default(), int;
    /// `clicker.ReachChanceMode`
    reach_chance_mode: "reachChanceMode", i32, Default::default(), int;
    /// `clicker.ReachOnlyWhileSprinting`
    reach_only_while_sprinting: "reachOnlyWhileSprinting", bool, Default::default(), bool;
    /// `clicker.ReachDisableInWater`
    reach_disable_in_water: "reachDisableInWater", bool, Default::default(), bool;
    /// `clicker.ReachVerticalCheck`
    reach_vertical_check: "reachVerticalCheck", bool, Default::default(), bool;
    /// `clicker.VelocityEnabled`
    velocity_enabled: "velocityEnabled", bool, Default::default(), bool;
    /// `clicker.VelocityHorizontal`
    velocity_horizontal: "velocityHorizontal", i32, Default::default(), int;
    /// `clicker.VelocityVertical`
    velocity_vertical: "velocityVertical", i32, Default::default(), int;
    /// `clicker.VelocityChance`
    velocity_chance: "velocityChance", i32, Default::default(), int;
    /// `clicker.AutoTotemEnabled`
    auto_totem_enabled: "autoTotemEnabled", bool, Default::default(), bool;
    /// `clicker.AutoTotemMode`
    auto_totem_mode: "autoTotemMode", i32, Default::default(), int;
    /// `clicker.AutoTotemHealth`
    auto_totem_health: "autoTotemHealth", i32, Default::default(), int;
    /// `clicker.AutoTotemElytra`
    auto_totem_elytra: "autoTotemElytra", bool, Default::default(), bool;
    /// `clicker.AutoTotemDelay`
    auto_totem_delay: "autoTotemDelay", i32, Default::default(), int;
    /// `clicker.AutoTotemBehaviorMode`
    auto_totem_behavior_mode: "autoTotemBehaviorMode", i32, Default::default(), int;
    /// `autoTotemPrediction` - AutoTotem v2 spike gate.
    auto_totem_prediction: "autoTotemPrediction", bool, Default::default(), bool;
    /// `autoTotemPredictionMargin`, already clamped by the profile accessor.
    auto_totem_prediction_margin: "autoTotemPredictionMargin", i32, Default::default(), int;
    /// `autoTotemOffhandMode` - 0 keeps the offhand for totems.
    auto_totem_offhand_mode: "autoTotemOffhandMode", i32, Default::default(), int;
    /// `autoTotemRefill` - re-place after a pop.
    auto_totem_refill: "autoTotemRefill", bool, Default::default(), bool;
    /// AutoMace setting `autoMaceEnabled`.
    auto_mace_enabled: "autoMaceEnabled", bool, Default::default(), bool;
    /// AutoMace setting `autoMaceMinFallDistance`.
    auto_mace_min_fall_distance: "autoMaceMinFallDistance", i32, Default::default(), int;
    /// AutoMace setting `autoMaceOnlyWithMace`.
    auto_mace_only_with_mace: "autoMaceOnlyWithMace", bool, Default::default(), bool;
    /// AutoMace setting `autoMaceCooldownAware`.
    auto_mace_cooldown_aware: "autoMaceCooldownAware", bool, Default::default(), bool;
    /// AutoMace setting `autoMaceMinCooldownScale`.
    auto_mace_min_cooldown_scale: "autoMaceMinCooldownScale", i32, Default::default(), int;
    /// AutoMace setting `autoMaceOncePerFall`.
    auto_mace_once_per_fall: "autoMaceOncePerFall", bool, Default::default(), bool;
    /// `clicker.AutoRodEnabled`
    auto_rod_enabled: "autoRodEnabled", bool, Default::default(), bool;
    /// `clicker.AutoRodSlotMode`
    auto_rod_slot_mode: "autoRodSlotMode", i32, Default::default(), int;
    /// `clicker.AutoRodVerifyForcedSlot`
    auto_rod_verify_forced_slot: "autoRodVerifyForcedSlot", bool, Default::default(), bool;
    /// `clicker.AutoRodExtensionTicks`
    auto_rod_extension_ticks: "autoRodExtensionTicks", i32, Default::default(), int;
    /// `clicker.AutoRodHoldToExtend`
    auto_rod_hold_to_extend: "autoRodHoldToExtend", bool, Default::default(), bool;
    /// Skip casts while pointing at an entity.
    auto_rod_skip_on_entity: "autoRodSkipOnEntity", bool, false, bool;
    /// Select the best weapon after a successful input.
    auto_rod_switch_to_weapon: "autoRodSwitchToWeapon", bool, false, bool;
    /// Estimate flight time along the current look direction.
    auto_rod_adaptive_extension: "autoRodAdaptiveExtension", bool, false, bool;
    /// Retract when the bobber hooks an entity, lands, or disappears after spawning.
    auto_rod_release_on_hit_miss: "autoRodReleaseOnHitMiss", bool, false, bool;
    /// Rod only, throwable fallback, or prefer throwables.
    auto_rod_projectile_mode: "autoRodProjectileMode", i32, 0, int;
    /// Maximum extra ticks per timed step.
    auto_rod_delay_variation: "autoRodDelayVariation", i32, 0, int;
    /// Cast delay in player ticks.
    auto_rod_cast_delay_ticks: "autoRodCastDelayTicks", i32, 2, int;
    /// `clicker.ThrowpotEnabled`
    throwpot_enabled: "throwpotEnabled", bool, Default::default(), bool;
    /// Single, efficient, or top off.
    throwpot_mode: "throwpotMode", i32, 1, int;
    /// Maximum potions per press.
    throwpot_max_throws: "throwpotMaxThrows", i32, 9, int;
    /// Minimum ticks between confirmed potion throws.
    throwpot_interval_ticks: "throwpotIntervalTicks", i32, 4, int;
    /// Require looking steeply down (75-90 deg) before throwing in any mode.
    throwpot_require_look_down: "throwpotRequireLookDown", bool, Default::default(), bool;
    /// `clicker.AutoHealEnabled`
    auto_heal_enabled: "autoHealEnabled", bool, Default::default(), bool;
    /// `clicker.AutoHealHealth`
    auto_heal_health: "autoHealHealth", i32, Default::default(), int;
    /// `clicker.AutoHealDelayMs`
    auto_heal_delay_ms: "autoHealDelayMs", i32, Default::default(), int;
    /// AutoCrystal enabled.
    auto_crystal_enabled: "autoCrystalEnabled", bool, false, bool;
    /// AutoCrystal min damage.
    auto_crystal_min_damage: "autoCrystalMinDamage", f32, 6.0, float;
    /// AutoCrystal max self damage.
    auto_crystal_max_self_damage: "autoCrystalMaxSelfDamage", f32, 6.0, float;
    /// AutoCrystal place range.
    auto_crystal_place_range: "autoCrystalPlaceRange", f32, 4.5, float;
    /// AutoCrystal break range.
    auto_crystal_break_range: "autoCrystalBreakRange", f32, 4.5, float;
    /// AutoCrystal delay ticks.
    auto_crystal_delay_ticks: "autoCrystalDelayTicks", i32, 2, int;
    /// AutoCrystal sequential.
    auto_crystal_sequential: "autoCrystalSequential", bool, false, bool;
    /// AutoCrystal face place.
    auto_crystal_face_place: "autoCrystalFacePlace", bool, false, bool;
    /// AutoCrystal anti suicide.
    auto_crystal_anti_suicide: "autoCrystalAntiSuicide", bool, true, bool;
    /// AutoCrystal players only.
    auto_crystal_players_only: "autoCrystalPlayersOnly", bool, true, bool;
    /// AutoCrystal rotate.
    auto_crystal_rotate: "autoCrystalRotate", bool, true, bool;
    /// AutoCrystal rotation mode.
    auto_crystal_rotation_mode: "autoCrystalRotationMode", String, "silent".to_owned(), text;
    /// AutoCrystal max rotation degrees.
    auto_crystal_max_rotation_degrees: "autoCrystalMaxRotationDegrees", f32, 180.0, float;
    /// AutoCrystal obsidian base.
    auto_crystal_obsidian_base: "autoCrystalObsidianBase", bool, true, bool;
    /// AnchorAura enabled.
    anchor_aura_enabled: "anchorAuraEnabled", bool, false, bool;
    /// AnchorAura target selection range.
    anchor_aura_target_range: "anchorAuraTargetRange", f32, 10.0, float;
    /// AnchorAura min damage.
    anchor_aura_min_damage: "anchorAuraMinDamage", f32, 6.0, float;
    /// AnchorAura max self damage.
    anchor_aura_max_self_damage: "anchorAuraMaxSelfDamage", f32, 6.0, float;
    /// AnchorAura place range.
    anchor_aura_place_range: "anchorAuraPlaceRange", f32, 4.5, float;
    /// AnchorAura break range.
    anchor_aura_break_range: "anchorAuraBreakRange", f32, 4.5, float;
    /// AnchorAura delay ticks.
    anchor_aura_delay_ticks: "anchorAuraDelayTicks", i32, 2, int;
    /// Anchor Aura rotation toggle.
    anchor_aura_rotate: "anchorAuraRotate", bool, true, bool;
    /// Anchor Aura rotation mode.
    anchor_aura_rotation_mode: "anchorAuraRotationMode", String, "silent".to_owned(), text;
    /// Anchor Aura maximum turn per tick in degrees.
    anchor_aura_max_rotation_degrees: "anchorAuraMaxRotationDegrees", f32, 180.0, float;
    /// AnchorAura anti suicide.
    anchor_aura_anti_suicide: "anchorAuraAntiSuicide", bool, true, bool;
    /// `clicker.AutoToolEnabled`
    auto_tool_enabled: "autoToolEnabled", bool, Default::default(), bool;
    /// `clicker.AutoToolSwapWeapon`
    auto_tool_swap_weapon: "autoToolSwapWeapon", bool, Default::default(), bool;
    /// `clicker.AutoToolInstantSwap`
    auto_tool_instant_swap: "autoToolInstantSwap", bool, Default::default(), bool;
    /// `clicker.AutoToolSwapToDelay`
    auto_tool_swap_to_delay: "autoToolSwapToDelay", i32, Default::default(), int;
    /// `clicker.AutoToolSwapBack`
    auto_tool_swap_back: "autoToolSwapBack", bool, Default::default(), bool;
    /// `clicker.AutoToolSwapBackDelay`
    auto_tool_swap_back_delay: "autoToolSwapBackDelay", i32, Default::default(), int;
    /// `clicker.AutoToolRequireMouseDown`
    auto_tool_require_mouse_down: "autoToolRequireMouseDown", bool, Default::default(), bool;
    /// `clicker.AutoToolOnlySneaking`
    auto_tool_only_sneaking: "autoToolOnlySneaking", bool, Default::default(), bool;
    /// `clicker.AutoToolBedwarsMode`
    auto_tool_bedwars_mode: "autoToolBedwarsMode", bool, Default::default(), bool;
    /// `clicker.AntiDebuffEnabled`
    anti_debuff_enabled: "antiDebuffEnabled", bool, Default::default(), bool;
    /// `clicker.HitDelayFixEnabled`
    hit_delay_fix_enabled: "hitDelayFixEnabled", bool, Default::default(), bool;
    /// `clicker.FireballWarningEnabled`
    fireball_warning: "fireballWarning", bool, Default::default(), bool;
    /// `clicker.FireballWarningBox`
    fireball_warning_box: "fireballWarningBox", bool, Default::default(), bool;
    fireball_warning_3d: "fireballWarning3d", bool, Default::default(), bool;
    /// `clicker.FireballWarningArrow`
    fireball_warning_arrow: "fireballWarningArrow", bool, Default::default(), bool;
    /// `clicker.FireballWarningSound`
    fireball_warning_sound: "fireballWarningSound", bool, Default::default(), bool;
    /// `clicker.FastPlaceEnabled`
    fast_place: "fastPlace", bool, Default::default(), bool;
    /// `clicker.BlockInEnabled`
    block_in: "blockInEnabled", bool, Default::default(), bool;
    /// `clicker.BlockInDelayMs`
    block_in_delay_ms: "blockInDelayMs", i32, Default::default(), int;
    /// Clutch enabled.
    clutch_enabled: "clutchEnabled", bool, Default::default(), bool;
    /// Clutch minimum predicted drop in blocks.
    clutch_min_drop: "clutchMinDrop", i32, Default::default(), int;
    /// Clutch automatic hotbar selection.
    clutch_auto_select: "clutchAutoSelect", bool, Default::default(), bool;
    /// Clutch camera restoration.
    clutch_restore_look: "clutchRestoreLook", bool, Default::default(), bool;
    /// Clutch recent damage requirement.
    clutch_damage_only: "clutchDamageOnly", bool, Default::default(), bool;
    /// Clutch void-only auto trigger.
    clutch_void_only: "clutchVoidOnly", bool, Default::default(), bool;
    /// Clutch lethal-fall auto trigger.
    clutch_lethal_fall: "clutchLethalFall", bool, Default::default(), bool;
    /// Clutch require-backwards auto trigger.
    clutch_require_backwards: "clutchRequireBackwards", bool, Default::default(), bool;
    /// Clutch max yaw/pitch step per tick when aiming (5..=180).
    clutch_aim_speed: "clutchAimSpeed", i32, 90, int;
    /// Clutch ticks to wait after confirm before restoring look (0..=10).
    clutch_snapback_delay_ticks: "clutchSnapbackDelayTicks", i32, Default::default(), int;
    /// Clutch max yaw/pitch step per tick when restoring look (5..=180).
    clutch_snapback_speed: "clutchSnapbackSpeed", i32, 180, int;
    /// Clutch sideways-only placement (skip Up faces).
    clutch_sideways_only: "clutchSidewaysOnly", bool, Default::default(), bool;
    /// Clutch maximum blocks per fall sequence (1..=5).
    clutch_max_blocks: "clutchMaxBlocks", i32, 1, int;
    /// Clutch hotbar block selection mode (0=largest, 1=first, 2=prefer common).
    clutch_block_select: "clutchBlockSelect", i32, Default::default(), int;
    /// Clutch comma-separated block blacklist substrings.
    clutch_block_blacklist: "clutchBlockBlacklist", String, Default::default(), text;
    /// Clutch hotbar slot restoration toggle.
    clutch_restore_slot: "clutchRestoreSlot", bool, true, bool;
    /// Clutch ticks to wait after confirm before restoring slot (0..=10).
    clutch_slot_return_delay_ticks: "clutchSlotReturnDelayTicks", i32, Default::default(), int;
    /// `clicker.NoHurtCamEnabled`
    no_hurt_cam: "noHurtCam", bool, Default::default(), bool;
    /// `clicker.SprintEnabled`
    sprint: "sprint", bool, Default::default(), bool;
    /// `clicker.TntTimerEnabled`
    tnt_timer: "tntTimer", bool, Default::default(), bool;
    /// Visual overlay setting for `hitParticles`.
    hit_particles: "hitParticles", bool, false, bool;
    /// Visual overlay setting for `jumpCircles`.
    jump_circles: "jumpCircles", bool, false, bool;
    /// Visual overlay setting for `closestPlayerMode`.
    closest_player_mode: "closestPlayerMode", i32, 0, int;
    /// Visual overlay setting for `hitParticleShape`.
    hit_particle_shape: "hitParticleShape", i32, 0, int;
    /// Visual overlay setting for `hitParticleCount`.
    hit_particle_count: "hitParticleCount", i32, 14, int;
    /// Visual overlay setting for `jumpCircleRadius`.
    jump_circle_radius: "jumpCircleRadius", i32, 2, int;
    /// Visual overlay setting for `trajectoryGlow`.
    trajectory_glow: "trajectoryGlow", i32, 65, int;
    /// Visual overlay setting for `closestPlayerPortrait`.
    closest_player_portrait: "closestPlayerPortrait", bool, true, bool;
    /// Visual overlay setting for `tntTimerPulse`.
    tnt_timer_pulse: "tntTimerPulse", bool, true, bool;
    /// `clicker.WTapEnabled`
    w_tap: "wTap", bool, Default::default(), bool;
    /// `clicker.WTapMode`
    w_tap_mode: "wTapMode", i32, 0, int;
    /// `clicker.WTapChance`
    w_tap_chance: "wTapChance", i32, 100, int;
    /// `clicker.WTapDelayTicks`
    w_tap_delay_ticks: "wTapDelayTicks", i32, 0, int;
    /// `clicker.WTapHoldTicks`
    w_tap_hold_ticks: "wTapHoldTicks", i32, 2, int;
    /// `clicker.WTapCooldownTicks`
    w_tap_cooldown_ticks: "wTapCooldownTicks", i32, 0, int;
    /// `clicker.WTapOnlyOnGround`
    w_tap_only_on_ground: "wTapOnlyOnGround", bool, false, bool;
    /// `clicker.WTapPlayersOnly`
    w_tap_players_only: "wTapPlayersOnly", bool, true, bool;
    /// `clicker.WTapRequireWeapon`
    w_tap_require_weapon: "wTapRequireWeapon", bool, false, bool;
    /// `clicker.JumpResetEnabled`
    jump_reset: "jumpReset", bool, Default::default(), bool;
    /// `clicker.HitSelectEnabled`
    hit_select: "hitSelect", bool, Default::default(), bool;
    /// `clicker.TrajectoriesEnabled`
    trajectories: "trajectories", bool, Default::default(), bool;
    /// `clicker.MurderMysteryEnabled`
    murder_mystery: "murderMystery", bool, Default::default(), bool;
    /// `clicker.BreakProgressEnabled`
    break_progress: "breakProgress", bool, Default::default(), bool;
    /// `clicker.RadarEnabled`
    radar: "radar", bool, Default::default(), bool;
    /// `clicker.PlayerEspEnabled`
    player_esp: "playerEsp", bool, Default::default(), bool;
    /// `clicker.PointersEnabled`
    pointers: "pointers", bool, Default::default(), bool;
    /// `clicker.FullbrightEnabled`
    fullbright: "fullbright", bool, Default::default(), bool;
    /// `clicker.NoJumpDelayEnabled`
    no_jump_delay: "noJumpDelay", bool, Default::default(), bool;
    /// `clicker.FreecamEnabled`
    freecam: "freecam", bool, Default::default(), bool;
    /// `clicker.FreecamSpeed`
    freecam_speed: "freecamSpeed", f32, 1.0, float;
    /// `clicker.FreecamStaySneaking`
    freecam_stay_sneaking: "freecamStaySneaking", bool, true, bool;
    /// `clicker.FreecamDisableOnDamage`
    freecam_disable_on_damage: "freecamDisableOnDamage", bool, true, bool;
    /// `clicker.FreecamAllowInteract`
    freecam_allow_interact: "freecamAllowInteract", bool, false, bool;
    /// `clicker.FreecamShowBody`
    freecam_show_body: "freecamShowBody", bool, true, bool;
    /// `clicker.BaseFinderEnabled`
    base_finder: "baseFinder", bool, Default::default(), bool;
    /// `clicker.BaseFinderRange`
    base_finder_range: "baseFinderRange", i32, 8, int;
    /// `clicker.BaseFinderMinScore`
    base_finder_min_score: "baseFinderMinScore", i32, 6, int;
    /// `clicker.BaseFinderMinSpawnDist`
    base_finder_min_spawn_dist: "baseFinderMinSpawnDist", i32, 0, int;
    /// `clicker.BaseFinderIgnoreNatural`
    base_finder_ignore_natural: "baseFinderIgnoreNatural", bool, true, bool;
    /// `clicker.BaseFinderColumns`
    base_finder_columns: "baseFinderColumns", bool, true, bool;
    /// `clicker.BaseFinderTracers`
    base_finder_tracers: "baseFinderTracers", bool, true, bool;
    /// `clicker.BaseFinderHud`
    base_finder_hud: "baseFinderHud", bool, true, bool;
    /// `clicker.BaseFinderNotify`
    base_finder_notify: "baseFinderNotify", bool, true, bool;
    /// `clicker.BaseFinderSaveLog`
    base_finder_save_log: "baseFinderSaveLog", bool, false, bool;
    /// `clicker.BaseFinderEntities`
    base_finder_entities: "baseFinderEntities", bool, true, bool;
    /// `clicker.BaseFinderTunnels`
    base_finder_tunnels: "baseFinderTunnels", bool, false, bool;
    /// `clicker.BaseFinderPersist`
    base_finder_persist: "baseFinderPersist", bool, true, bool;
    /// Palette-gated section scan (redstone, pistons/observers, beehives, amethyst heat).
    base_finder_section_clues: "baseFinderSectionClues", bool, true, bool;
    /// Block-light edge anomaly scan (Y=-58..30, light 0 beside open 4).
    base_finder_light_scan: "baseFinderLightScan", bool, true, bool;
    /// Growth-length activity clues (kelp, vines, cave vines, bamboo, cocoa, immature amethyst).
    base_finder_growth_clues: "baseFinderGrowthClues", bool, false, bool;
    /// Expanded live object outlines (up to 2,048) and crosshair inspect card.
    base_finder_inspect_card: "baseFinderInspectCard", bool, true, bool;
    /// `clicker.BaseFinderAutoRtp`
    base_finder_auto_rtp: "baseFinderAutoRtp", bool, false, bool;
    /// `clicker.BaseFinderRtpDelaySec`
    base_finder_rtp_delay_sec: "baseFinderRtpDelaySec", i32, 20, int;
    /// `clicker.MascotsEnabled`
    mascots: "mascots", bool, Default::default(), bool;
    /// Show Aoko Aozaki mascot.
    mascot_aoko: "mascotAoko", bool, true, bool;
    /// Show Alice Kuonji mascot.
    mascot_alice: "mascotAlice", bool, true, bool;
    /// Pixel size multiplier (1..=5 px per art pixel).
    mascot_size: "mascotSize", i32, 2, int;
    /// `clicker.JumpResetChance`
    jump_reset_chance: "jumpResetChance", i32, Default::default(), int;
    /// `jumpResetRandomize`
    jump_reset_randomize: "jumpResetRandomize", bool, Default::default(), bool;
    /// `clicker.JumpResetDelayTicks`
    jump_reset_delay_ticks: "jumpResetDelayTicks", i32, Default::default(), int;
    /// `clicker.JumpResetHoldMs`
    jump_reset_hold_ms: "jumpResetHoldMs", i32, Default::default(), int;
    /// `clicker.JumpResetCooldownTicks`
    jump_reset_cooldown_ticks: "jumpResetCooldownTicks", i32, Default::default(), int;
    /// `clicker.JumpResetRequireForward`
    jump_reset_require_forward: "jumpResetRequireForward", bool, Default::default(), bool;
    /// `clicker.JumpResetRequireSprinting`
    jump_reset_require_sprinting: "jumpResetRequireSprinting", bool, Default::default(), bool;
    /// `clicker.JumpResetRequireTarget`
    jump_reset_require_target: "jumpResetRequireTarget", bool, Default::default(), bool;
    /// `clicker.JumpResetRequireWeapon`
    jump_reset_require_weapon: "jumpResetRequireWeapon", bool, Default::default(), bool;
    /// `clicker.JumpResetRequireMouse`
    jump_reset_require_mouse: "jumpResetRequireMouse", bool, Default::default(), bool;
    /// `clicker.JumpResetRequireKnockback`
    jump_reset_require_knockback: "jumpResetRequireKnockback", bool, Default::default(), bool;
    /// `InputHooks.GetModuleKey("autoclicker")`
    keybind_autoclicker: "keybindAutoclicker", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("rightclick")`
    keybind_right_click: "keybindRightClick", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("aimassist")`
    keybind_aim_assist: "keybindAimAssist", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("triggerbot")`
    keybind_triggerbot: "keybindTriggerbot", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("killaura")`
    keybind_kill_aura: "keybindKillAura", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("speedbridge")`
    keybind_speed_bridge: "keybindSpeedBridge", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("gtbhelper")`
    keybind_gtb_helper: "keybindGtbHelper", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("nametags")`
    keybind_nametags: "keybindNametags", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("closestplayer")`
    keybind_closest_player: "keybindClosestPlayer", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("fightstatus")`
    keybind_fight_status: "keybindFightStatus", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("chestesp")`
    keybind_chest_esp: "keybindChestEsp", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("cheststealer")`
    keybind_chest_stealer: "keybindChestStealer", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("refill")`
    keybind_refill: "keybindRefill", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("blockesp")`
    keybind_block_esp: "keybindBlockEsp", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("bedplates")`
    keybind_bed_plates: "keybindBedPlates", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("pixelpartyassist")`
    keybind_pixel_party_assist: "keybindPixelPartyAssist", i32, Default::default(), int;
    /// AutoMace module keybind.
    keybind_auto_mace: "keybindAutoMace", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("autorod")`
    keybind_auto_rod: "keybindAutoRod", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("throwpot")`
    keybind_throwpot: "keybindThrowpot", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("autoheal")`
    keybind_autoheal: "keybindAutoheal", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("autotool")`
    keybind_auto_tool: "keybindAutoTool", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("fireballwarning")`
    keybind_fireball_warning: "keybindFireballWarning", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("fastplace")`
    keybind_fast_place: "keybindFastPlace", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("blockin")`
    keybind_block_in: "keybindBlockIn", i32, Default::default(), int;
    /// Clutch toggle key.
    keybind_clutch: "keybindClutch", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("nohurtcam")`
    keybind_no_hurt_cam: "keybindNoHurtCam", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("sprint")`
    keybind_sprint: "keybindSprint", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("tnttimer")`
    keybind_tnt_timer: "keybindTntTimer", i32, Default::default(), int;
    /// Visual overlay setting for `keybindHitParticles`.
    keybind_hit_particles: "keybindHitParticles", i32, 0, int;
    /// Visual overlay setting for `keybindJumpCircles`.
    keybind_jump_circles: "keybindJumpCircles", i32, 0, int;
    /// `InputHooks.GetModuleKey("wtap")`
    keybind_w_tap: "keybindWTap", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("jumpreset")`
    keybind_jump_reset: "keybindJumpReset", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("hitselect")`
    keybind_hit_select: "keybindHitSelect", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("trajectories")`
    keybind_trajectories: "keybindTrajectories", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("murdermystery")`
    keybind_murder_mystery: "keybindMurderMystery", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("breakprogress")`
    keybind_break_progress: "keybindBreakProgress", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("radar")`
    keybind_radar: "keybindRadar", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("playeresp")`
    keybind_player_esp: "keybindPlayerEsp", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("pointers")`
    keybind_pointers: "keybindPointers", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("fullbright")`
    keybind_fullbright: "keybindFullbright", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("nojumpdelay")`
    keybind_no_jump_delay: "keybindNoJumpDelay", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("freecam")`
    keybind_freecam: "keybindFreecam", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("basefinder")`
    keybind_base_finder: "keybindBaseFinder", i32, Default::default(), int;
    /// `InputHooks.GetModuleKey("mascots")`
    keybind_mascots: "keybindMascots", i32, Default::default(), int;
    /// `clicker.HudEditorActive`
    hud_editor: "hudEditor", bool, Default::default(), bool;
}

impl ConfigPayload {
    fn push_bool(&self, out: &mut String, key: &str, value: bool) {
        push_key(out, key);
        out.push_str(if value { "true" } else { "false" });
    }

    fn push_int(&self, out: &mut String, key: &str, value: i32) {
        push_key(out, key);
        out.push_str(value.to_string().as_str());
    }

    fn push_float(&self, out: &mut String, key: &str, value: f32) {
        push_key(out, key);
        out.push_str(format_f32(value).as_str());
    }

    fn push_text(&self, out: &mut String, key: &str, value: &str) {
        push_key(out, key);
        out.push_str(escape_json_string(value).as_str());
    }
}

fn push_key(out: &mut String, key: &str) {
    out.push_str(",\"");
    out.push_str(key);
    out.push_str("\":");
}

/// `System.Text.Json` writes a `float` in shortest round-trip form with no
/// trailing `.0`; Rust's `Display` for `f32` matches that for every value the
/// config payload can carry.
fn format_f32(value: f32) -> String {
    if !value.is_finite() {
        return "0".to_owned();
    }
    format!("{value}")
}

/// JSON string literal, escaping exactly as `System.Text.Json` escapes the
/// printable ASCII the payload carries.
fn escape_json_string(value: &str) -> String {
    serde_json::to_string(value).unwrap_or_else(|_| "\"\"".to_owned())
}

/// Maps a notification verbosity name to the bridge's numeric level.
#[must_use]
pub fn notifications_level_to_index(level: Option<&str>) -> i32 {
    let Some(level) = level else {
        return 1;
    };
    match level.trim().to_lowercase().as_str() {
        "critical" | "crit" | "error" => 0,
        "important" | "warning" | "warn" => 1,
        "info" | "normal" => 2,
        "debug" | "verbose" | "dev" => 3,
        _ => 1,
    }
}

/// `GameStateClient.ModuleListStyleToIndex`.
#[must_use]
pub fn module_list_style_to_index(style_name: Option<&str>) -> i32 {
    let Some(style_name) = style_name else {
        return 0;
    };
    let normalized = style_name.trim().to_lowercase();
    if normalized.is_empty() {
        return 0;
    }

    match normalized.as_str() {
        "default" => 0,
        "minimal" => 1,
        "outlined" => 2,
        "glass" => 3,
        "bold" => 4,
        "classic" => 5,
        "modern" => 6,
        "eclipse" => 7,
        _ => 0,
    }
}

/// `GameStateClient.NormalizeDetectedVersion`.
///
/// Returns the bridge-family version token the host keys its capability
/// fallback and DLL choice on, or `None` when the text carries no usable token.
#[must_use]
pub fn normalize_detected_version(raw: Option<&str>) -> Option<&'static str> {
    let raw = raw?;
    let value = raw.trim().to_lowercase();
    if value.is_empty() {
        return None;
    }

    if contains_version_token(&value, "26.4") {
        return Some("26.4");
    }
    if contains_version_token(&value, "26.3") {
        return Some("26.3");
    }
    if contains_version_token(&value, "26.2") {
        return Some("26.2");
    }
    if contains_version_token(&value, "26.1")
        || value == "26"
        || value == "minecraft 26"
        || value.starts_with("26.")
    {
        return Some("26.1");
    }
    if contains_version_token(&value, "1.21") || value == "1.21" {
        return Some("1.21");
    }
    if contains_version_token(&value, "1.8.9") || value == "1.8" || value.starts_with("1.8.") {
        return Some("1.8.9");
    }

    None
}

/// Whether `version` appears as a version token, not as part of another number.
///
/// Equivalent to the managed `(?<![\d.])ESC(?![0-9])`, so a library version such
/// as log4j `2.26.0` never matches `26.2`.
fn contains_version_token(value: &str, version: &str) -> bool {
    for (index, _) in value.char_indices() {
        let Some(rest) = value[index..].strip_prefix(version) else {
            continue;
        };

        let before_is_boundary = match value[..index].chars().next_back() {
            None => true,
            Some(previous) => !previous.is_ascii_digit() && previous != '.',
        };
        let after_is_boundary = rest
            .chars()
            .next()
            .is_none_or(|next| !next.is_ascii_digit());

        if before_is_boundary && after_is_boundary {
            return true;
        }
    }

    false
}

/// `GameStateClient.ResolveBridgeDllName`: `26.*` and `1.21*` share the modern DLL.
#[must_use]
pub fn resolve_bridge_dll_name(resolved_version: &str) -> &'static str {
    let version = resolved_version.trim();
    if version.is_empty() {
        return "bridge.dll";
    }

    let lowered = version.to_lowercase();
    if lowered.starts_with("26.") || lowered.starts_with("1.21") {
        return "bridge_261.dll";
    }

    "bridge.dll"
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn default_line_is_byte_exact() {
        let expected = concat!(
            "{\"type\":\"config\",\"perfDiagnostics\":false,\"armed\":false,\"clicking\":false,\"minCPS\":0,\"maxCPS\":0,",
            "\"left\":false,\"right\":false,\"rightMinCPS\":0,\"rightMaxCPS\":0,\"rightBlock\":false,",
            "\"breakBlocks\":false,\"jitter\":false,\"randomizationMode\":0,\"clickInChests\":false,\"aimAssist\":false,",
            "\"aimAssistFov\":0,\"aimAssistRange\":0,\"aimAssistStrength\":0,\"aimAssistPriority\":0,\"aimAssistArea\":0,\"aimAssistIgnoreTeams\":false,\"aimAssistIgnoreInvisible\":false,\"aimAssistVisibleOnly\":false,\"aimAssistIgnoreFriends\":false,\"aimAssistFriends\":\"\",\"triggerbot\":false,",
            "\"triggerbotCooldownAware\":false,\"triggerbotMinCooldownScale\":0,\"triggerbotOnlyCrit\":false,",
            "\"triggerbotReactionJitterMs\":0,\"killAura\":false,\"killAuraCpsMode\":\"\",\"killAuraMode\":\"\",",
            "\"killAuraSort\":\"\",\"killAuraAutoBlock\":\"\",\"killAuraAttackTick\":0,",
            "\"killAuraAutoBlockRequirePress\":false,\"killAuraAutoBlockCps\":0,\"killAuraAutoBlockRange\":0,",
            "\"killAuraSwingRange\":0,\"killAuraAttackRange\":0,\"killAuraFov\":0,\"killAuraMinCps\":0,",
            "\"killAuraMaxCps\":0,\"killAuraSwitchDelay\":0,\"killAuraRotations\":\"\",\"killAuraDeadZone\":0,",
            "\"killAuraMaxTurnSpeed\":0,\"killAuraMinTurnSpeed\":0,\"killAuraAcceleration\":0,",
            "\"killAuraDeceleration\":0,\"killAuraUseOvershoot\":false,\"killAuraOvershootStrength\":0,",
            "\"killAuraOvershootRecovery\":0,\"killAuraNoiseStrength\":0,\"killAuraVisualizeAim\":false,",
            "\"killAuraSmoothBack\":false,\"killAuraMoveFix\":\"\",\"killAuraSmoothing\":0,\"killAuraRavenSmoothing\":0,",
            "\"killAuraRavenPredictTicks\":0,\"killAuraRavenYawRandom\":0,\"killAuraGrokMaxSkew\":0,",
            "\"killAuraAngleStep\":0,\"killAuraThroughWalls\":false,\"killAuraRequirePress\":false,",
            "\"killAuraAllowMining\":false,\"killAuraWeaponsOnly\":false,\"killAuraAllowTools\":false,",
            "\"killAuraInventoryCheck\":false,\"killAuraBotCheck\":false,\"killAuraPlayers\":false,",
            "\"killAuraBosses\":false,\"killAuraMobs\":false,\"killAuraAnimals\":false,\"killAuraGolems\":false,",
            "\"killAuraSilverfish\":false,\"killAuraTeams\":false,\"killAuraShowTarget\":\"\",\"killAuraDebug\":\"\",",
            "\"killAuraRandomize\":false,\"killAuraRandomizeRange\":0,\"killAuraYRandomize\":0,",
            "\"killAuraLbHorizontalSpeed\":0,\"killAuraLbVerticalSpeed\":0,\"killAuraLbSmooth\":0,",
            "\"killAuraLbPredict\":false,\"killAuraLbPredictSize\":0,\"killAuraLbRandomize\":false,",
            "\"killAuraLbRandomRange\":0,\"killAuraLbHorizontalSearch\":0,\"killAuraLbBodyMin\":0,",
            "\"killAuraLbBodyMax\":0,\"speedBridge\":false,\"speedBridgeBlockOnly\":false,\"speedBridgeDelayMs\":0,",
            "\"speedBridgeHoldingShiftOnly\":false,\"speedBridgeLookingDownOnly\":false,\"gtbHelper\":false,",
            "\"pixelPartyAssist\":false,\"pixelPartyScanRadius\":0,\"pixelPartyAutoLook\":false,",
            "\"pixelPartyAutoWalk\":false,\"gtbHint\":\"-\",\"gtbCount\":0,\"gtbPreview\":\"-\",\"nametags\":false,",
            "\"nickHiderEnabled\":false,\"nickHiderAlias\":\"\",\"showModuleList\":false,\"moduleListStyle\":0,\"moduleListEffects\":false,",
            "\"showLogo\":false,\"notificationsEnabled\":true,\"notificationsLevel\":1,\"guiTheme\":\"\",\"supportsStatePatches\":true,\"closestPlayerInfo\":false,",
            "\"fightStatus\":false,\"nametagShowHealth\":false,\"nametagShowArmor\":false,",
            "\"nametagShowHeldItem\":false,\"nametagHideVanilla\":false,\"nametagOpacity\":100,",
            "\"reloadMappingsNonce\":0,\"nametagRange\":0,\"chestEsp\":false,\"chestEspRange\":0,",
            "\"chestStealerEnabled\":false,\"chestStealerDelayMs\":0,\"chestStealerMenuCheck\":false,",
            "\"chestStealerTitleCheck\":false,\"chestStealerCustomItemsCheck\":false,",
            "\"chestStealerPhysicalCheck\":false,\"refillEnabled\":false,\"refillDelayMs\":0,",
            "\"blockEspEnabled\":false,\"blockEspBoxes\":false,\"blockEsp3d\":false,\"chestEsp3d\":false,\"playerEsp3d\":false,\"blockEspTracers\":false,\"blockEspHud\":false,",
            "\"blockEspMaxCount\":0,\"blockEspRange\":0,\"blockEspBlocks\":\"\",\"bedPlatesEnabled\":false,",
            "\"bedPlatesShowDistance\":false,\"bedPlatesRange\":0,\"backtrackEnabled\":false,\"backtrackDelayMs\":0,",
            "\"backtrackMinRange\":0,\"backtrackMaxRange\":0,",
            "\"backtrackCooldownMs\":0,\"backtrackRetreatOnly\":false,",
            "\"backtrackReleaseOnHit\":false,\"backtrackWeaponOnly\":false,",
            "\"backtrackShowPosition\":false,\"reachEnabled\":false,\"reachMin\":0,\"reachMax\":0,",
            "\"reachChance\":0,\"reachChanceMode\":0,\"reachOnlyWhileSprinting\":false,\"reachDisableInWater\":false,",
            "\"reachVerticalCheck\":false,\"velocityEnabled\":false,\"velocityHorizontal\":0,\"velocityVertical\":0,",
            "\"velocityChance\":0,\"autoTotemEnabled\":false,\"autoTotemMode\":0,\"autoTotemHealth\":0,",
            "\"autoTotemElytra\":false,\"autoTotemDelay\":0,\"autoTotemBehaviorMode\":0,\"autoTotemPrediction\":false,",
            "\"autoTotemPredictionMargin\":0,\"autoTotemOffhandMode\":0,\"autoTotemRefill\":false,",
            "\"autoMaceEnabled\":false,\"autoMaceMinFallDistance\":0,\"autoMaceOnlyWithMace\":false,",
            "\"autoMaceCooldownAware\":false,\"autoMaceMinCooldownScale\":0,\"autoMaceOncePerFall\":false,",
            "\"autoRodEnabled\":false,\"autoRodSlotMode\":0,\"autoRodVerifyForcedSlot\":false,",
            "\"autoRodExtensionTicks\":0,\"autoRodHoldToExtend\":false,",
            "\"autoRodSkipOnEntity\":false,\"autoRodSwitchToWeapon\":false,",
            "\"autoRodAdaptiveExtension\":false,\"autoRodReleaseOnHitMiss\":false,\"autoRodProjectileMode\":0,",
            "\"autoRodDelayVariation\":0,\"autoRodCastDelayTicks\":2,\"throwpotEnabled\":false,",
            "\"throwpotMode\":1,\"throwpotMaxThrows\":9,\"throwpotIntervalTicks\":4,\"throwpotRequireLookDown\":false,",
            "\"autoHealEnabled\":false,\"autoHealHealth\":0,\"autoHealDelayMs\":0,\"autoCrystalEnabled\":false,",
            "\"autoCrystalMinDamage\":6,\"autoCrystalMaxSelfDamage\":6,\"autoCrystalPlaceRange\":4.5,",
            "\"autoCrystalBreakRange\":4.5,\"autoCrystalDelayTicks\":2,\"autoCrystalSequential\":false,",
            "\"autoCrystalFacePlace\":false,\"autoCrystalAntiSuicide\":true,\"autoCrystalPlayersOnly\":true,",
            "\"autoCrystalRotate\":true,\"autoCrystalRotationMode\":\"silent\",\"autoCrystalMaxRotationDegrees\":180,",
            "\"autoCrystalObsidianBase\":true,\"anchorAuraEnabled\":false,\"anchorAuraTargetRange\":10,",
            "\"anchorAuraMinDamage\":6,\"anchorAuraMaxSelfDamage\":6,\"anchorAuraPlaceRange\":4.5,",
            "\"anchorAuraBreakRange\":4.5,\"anchorAuraDelayTicks\":2,\"anchorAuraRotate\":true,",
            "\"anchorAuraRotationMode\":\"silent\",\"anchorAuraMaxRotationDegrees\":180,",
            "\"anchorAuraAntiSuicide\":true,\"autoToolEnabled\":false,\"autoToolSwapWeapon\":false,",
            "\"autoToolInstantSwap\":false,\"autoToolSwapToDelay\":0,\"autoToolSwapBack\":false,",
            "\"autoToolSwapBackDelay\":0,\"autoToolRequireMouseDown\":false,\"autoToolOnlySneaking\":false,",
            "\"autoToolBedwarsMode\":false,\"antiDebuffEnabled\":false,\"hitDelayFixEnabled\":false,",
            "\"fireballWarning\":false,\"fireballWarningBox\":false,\"fireballWarning3d\":false,\"fireballWarningArrow\":false,",
            "\"fireballWarningSound\":false,\"fastPlace\":false,\"blockInEnabled\":false,\"blockInDelayMs\":0,",
            "\"clutchEnabled\":false,\"clutchMinDrop\":0,\"clutchAutoSelect\":false,\"clutchRestoreLook\":false,\"clutchDamageOnly\":false,",
            "\"clutchVoidOnly\":false,\"clutchLethalFall\":false,\"clutchRequireBackwards\":false,",
            "\"clutchAimSpeed\":90,\"clutchSnapbackDelayTicks\":0,\"clutchSnapbackSpeed\":180,",
            "\"clutchSidewaysOnly\":false,\"clutchMaxBlocks\":1,\"clutchBlockSelect\":0,",
            "\"clutchBlockBlacklist\":\"\",\"clutchRestoreSlot\":true,\"clutchSlotReturnDelayTicks\":0,",
            "\"noHurtCam\":false,\"sprint\":false,\"tntTimer\":false,\"hitParticles\":false,\"jumpCircles\":false,\"closestPlayerMode\":0,\"hitParticleShape\":0,\"hitParticleCount\":14,\"jumpCircleRadius\":2,\"trajectoryGlow\":65,\"closestPlayerPortrait\":true,\"tntTimerPulse\":true,\"wTap\":false,\"wTapMode\":0,\"wTapChance\":100,\"wTapDelayTicks\":0,\"wTapHoldTicks\":2,\"wTapCooldownTicks\":0,\"wTapOnlyOnGround\":false,\"wTapPlayersOnly\":true,\"wTapRequireWeapon\":false,\"jumpReset\":false,",
            "\"hitSelect\":false,\"trajectories\":false,\"murderMystery\":false,\"breakProgress\":false,",
            "\"radar\":false,\"playerEsp\":false,\"pointers\":false,\"fullbright\":false,\"noJumpDelay\":false,",
            "\"freecam\":false,\"freecamSpeed\":1,\"freecamStaySneaking\":true,\"freecamDisableOnDamage\":true,",
            "\"freecamAllowInteract\":false,\"freecamShowBody\":true,",
            "\"baseFinder\":false,\"baseFinderRange\":8,\"baseFinderMinScore\":6,\"baseFinderMinSpawnDist\":0,",
            "\"baseFinderIgnoreNatural\":true,\"baseFinderColumns\":true,\"baseFinderTracers\":true,",
            "\"baseFinderHud\":true,\"baseFinderNotify\":true,\"baseFinderSaveLog\":false,",
            "\"baseFinderEntities\":true,\"baseFinderTunnels\":false,\"baseFinderPersist\":true,",
            "\"baseFinderSectionClues\":true,\"baseFinderLightScan\":true,",
            "\"baseFinderGrowthClues\":false,\"baseFinderInspectCard\":true,",
            "\"baseFinderAutoRtp\":false,\"baseFinderRtpDelaySec\":20,",
            "\"mascots\":false,\"mascotAoko\":true,\"mascotAlice\":true,\"mascotSize\":2,",
            "\"jumpResetChance\":0,\"jumpResetRandomize\":false,\"jumpResetDelayTicks\":0,\"jumpResetHoldMs\":0,\"jumpResetCooldownTicks\":0,\"jumpResetRequireForward\":false,\"jumpResetRequireSprinting\":false,\"jumpResetRequireTarget\":false,\"jumpResetRequireWeapon\":false,\"jumpResetRequireMouse\":false,\"jumpResetRequireKnockback\":false,\"keybindAutoclicker\":0,\"keybindRightClick\":0,\"keybindAimAssist\":0,",
            "\"keybindTriggerbot\":0,\"keybindKillAura\":0,\"keybindSpeedBridge\":0,\"keybindGtbHelper\":0,",
            "\"keybindNametags\":0,\"keybindClosestPlayer\":0,\"keybindFightStatus\":0,\"keybindChestEsp\":0,",
            "\"keybindChestStealer\":0,\"keybindRefill\":0,\"keybindBlockEsp\":0,\"keybindBedPlates\":0,",
            "\"keybindPixelPartyAssist\":0,\"keybindAutoMace\":0,\"keybindAutoRod\":0,\"keybindThrowpot\":0,",
            "\"keybindAutoheal\":0,\"keybindAutoTool\":0,\"keybindFireballWarning\":0,\"keybindFastPlace\":0,",
            "\"keybindBlockIn\":0,\"keybindClutch\":0,\"keybindNoHurtCam\":0,\"keybindSprint\":0,\"keybindTntTimer\":0,\"keybindHitParticles\":0,\"keybindJumpCircles\":0,\"keybindWTap\":0,",
            "\"keybindJumpReset\":0,\"keybindHitSelect\":0,\"keybindTrajectories\":0,\"keybindMurderMystery\":0,",
            "\"keybindBreakProgress\":0,\"keybindRadar\":0,\"keybindPlayerEsp\":0,\"keybindPointers\":0,",
            "\"keybindFullbright\":0,\"keybindNoJumpDelay\":0,\"keybindFreecam\":0,\"keybindBaseFinder\":0,\"keybindMascots\":0,\"hudEditor\":false,\"hudLayout\":{\"modulelist\":{\"x\":0.985,\"y\":0.02,",
            "\"scale\":1},\"closestplayer\":{\"x\":0.5,\"y\":0.78,\"scale\":1},\"pixelparty\":{\"x\":0.5,\"y\":0.66,",
            "\"scale\":1},\"chestesplist\":{\"x\":0.015,\"y\":0.3,\"scale\":1},\"gtbhint\":{\"x\":0.5,\"y\":0.62,\"scale\":1},",
            "\"nametags\":{\"x\":0,\"y\":0,\"scale\":1},\"blockesplist\":{\"x\":0.015,\"y\":0.56,\"scale\":1},",
            "\"radar\":{\"x\":0.015,\"y\":0.02,\"scale\":1},\"basefinder\":{\"x\":0.015,\"y\":0.4,\"scale\":1},",
            "\"mascotaoko\":{\"x\":0.02,\"y\":0.72,\"scale\":1},\"mascotalice\":{\"x\":0.88,\"y\":0.72,\"scale\":1}}}\n",
        );
        assert_eq!(
            ConfigPayload::default().to_line(&HudLayout::new()),
            expected
        );
    }

    #[test]
    fn normalize_detected_version_recognizes_26_4() {
        assert_eq!(normalize_detected_version(Some("26.4.1")), Some("26.4"));
        assert_eq!(
            normalize_detected_version(Some("Minecraft 26.4.1")),
            Some("26.4")
        );
        assert_eq!(normalize_detected_version(Some("2.26.4")), None);
        assert_eq!(resolve_bridge_dll_name("26.4.1"), "bridge_261.dll");
    }
}
