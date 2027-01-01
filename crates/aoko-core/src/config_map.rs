//! The one mapping from [`Profile`] and the controller's switches to the `config` frame's
//! [`ConfigPayload`].
//!
//! The managed host built the frame from `Clicker` properties. Those properties had two
//! writers: `Profile.ApplyToClicker` (`Profile.cs:727-903`) filled them from the saved
//! settings, and the switch buttons changed them at runtime, which is why the frame reported
//! live state. This port keeps the two halves apart — the profile is the saved settings, the
//! [`EnabledFlag`] set is what is running now — so the frame reads both and writes neither
//! back:
//!
//! * a **module boolean** comes from the switch set, keyed by
//!   [`module_catalog::MODULE_WIRE_KEYS`], because a switch press is what the managed
//!   `Clicker` property changed. `armed` is one of these: the managed `Clicker.IsArmed` is
//!   this port's `LeftClick` switch. The frame used to send the profile's saved boolean here,
//!   which meant a module the user switched on told the bridge it was off. The set is written
//!   back into the profile by [`set_switch`] on save, and read back out of it when a profile is
//!   adopted, and nowhere else — the managed save sites rebuilt the profile from the `Clicker`
//!   (`MainWindow.xaml.cs:956-958`), so a module left on survived a restart. The profile's
//!   `*_enabled` fields are that saved copy, never a second source for the frame;
//! * everything else comes from the profile, including the sub-settings a module owns
//!   (`pixelPartyAutoLook`, `nametagHideVanilla`, `left`, ...).
//!
//! The struct literal below is deliberately exhaustive — there is no
//! `..ConfigPayload::default()` — so adding a payload field is a compile error until it has a
//! source here. `every_payload_key_has_a_live_source` is the runtime half: it serialises a
//! profile with every setting off its default and a switch set with every switch on, and
//! requires every key to move.
//!
//! Three fields are derived rather than copied, because the managed `Clicker` derived them:
//!
//! * `jitter` is `Clicker.JitterEnabled`, which is `RandomizationMode != Basic`
//!   (`Clicker.cs:350`), so it follows the mode. This is the one key a switch *could* feed —
//!   `EnabledFlag::Jitter` exists for it — and it deliberately does not: nothing in the app
//!   writes that switch, so the frame would disagree with the clicker that jitters. See
//!   `module_catalog::MODULE_WIRE_KEY_EXCEPTIONS`.
//! * `nick_hider_enabled` is `Clicker.IsNickHiderActive`, which is `NickHiderEnabled`
//!   **and** a non-empty normalised alias (`Clicker.cs:981`): the switch from the module set,
//!   the alias from the profile.
//! * `block_esp_blocks` is `Clicker.BlockEspBlocksSerialized`, the delimited target string
//!   built from the profile's targets (`Clicker.cs:1343`).
//!
//! Two parameters are runtime state rather than profile settings, so they arrive from the
//! controller instead of a field:
//!
//! * `hudEditor` — the managed frame read `Clicker.HudEditorActive`, which the window toggled
//!   and no profile field ever carried. `AppController::set_hud_editor` owns it.
//! * `reloadMappingsNonce` — the managed host bumped a counter when the user asked to reload
//!   mappings (`MainWindow.xaml.cs:1397-1404`), and the bridge reloads when it sees a new
//!   value. `AppController::request_mapping_reload` owns it.
//! * `clicking` — `Clicker.IsClicking` (`Clicker.cs:247`), `Activity != None`.
//!   `AppController::is_clicking` reads the shared activity cell the two click engines write,
//!   so the key is a running stream and not a switch.
//! * `gtbHint` / `gtbCount` / `gtbPreview` — `Clicker.SetGtbState` (`Clicker.cs:2650-2655`),
//!   published by `Runtime::poll_gtb` into `AppController::set_gtb_frame`. The mask, the match
//!   count and the joined preview are the solver's own answer, which used to stop at the
//!   runtime and never reach the bridge.
//!
//! # Keys with no source at all
//!
//! `perfDiagnostics` has no profile field or UI toggle; `runtime::ingest::pump::sync_config`
//! overrides it on each sent frame from the connection's `AOKO_PERF_DIAGNOSTICS` flag, keeping
//! `ConfigPayload::default()` deterministic for fixture tests. The test pins the list in both
//! directions, so a key cannot quietly join it and a key that gains a source has to leave it.
//!
//! `supportsStatePatches` is not a setting and never will be: `to_line` writes the literal
//! `true` for every frame, as the managed host did (`GameStateClient.cs:1426`: the modern
//! bridge only emits partial fast-state packets after this explicit opt-in, so an older loader
//! that does not read the key keeps receiving complete V1-compatible state documents). The
//! opt-in is the host's, not the user's, so a profile has nothing to say about it: a wired frame
//! and `ConfigPayload::default()` carry the identical string.

use aoko_protocol::block_esp::{self, BlockEspTarget, BlockEspTargetData};
use aoko_protocol::config_payload::{
    module_list_style_to_index, notifications_level_to_index, ConfigPayload,
};
use aoko_protocol::module_catalog::{self, EnabledFlag};
use aoko_protocol::nick_hider;
use aoko_protocol::profile::{ClickRandomizationMode, Profile};

/// `flag => profile field, profile JSON key` entries behind [`SWITCH_PROFILE_KEYS`] and
/// [`set_switch`], so the seed table and the write arms name the same field.
macro_rules! switch_profile_fields {
    ($( $flag:ident => $field:ident, $key:literal; )*) => {
        /// The profile field that stores each module switch, by its JSON key.
        ///
        /// This is the other half of `Profile.ApplyToClicker` (`Profile.cs:727-903`): the managed apply
        /// step copied these into the `Clicker`, and the switches changed them afterwards, so the frame
        /// started out reporting the saved settings. `AppController` seeds its switch set from here
        /// when a profile is built or adopted, which is why the frame itself never reads this table: a
        /// module boolean comes from the switch, and a saved value only reaches the wire by becoming
        /// one.
        ///
        /// The keys are the profile's serde names, and the test below pins both halves: every key is a
        /// boolean on the profile, and setting it seeds exactly the switch it is paired with.
        pub(crate) const SWITCH_PROFILE_KEYS: [(EnabledFlag, &str); 55] = [
            $((EnabledFlag::$flag, $key)),*
        ];

        /// Writes one switch into the profile field that stores it.
        ///
        /// The write half of [`SWITCH_PROFILE_KEYS`], used only by
        /// `AppController::profile_for_save`: a save has to carry the live modules, the way the managed
        /// save sites rebuilt the profile from the `Clicker` (`MainWindow.xaml.cs:956-958`,
        /// `:1386-1388`, `:1414`, `:1867-1869`) instead of writing a stale copy. Nothing else writes
        /// these fields from the set, so a running module and a saved one can only differ between saves.
        ///
        /// The match is exhaustive so a new switch is a compile error, and the round-trip test in
        /// `aoko-core` proves each arm writes the field [`profile_switches`] reads back.
        pub(crate) fn set_switch(profile: &mut Profile, flag: EnabledFlag, on: bool) {
            match flag {
                $(EnabledFlag::$flag => profile.$field = on,)*
                // No stored field: `panic` is a keybind, `Jitter` is the randomization mode's shadow
                // and `HudEditorActive` is the controller's mode. See `MODULE_WIRE_KEY_EXCEPTIONS`.
                EnabledFlag::Never | EnabledFlag::Jitter | EnabledFlag::HudEditorActive => {}
            }
        }
    };
}

switch_profile_fields! {
    LeftClick => is_armed, "isArmed";
    RightClick => right_click_enabled, "rightClickEnabled";
    BreakBlocks => break_blocks_enabled, "breakBlocksEnabled";
    ClickInChests => click_in_chests, "clickInChests";
    AimAssist => aim_assist_enabled, "aimAssistEnabled";
    Triggerbot => triggerbot_enabled, "triggerbotEnabled";
    KillAura => kill_aura_enabled, "killAuraEnabled";
    SpeedBridge => speed_bridge_enabled, "speedBridgeEnabled";
    GtbHelper => gtb_helper_enabled, "gtbHelperEnabled";
    PixelPartyAssist => pixel_party_assist_enabled, "pixelPartyAssistEnabled";
    Nametags => nametags_enabled, "nametagsEnabled";
    NickHider => nick_hider_enabled, "nickHiderEnabled";
    ClosestPlayerInfo => closest_player_info_enabled, "closestPlayerInfoEnabled";
    FightStatus => fight_status_enabled, "fightStatusEnabled";
    ChestEsp => chest_esp_enabled, "chestEspEnabled";
    ChestStealer => chest_stealer_enabled, "chestStealerEnabled";
    Refill => refill_enabled, "refillEnabled";
    BlockEsp => block_esp_enabled, "blockEspEnabled";
    BedPlates => bed_plates_enabled, "bedPlatesEnabled";
    Backtrack => backtrack_enabled, "backtrackEnabled";
    Reach => reach_enabled, "reachEnabled";
    Velocity => velocity_enabled, "velocityEnabled";
    AutoTotem => auto_totem_enabled, "autoTotemEnabled";
    AutoMace => auto_mace_enabled, "autoMaceEnabled";
    AutoRod => auto_rod_enabled, "autoRodEnabled";
    Throwpot => throwpot_enabled, "throwpotEnabled";
    AutoHeal => auto_heal_enabled, "autoHealEnabled";
    AutoTool => auto_tool_enabled, "autoToolEnabled";
    AutoCrystal => auto_crystal_enabled, "autoCrystalEnabled";
    AnchorAura => anchor_aura_enabled, "anchorAuraEnabled";
    BlockIn => block_in_enabled, "blockInEnabled";
    Clutch => clutch_enabled, "clutchEnabled";
    AntiDebuff => anti_debuff_enabled, "antiDebuffEnabled";
    HitDelayFix => hit_delay_fix_enabled, "hitDelayFixEnabled";
    FireballWarning => fireball_warning_enabled, "fireballWarningEnabled";
    FastPlace => fast_place_enabled, "fastPlaceEnabled";
    NoHurtCam => no_hurt_cam_enabled, "noHurtCamEnabled";
    Sprint => sprint_enabled, "sprintEnabled";
    TntTimer => tnt_timer_enabled, "tntTimerEnabled";
    HitParticles => hit_particles_enabled, "hitParticlesEnabled";
    JumpCircles => jump_circles_enabled, "jumpCirclesEnabled";
    WTap => wtap_enabled, "wTapEnabled";
    JumpReset => jump_reset_enabled, "jumpResetEnabled";
    HitSelect => hit_select_enabled, "hitSelectEnabled";
    Trajectories => trajectories_enabled, "trajectoriesEnabled";
    MurderMystery => murder_mystery_enabled, "murderMysteryEnabled";
    BreakProgress => break_progress_enabled, "breakProgressEnabled";
    Radar => radar_enabled, "radarEnabled";
    PlayerEsp => player_esp_enabled, "playerEspEnabled";
    Pointers => pointers_enabled, "pointersEnabled";
    Fullbright => fullbright_enabled, "fullbrightEnabled";
    NoJumpDelay => no_jump_delay_enabled, "noJumpDelayEnabled";
    Freecam => freecam_enabled, "freecamEnabled";
    BaseFinder => base_finder_enabled, "baseFinderEnabled";
    Mascots => mascots_enabled, "mascotsEnabled";
}

/// The switches a profile carries, as the controller's switch set holds them.
///
/// The read half of the apply step: `AppController` seeds its set from here when a profile is
/// built or adopted, and [`set_switch`] is the only writer that runs the other way — on save
/// (`AppController::profile_for_save`), so a module the user switched on is the module the file
/// keeps. Between a save and the next load the set is the only truth, which is why the frame
/// reads the set and not these fields.
///
/// A profile that does not serialise yields no switches rather than a panic — the caller then
/// reports every module as off, which is the truth about an app that failed to read its own
/// settings.
pub(crate) fn profile_switches(profile: &Profile) -> Vec<EnabledFlag> {
    let Ok(settings) = serde_json::to_value(profile) else {
        return Vec::new();
    };
    SWITCH_PROFILE_KEYS
        .iter()
        .filter(|(_, key)| {
            settings
                .get(*key)
                .and_then(serde_json::Value::as_bool)
                .unwrap_or(false)
        })
        .map(|(flag, _)| *flag)
        .collect()
}

/// `Clicker.DisableDevOnlyModules` (`Clicker.cs:194-200`): force off every switch whose
/// catalog entry is `DevOnly` while Dev Mode is off, and report whether one was on.
///
/// A `DevOnly` module is one the GUI hides until Dev Mode is on, and
/// [`crate::clicker::toggles::toggle`] refuses its keybind for the same reason, so a switch left
/// on while Dev Mode is off is a running module with no control in either surface. The managed
/// host called this from the `DevMode` setter (`Clicker.cs:180-193`) and at the end of every
/// apply (`Profile.cs:903`).
///
/// Only the switch set is touched: the profile's `*_enabled` fields are the saved copy of it, so
/// the next save (`AppController::profile_for_save`) writes the off state back.
pub(crate) fn disable_dev_only_modules(modules: &mut Vec<EnabledFlag>, dev_mode: bool) -> bool {
    if dev_mode {
        return false;
    }

    let before = modules.len();
    modules.retain(|flag| !is_dev_only(*flag));
    before != modules.len()
}

/// Whether a switch belongs to a module the catalog marks `DevOnly`.
fn is_dev_only(flag: EnabledFlag) -> bool {
    if flag == EnabledFlag::Never {
        return false;
    }
    module_catalog::ALL
        .iter()
        .any(|entry| entry.dev_only && entry.enabled_flag == flag)
}

/// The catalog id behind a switch, for the capability check.
fn flag_module_id(flag: EnabledFlag) -> Option<&'static str> {
    if flag == EnabledFlag::Never {
        return None;
    }
    module_catalog::ALL
        .iter()
        .find(|entry| entry.enabled_flag == flag)
        .map(|entry| entry.id)
}

/// Forces off every switch whose module the connected bridge does not advertise.
///
/// Only the live switch set is touched; the profile's saved fields remain the copy a save
/// writes back. Switches without a catalog id are left alone.
pub(crate) fn mask_unsupported_modules(
    modules: &mut Vec<EnabledFlag>,
    is_supported: impl Fn(&str) -> bool,
) -> bool {
    let before = modules.len();
    modules.retain(|flag| flag_module_id(*flag).is_none_or(&is_supported));
    before != modules.len()
}

/// The frame the profile and the controller's switches produce.
///
/// Two sources: the profile owns the settings, the switch set owns which modules are live. The
/// managed host had a `Clicker` property for each, filled from the profile on apply and changed
/// by the switches at runtime, so the frame read live state; this port has the two halves
/// apart, and the frame reads the same two. The set has exactly two writers — a switch press,
/// and a save, which copies it back into the profile it is saved from
/// (`AppController::profile_for_save`) — so nothing else can move a module behind the frame's
/// back.
///
/// The profile's `*_enabled` fields are **not** a second source for the module keys: they are
/// the saved copy of the set. A save writes them from the set, an adopted profile seeds the set
/// from them ([`profile_switches`]), and between those two moments the frame neither reads them
/// nor writes them. A test that flipped `Profile::fight_status_enabled` and expected
/// `fightStatus` to move was describing the mapping this one replaced.
pub(crate) fn payload(
    profile: &Profile,
    modules: &[EnabledFlag],
    hud_editor: bool,
    reload_nonce: i32,
    clicking: bool,
    gtb: &crate::app::GtbFrame,
) -> ConfigPayload {
    let enabled = |flag: EnabledFlag| modules.contains(&flag);
    let keybind = |module: &str| profile.module_keys.get(module).copied().unwrap_or(0);
    let nick_hider_alias = nick_hider::normalize_alias(Some(&profile.nick_hider_alias));
    let nick_hider_enabled = enabled(EnabledFlag::NickHider) && !nick_hider_alias.is_empty();
    let block_esp_blocks = block_esp::serialize_targets(&block_esp_targets(profile));
    // `Clicker.cs:1412-1452` clamped both reach setters to `3.0..=6.0`, and each setter pulled the
    // other bound along when the two crossed (`ReachMin` raised `_reachMax`, `ReachMax` lowered
    // `_reachMin`), so the pair could never leave the window the game itself uses. This port has no
    // setter to hang that on: a profile arrives whole, from a file or from the UI, so the clamp is
    // one step here and `reach_max.max(reach_min)` is the same crossing rule. `bridge.cpp` copies
    // the two straight into the reach hook's `minRange` / `maxRange` (`:6577`, `:7178`), where a
    // hand-edited 9 would otherwise set the hit range past anything a server accepts.
    let reach_min = profile.reach_min.clamp(3.0, 6.0);
    let reach_max = profile.reach_max.clamp(3.0, 6.0).max(reach_min);
    let (backtrack_min_range, backtrack_max_range) = profile.backtrack_range();

    ConfigPayload {
        perf_diagnostics: false,
        armed: enabled(EnabledFlag::LeftClick),
        clicking,
        min_cps: profile.min_cps,
        max_cps: profile.max_cps,
        left: profile.left_click_enabled,
        right: enabled(EnabledFlag::RightClick),
        right_min_cps: profile.right_min_cps,
        right_max_cps: profile.right_max_cps,
        right_block: profile.right_click_only_block,
        break_blocks: enabled(EnabledFlag::BreakBlocks),
        jitter: profile.randomization_mode() != ClickRandomizationMode::Basic,
        randomization_mode: profile.randomization_mode().as_i32(),
        click_in_chests: enabled(EnabledFlag::ClickInChests),
        aim_assist: enabled(EnabledFlag::AimAssist),
        aim_assist_fov: profile.aim_assist_fov,
        aim_assist_range: profile.aim_assist_range,
        aim_assist_strength: profile.aim_assist_strength,
        aim_assist_priority: profile.aim_assist_priority,
        aim_assist_area: profile.aim_assist_area,
        aim_assist_ignore_teams: profile.aim_assist_ignore_teams,
        aim_assist_ignore_invisible: profile.aim_assist_ignore_invisible,
        aim_assist_visible_only: profile.aim_assist_visible_only,
        aim_assist_ignore_friends: profile.aim_assist_ignore_friends,
        aim_assist_friends: if profile.aim_assist_ignore_friends {
            profile.friends.join(",")
        } else {
            String::new()
        },
        triggerbot: enabled(EnabledFlag::Triggerbot),
        triggerbot_cooldown_aware: profile.triggerbot_cooldown_aware,
        triggerbot_min_cooldown_scale: profile.triggerbot_min_cooldown_scale(),
        triggerbot_only_crit: profile.triggerbot_only_crit,
        triggerbot_reaction_jitter_ms: profile.triggerbot_reaction_jitter_ms(),
        kill_aura: enabled(EnabledFlag::KillAura),
        kill_aura_cps_mode: profile.kill_aura_settings.cps_mode().to_owned(),
        kill_aura_mode: profile.kill_aura_settings.mode().to_owned(),
        kill_aura_sort: profile.kill_aura_settings.sort().to_owned(),
        kill_aura_auto_block: profile.kill_aura_settings.auto_block().to_owned(),
        kill_aura_attack_tick: profile.kill_aura_settings.attack_tick(),
        kill_aura_auto_block_require_press: profile.kill_aura_settings.auto_block_require_press(),
        kill_aura_auto_block_cps: profile.kill_aura_settings.auto_block_cps(),
        kill_aura_auto_block_range: profile.kill_aura_settings.auto_block_range(),
        kill_aura_swing_range: profile.kill_aura_settings.swing_range(),
        kill_aura_attack_range: profile.kill_aura_settings.attack_range(),
        kill_aura_fov: profile.kill_aura_settings.fov(),
        kill_aura_min_cps: profile.kill_aura_settings.min_cps(),
        kill_aura_max_cps: profile.kill_aura_settings.max_cps(),
        kill_aura_switch_delay: profile.kill_aura_settings.switch_delay(),
        kill_aura_rotations: profile.kill_aura_settings.rotations().to_owned(),
        kill_aura_dead_zone: profile.kill_aura_settings.dead_zone_size(),
        kill_aura_max_turn_speed: profile.kill_aura_settings.max_turn_speed(),
        kill_aura_min_turn_speed: profile.kill_aura_settings.min_turn_speed(),
        kill_aura_acceleration: profile.kill_aura_settings.acceleration(),
        kill_aura_deceleration: profile.kill_aura_settings.deceleration(),
        kill_aura_use_overshoot: profile.kill_aura_settings.use_overshoot(),
        kill_aura_overshoot_strength: profile.kill_aura_settings.overshoot_strength(),
        kill_aura_overshoot_recovery: profile.kill_aura_settings.overshoot_recovery(),
        kill_aura_noise_strength: profile.kill_aura_settings.noise_strength(),
        kill_aura_visualize_aim: profile.kill_aura_settings.visualize_aim(),
        kill_aura_smooth_back: profile.kill_aura_settings.smooth_back(),
        kill_aura_move_fix: profile.kill_aura_settings.move_fix().to_owned(),
        kill_aura_smoothing: profile.kill_aura_settings.smoothing(),
        kill_aura_raven_smoothing: profile.kill_aura_settings.raven_smoothing(),
        kill_aura_raven_predict_ticks: profile.kill_aura_settings.raven_predict_ticks(),
        kill_aura_raven_yaw_random: profile.kill_aura_settings.raven_yaw_random(),
        kill_aura_grok_max_skew: profile.kill_aura_settings.grok_max_skew(),
        kill_aura_angle_step: profile.kill_aura_settings.angle_step(),
        kill_aura_through_walls: profile.kill_aura_settings.through_walls(),
        kill_aura_require_press: profile.kill_aura_settings.require_press(),
        kill_aura_allow_mining: profile.kill_aura_settings.allow_mining(),
        kill_aura_weapons_only: profile.kill_aura_settings.weapons_only(),
        kill_aura_allow_tools: profile.kill_aura_settings.allow_tools(),
        kill_aura_inventory_check: profile.kill_aura_settings.inventory_check(),
        kill_aura_bot_check: profile.kill_aura_settings.bot_check(),
        kill_aura_players: profile.kill_aura_settings.players(),
        kill_aura_bosses: profile.kill_aura_settings.bosses(),
        kill_aura_mobs: profile.kill_aura_settings.mobs(),
        kill_aura_animals: profile.kill_aura_settings.animals(),
        kill_aura_golems: profile.kill_aura_settings.golems(),
        kill_aura_silverfish: profile.kill_aura_settings.silverfish(),
        kill_aura_teams: profile.kill_aura_settings.teams(),
        kill_aura_show_target: profile.kill_aura_settings.show_target().to_owned(),
        kill_aura_debug: profile.kill_aura_settings.debug_log().to_owned(),
        kill_aura_randomize: profile.kill_aura_settings.randomize(),
        kill_aura_randomize_range: profile.kill_aura_settings.randomize_range(),
        kill_aura_y_randomize: profile.kill_aura_settings.y_randomize_strength(),
        kill_aura_lb_horizontal_speed: profile.kill_aura_settings.liquid_bounce_horizontal_speed(),
        kill_aura_lb_vertical_speed: profile.kill_aura_settings.liquid_bounce_vertical_speed(),
        kill_aura_lb_smooth: profile.kill_aura_settings.liquid_bounce_smooth_factor(),
        kill_aura_lb_predict: profile.kill_aura_settings.liquid_bounce_predict(),
        kill_aura_lb_predict_size: profile.kill_aura_settings.liquid_bounce_predict_size(),
        kill_aura_lb_randomize: profile.kill_aura_settings.liquid_bounce_randomize(),
        kill_aura_lb_random_range: profile.kill_aura_settings.liquid_bounce_randomize_range(),
        kill_aura_lb_horizontal_search: profile
            .kill_aura_settings
            .liquid_bounce_horizontal_search(),
        kill_aura_lb_body_min: profile.kill_aura_settings.liquid_bounce_body_point_min(),
        kill_aura_lb_body_max: profile.kill_aura_settings.liquid_bounce_body_point_max(),
        speed_bridge: enabled(EnabledFlag::SpeedBridge),
        speed_bridge_block_only: profile.speed_bridge_block_only,
        speed_bridge_delay_ms: profile.speed_bridge_delay_ms,
        speed_bridge_holding_shift_only: profile.speed_bridge_holding_shift_only,
        speed_bridge_looking_down_only: profile.speed_bridge_looking_down_only,
        gtb_helper: enabled(EnabledFlag::GtbHelper),
        pixel_party_assist: enabled(EnabledFlag::PixelPartyAssist),
        pixel_party_scan_radius: profile.pixel_party_scan_radius,
        pixel_party_auto_look: profile.pixel_party_auto_look_enabled,
        pixel_party_auto_walk: profile.pixel_party_auto_walk_enabled,
        gtb_hint: gtb.hint.clone(),
        gtb_count: gtb.count as i32,
        gtb_preview: gtb.preview.clone(),
        nametags: enabled(EnabledFlag::Nametags),
        nick_hider_enabled,
        nick_hider_alias: nick_hider_alias.clone(),
        show_module_list: profile.show_module_list,
        module_list_style: module_list_style_to_index(Some(&profile.module_list_style)),
        module_list_effects: profile.module_list_effects,
        show_logo: profile.show_logo,
        notifications_enabled: profile.notifications_enabled,
        notifications_level: notifications_level_to_index(Some(&profile.notifications_level)),
        gui_theme: profile.gui_theme.to_owned(),
        closest_player_info: enabled(EnabledFlag::ClosestPlayerInfo),
        fight_status: enabled(EnabledFlag::FightStatus),
        nametag_show_health: profile.nametag_show_health,
        nametag_show_armor: profile.nametag_show_armor,
        nametag_show_held_item: profile.nametag_show_held_item,
        nametag_hide_vanilla: profile.nametag_hide_vanilla,
        nametag_opacity: profile.nametag_opacity,
        reload_mappings_nonce: reload_nonce,
        nametag_range: profile.nametag_range,
        chest_esp: enabled(EnabledFlag::ChestEsp),
        chest_esp_range: profile.chest_esp_range,
        chest_stealer_enabled: enabled(EnabledFlag::ChestStealer),
        chest_stealer_delay_ms: profile.chest_stealer_delay_ms,
        chest_stealer_menu_check: profile.chest_stealer_menu_check(),
        chest_stealer_title_check: profile.chest_stealer_title_check(),
        chest_stealer_custom_items_check: profile.chest_stealer_custom_items_check(),
        chest_stealer_physical_check: profile.chest_stealer_physical_check(),
        refill_enabled: enabled(EnabledFlag::Refill),
        refill_delay_ms: profile.refill_delay_ms,
        block_esp_enabled: enabled(EnabledFlag::BlockEsp),
        block_esp_boxes: profile.block_esp_boxes,
        block_esp_3d: profile.block_esp_3d,
        chest_esp_3d: profile.chest_esp_3d,
        player_esp_3d: profile.player_esp_3d,
        block_esp_tracers: profile.block_esp_tracers,
        block_esp_hud: profile.block_esp_hud,
        block_esp_max_count: profile.block_esp_max_count,
        block_esp_range: profile.block_esp_range,
        block_esp_blocks,
        bed_plates_enabled: enabled(EnabledFlag::BedPlates),
        bed_plates_show_distance: profile.bed_plates_show_distance,
        bed_plates_range: profile.bed_plates_range,
        backtrack_enabled: enabled(EnabledFlag::Backtrack),
        backtrack_delay_ms: profile.backtrack_delay_ms.clamp(10, 500),
        backtrack_min_range,
        backtrack_max_range,
        backtrack_cooldown_ms: profile.backtrack_cooldown_ms.clamp(0, 2000),
        backtrack_retreat_only: profile.backtrack_retreat_only,
        backtrack_release_on_hit: profile.backtrack_release_on_hit,
        backtrack_weapon_only: profile.backtrack_weapon_only,
        backtrack_show_position: profile.backtrack_show_position,
        reach_enabled: enabled(EnabledFlag::Reach),
        reach_min,
        reach_max,
        reach_chance: profile.reach_chance,
        reach_chance_mode: profile.reach_chance_mode,
        reach_only_while_sprinting: profile.reach_only_while_sprinting,
        reach_disable_in_water: profile.reach_disable_in_water,
        reach_vertical_check: profile.reach_vertical_check,
        velocity_enabled: enabled(EnabledFlag::Velocity),
        velocity_horizontal: profile.velocity_horizontal,
        velocity_vertical: profile.velocity_vertical,
        velocity_chance: profile.velocity_chance,
        auto_totem_enabled: enabled(EnabledFlag::AutoTotem),
        auto_totem_mode: profile.auto_totem_mode,
        auto_totem_health: profile.auto_totem_health,
        auto_totem_elytra: profile.auto_totem_elytra,
        auto_totem_delay: profile.auto_totem_delay,
        auto_totem_behavior_mode: profile.auto_totem_behavior_mode,
        auto_totem_prediction: profile.auto_totem_prediction,
        auto_totem_prediction_margin: profile.auto_totem_prediction_margin(),
        auto_totem_offhand_mode: profile.auto_totem_offhand_mode(),
        auto_totem_refill: profile.auto_totem_refill,
        auto_mace_enabled: enabled(EnabledFlag::AutoMace),
        auto_mace_min_fall_distance: profile.auto_mace_min_fall_distance(),
        auto_mace_only_with_mace: profile.auto_mace_only_with_mace,
        auto_mace_cooldown_aware: profile.auto_mace_cooldown_aware,
        auto_mace_min_cooldown_scale: profile.auto_mace_min_cooldown_scale(),
        auto_mace_once_per_fall: profile.auto_mace_once_per_fall,
        auto_rod_enabled: enabled(EnabledFlag::AutoRod),
        auto_rod_slot_mode: profile.auto_rod_slot_mode(),
        auto_rod_verify_forced_slot: profile.auto_rod_verify_forced_slot,
        auto_rod_extension_ticks: profile.auto_rod_extension_ticks(),
        auto_rod_hold_to_extend: profile.auto_rod_hold_to_extend,
        auto_rod_skip_on_entity: profile.auto_rod_skip_on_entity,
        auto_rod_switch_to_weapon: profile.auto_rod_switch_to_weapon,
        auto_rod_adaptive_extension: profile.auto_rod_adaptive_extension,
        auto_rod_release_on_hit_miss: profile.auto_rod_release_on_hit_miss,
        auto_rod_projectile_mode: profile.auto_rod_projectile_mode.clamp(0, 2),
        auto_rod_delay_variation: profile.auto_rod_delay_variation.clamp(0, 3),
        auto_rod_cast_delay_ticks: profile.auto_rod_cast_delay_ticks.clamp(2, 10),
        throwpot_enabled: enabled(EnabledFlag::Throwpot),
        throwpot_mode: profile.throwpot_mode.clamp(0, 2),
        throwpot_max_throws: profile.throwpot_max_throws.clamp(1, 9),
        throwpot_interval_ticks: profile.throwpot_interval_ticks.clamp(4, 10),
        throwpot_require_look_down: profile.throwpot_require_look_down,
        auto_heal_enabled: enabled(EnabledFlag::AutoHeal),
        auto_heal_health: profile.auto_heal_health,
        auto_heal_delay_ms: profile.auto_heal_delay_ms,
        auto_crystal_enabled: enabled(EnabledFlag::AutoCrystal),
        auto_crystal_min_damage: profile.auto_crystal_min_damage,
        auto_crystal_max_self_damage: profile.auto_crystal_max_self_damage,
        auto_crystal_place_range: profile.auto_crystal_place_range,
        auto_crystal_break_range: profile.auto_crystal_break_range,
        auto_crystal_delay_ticks: profile.auto_crystal_delay_ticks,
        auto_crystal_sequential: profile.auto_crystal_sequential,
        auto_crystal_face_place: profile.auto_crystal_face_place,
        auto_crystal_anti_suicide: profile.auto_crystal_anti_suicide,
        auto_crystal_players_only: profile.auto_crystal_players_only,
        auto_crystal_rotate: profile.auto_crystal_rotate,
        auto_crystal_rotation_mode: profile.auto_crystal_rotation_mode.clone(),
        auto_crystal_max_rotation_degrees: profile.auto_crystal_max_rotation_degrees,
        auto_crystal_obsidian_base: profile.auto_crystal_obsidian_base,
        anchor_aura_enabled: enabled(EnabledFlag::AnchorAura),
        anchor_aura_target_range: profile.anchor_aura_target_range,
        anchor_aura_min_damage: profile.anchor_aura_min_damage,
        anchor_aura_max_self_damage: profile.anchor_aura_max_self_damage,
        anchor_aura_place_range: profile.anchor_aura_place_range,
        anchor_aura_break_range: profile.anchor_aura_break_range,
        anchor_aura_delay_ticks: profile.anchor_aura_delay_ticks,
        anchor_aura_rotate: profile.anchor_aura_rotate,
        anchor_aura_rotation_mode: profile.anchor_aura_rotation_mode.clone(),
        anchor_aura_max_rotation_degrees: profile.anchor_aura_max_rotation_degrees,
        anchor_aura_anti_suicide: profile.anchor_aura_anti_suicide,
        auto_tool_enabled: enabled(EnabledFlag::AutoTool),
        auto_tool_swap_weapon: profile.auto_tool_swap_weapon,
        auto_tool_instant_swap: profile.auto_tool_instant_swap,
        auto_tool_swap_to_delay: profile.auto_tool_swap_to_delay,
        auto_tool_swap_back: profile.auto_tool_swap_back,
        auto_tool_swap_back_delay: profile.auto_tool_swap_back_delay,
        auto_tool_require_mouse_down: profile.auto_tool_require_mouse_down,
        auto_tool_only_sneaking: profile.auto_tool_only_sneaking,
        auto_tool_bedwars_mode: profile.auto_tool_bedwars_mode,
        anti_debuff_enabled: enabled(EnabledFlag::AntiDebuff),
        hit_delay_fix_enabled: enabled(EnabledFlag::HitDelayFix),
        fireball_warning: enabled(EnabledFlag::FireballWarning),
        fireball_warning_box: profile.fireball_warning_box,
        fireball_warning_3d: profile.fireball_warning_3d,
        fireball_warning_arrow: profile.fireball_warning_arrow,
        fireball_warning_sound: profile.fireball_warning_sound,
        fast_place: enabled(EnabledFlag::FastPlace),
        block_in: enabled(EnabledFlag::BlockIn),
        block_in_delay_ms: profile.block_in_delay_ms(),
        clutch_enabled: enabled(EnabledFlag::Clutch),
        clutch_min_drop: profile.clutch_min_drop.clamp(2, 8),
        clutch_auto_select: profile.clutch_auto_select,
        clutch_restore_look: profile.clutch_restore_look,
        clutch_damage_only: profile.clutch_damage_only,
        clutch_void_only: profile.clutch_void_only,
        clutch_lethal_fall: profile.clutch_lethal_fall,
        clutch_require_backwards: profile.clutch_require_backwards,
        clutch_aim_speed: profile.clutch_aim_speed.clamp(5, 180),
        clutch_snapback_delay_ticks: profile.clutch_snapback_delay_ticks.clamp(0, 10),
        clutch_snapback_speed: profile.clutch_snapback_speed.clamp(5, 180),
        clutch_sideways_only: profile.clutch_sideways_only,
        clutch_max_blocks: profile.clutch_max_blocks.clamp(1, 5),
        clutch_block_select: profile.clutch_block_select.clamp(0, 2),
        clutch_block_blacklist: profile
            .clutch_block_blacklist
            .trim()
            .chars()
            .take(512)
            .collect(),
        clutch_restore_slot: profile.clutch_restore_slot,
        clutch_slot_return_delay_ticks: profile.clutch_slot_return_delay_ticks.clamp(0, 10),
        no_hurt_cam: enabled(EnabledFlag::NoHurtCam),
        sprint: enabled(EnabledFlag::Sprint),
        tnt_timer: enabled(EnabledFlag::TntTimer),
        hit_particles: enabled(EnabledFlag::HitParticles),
        jump_circles: enabled(EnabledFlag::JumpCircles),
        closest_player_mode: profile.closest_player_mode.clamp(0, 2),
        hit_particle_shape: profile.hit_particle_shape.clamp(0, 2),
        hit_particle_count: profile.hit_particle_count.clamp(4, 32),
        jump_circle_radius: profile.jump_circle_radius.clamp(1, 4),
        trajectory_glow: profile.trajectory_glow.clamp(0, 100),
        closest_player_portrait: profile.closest_player_portrait,
        tnt_timer_pulse: profile.tnt_timer_pulse,
        w_tap: enabled(EnabledFlag::WTap),
        w_tap_mode: profile.wtap_mode.clamp(0, 2),
        w_tap_chance: profile.wtap_chance.clamp(0, 100),
        w_tap_delay_ticks: profile.wtap_delay_ticks.clamp(0, 10),
        w_tap_hold_ticks: profile.wtap_hold_ticks.clamp(1, 10),
        w_tap_cooldown_ticks: profile.wtap_cooldown_ticks.clamp(0, 40),
        w_tap_only_on_ground: profile.wtap_only_on_ground,
        w_tap_players_only: profile.wtap_players_only,
        w_tap_require_weapon: profile.wtap_require_weapon,
        jump_reset: enabled(EnabledFlag::JumpReset),
        jump_reset_chance: profile.jump_reset_chance.clamp(0, 100),
        jump_reset_randomize: profile.jump_reset_randomize,
        jump_reset_delay_ticks: profile.jump_reset_delay_ticks.clamp(0, 10),
        jump_reset_hold_ms: profile.jump_reset_hold_ms.clamp(20, 500),
        jump_reset_cooldown_ticks: profile.jump_reset_cooldown_ticks.clamp(0, 40),
        jump_reset_require_forward: profile.jump_reset_require_forward,
        jump_reset_require_sprinting: profile.jump_reset_require_sprinting,
        jump_reset_require_target: profile.jump_reset_require_target,
        jump_reset_require_weapon: profile.jump_reset_require_weapon,
        jump_reset_require_mouse: profile.jump_reset_require_mouse,
        jump_reset_require_knockback: profile.jump_reset_require_knockback,
        hit_select: enabled(EnabledFlag::HitSelect),
        trajectories: enabled(EnabledFlag::Trajectories),
        murder_mystery: enabled(EnabledFlag::MurderMystery),
        break_progress: enabled(EnabledFlag::BreakProgress),
        radar: enabled(EnabledFlag::Radar),
        player_esp: enabled(EnabledFlag::PlayerEsp),
        pointers: enabled(EnabledFlag::Pointers),
        fullbright: enabled(EnabledFlag::Fullbright),
        no_jump_delay: enabled(EnabledFlag::NoJumpDelay),
        freecam: enabled(EnabledFlag::Freecam),
        freecam_speed: if profile.freecam_speed.is_finite() {
            profile.freecam_speed.clamp(0.2, 5.0)
        } else {
            1.0
        },
        freecam_stay_sneaking: profile.freecam_stay_sneaking,
        freecam_disable_on_damage: profile.freecam_disable_on_damage,
        freecam_allow_interact: profile.freecam_allow_interact,
        freecam_show_body: profile.freecam_show_body,
        base_finder: enabled(EnabledFlag::BaseFinder),
        base_finder_range: profile.base_finder_range.clamp(2, 16),
        base_finder_min_score: profile.base_finder_min_score.clamp(2, 100),
        base_finder_min_spawn_dist: profile.base_finder_min_spawn_dist.clamp(0, 20000),
        base_finder_ignore_natural: profile.base_finder_ignore_natural,
        base_finder_columns: profile.base_finder_columns,
        base_finder_tracers: profile.base_finder_tracers,
        base_finder_hud: profile.base_finder_hud,
        base_finder_notify: profile.base_finder_notify,
        base_finder_save_log: profile.base_finder_save_log,
        base_finder_entities: profile.base_finder_entities,
        base_finder_tunnels: profile.base_finder_tunnels,
        base_finder_persist: profile.base_finder_persist,
        base_finder_section_clues: profile.base_finder_section_clues,
        base_finder_light_scan: profile.base_finder_light_scan,
        base_finder_growth_clues: profile.base_finder_growth_clues,
        base_finder_inspect_card: profile.base_finder_inspect_card,
        base_finder_auto_rtp: profile.base_finder_auto_rtp,
        base_finder_rtp_delay_sec: profile.base_finder_rtp_delay_sec.clamp(10, 120),
        mascots: enabled(EnabledFlag::Mascots),
        mascot_aoko: profile.mascot_aoko,
        mascot_alice: profile.mascot_alice,
        mascot_size: profile.mascot_size.clamp(1, 5),
        keybind_autoclicker: keybind("autoclicker"),
        keybind_right_click: keybind("rightclick"),
        keybind_aim_assist: keybind("aimassist"),
        keybind_triggerbot: keybind("triggerbot"),
        keybind_kill_aura: keybind("killaura"),
        keybind_speed_bridge: keybind("speedbridge"),
        keybind_gtb_helper: keybind("gtbhelper"),
        keybind_nametags: keybind("nametags"),
        keybind_closest_player: keybind("closestplayer"),
        keybind_fight_status: keybind("fightstatus"),
        keybind_chest_esp: keybind("chestesp"),
        keybind_chest_stealer: keybind("cheststealer"),
        keybind_refill: keybind("refill"),
        keybind_block_esp: keybind("blockesp"),
        keybind_bed_plates: keybind("bedplates"),
        keybind_pixel_party_assist: keybind("pixelpartyassist"),
        keybind_auto_rod: keybind("autorod"),
        keybind_auto_mace: keybind("automace"),
        keybind_throwpot: keybind("throwpot"),
        keybind_autoheal: keybind("autoheal"),
        keybind_auto_tool: keybind("autotool"),
        keybind_fireball_warning: keybind("fireballwarning"),
        keybind_fast_place: keybind("fastplace"),
        keybind_block_in: keybind("blockin"),
        keybind_clutch: keybind("clutch"),
        keybind_no_hurt_cam: keybind("nohurtcam"),
        keybind_sprint: keybind("sprint"),
        keybind_tnt_timer: keybind("tnttimer"),
        keybind_hit_particles: keybind("hitparticles"),
        keybind_jump_circles: keybind("jumpcircles"),
        keybind_w_tap: keybind("wtap"),
        keybind_jump_reset: keybind("jumpreset"),
        keybind_hit_select: keybind("hitselect"),
        keybind_trajectories: keybind("trajectories"),
        keybind_murder_mystery: keybind("murdermystery"),
        keybind_break_progress: keybind("breakprogress"),
        keybind_radar: keybind("radar"),
        keybind_player_esp: keybind("playeresp"),
        keybind_pointers: keybind("pointers"),
        keybind_fullbright: keybind("fullbright"),
        keybind_no_jump_delay: keybind("nojumpdelay"),
        keybind_freecam: keybind("freecam"),
        keybind_base_finder: keybind("basefinder"),
        keybind_mascots: keybind("mascots"),
        hud_editor,
    }
}

/// `Profile.BuildBlockEspTargets`: blank ids are dropped, and a profile with no usable target
/// falls back to the curated presets.
fn block_esp_targets(profile: &Profile) -> Vec<BlockEspTarget> {
    let mut targets: Vec<BlockEspTarget> = profile
        .block_esp_targets
        .iter()
        .filter(|data| !data.registry_id.trim().is_empty())
        .map(BlockEspTargetData::to_target)
        .collect();
    if targets.is_empty() {
        targets = block_esp::build_default_targets();
    }
    targets
}

#[cfg(test)]
mod tests {
    use super::*;
    use aoko_protocol::config_payload::CONFIG_KEYS;
    use aoko_protocol::hud::HudLayout;
    use aoko_protocol::module_catalog::{MODULE_WIRE_KEYS, MODULE_WIRE_KEY_EXCEPTIONS};
    use aoko_protocol::profile::{apply_patch, load_profile_from_json};
    use serde_json::Value;

    /// The key with no source at all; see the module docs.
    ///
    /// `hudEditor`, `reloadMappingsNonce`, `clicking` and the three `gtb*` keys are no longer
    /// here: the controller owns every one of them and the fixture turns each on. What is left
    /// is `perfDiagnostics` — no profile field and no switch carries it, which is the one
    /// remaining source-less key this phase did not wire — and `supportsStatePatches`, which is
    /// a protocol constant rather than a field: `to_line` writes `true` unconditionally, so the
    /// guard's "must move" arm can never pass for it and no field should be invented to make it.
    const NO_PROFILE_SOURCE: [&str; 2] = ["supportsStatePatches", "perfDiagnostics"];

    /// The payload with the four runtime keys off, for the tests that only move a setting.
    ///
    /// The same shape the frame has when nothing is clicking and the helper has not answered,
    /// so a test that does not name those keys reads the payload defaults.
    fn payload(
        profile: &Profile,
        modules: &[EnabledFlag],
        hud_editor: bool,
        reload_nonce: i32,
    ) -> ConfigPayload {
        super::payload(
            profile,
            modules,
            hud_editor,
            reload_nonce,
            false,
            &crate::app::GtbFrame::default(),
        )
    }

    /// A profile with every setting moved off the payload's default for that key.
    ///
    /// Rather than list a hundred assignments, this walks the serialised default profile and
    /// moves every scalar in place — booleans to `true`, numbers to `1`, strings to `"guard"` —
    /// so a setting added to `Profile` is covered without touching this test. The overrides are
    /// the values one scalar cannot drive: `moduleListStyle` feeds an index where every unknown
    /// name is `0`, the block list is derived from the targets, and the reach pair is clamped to
    /// `3.0..=6.0` around a default that already sits on the floor, so the blanket `1` would clamp
    /// back onto it and read as "no source".
    fn fixture_profile() -> Profile {
        let mut json =
            serde_json::to_value(Profile::default()).expect("the default profile serialises");
        move_every_scalar(&mut json);

        let object = json
            .as_object_mut()
            .expect("a profile serialises as an object");
        object.insert("friends".to_owned(), serde_json::json!(["Alice"]));
        object.insert("moduleListStyle".to_owned(), Value::from("glass"));
        object.insert("notificationsEnabled".to_owned(), Value::from(false));
        object.insert("notificationsLevel".to_owned(), Value::from("debug"));
        object.insert(
            "blockEspTargets".to_owned(),
            serde_json::json!([{
                "registryId": "minecraft:emerald_block",
                "displayName": "Emerald Block",
                "colorHex": "00FF88",
                "enabled": true,
            }]),
        );

        // The scalar fixture's 1 clamps back to the minimum cast delay of 2.
        object.insert("autoRodCastDelayTicks".to_owned(), Value::from(5));
        object.insert("throwpotMode".to_owned(), Value::from(2));
        object.insert("throwpotIntervalTicks".to_owned(), Value::from(7));

        // These default-on flags must also move away from their defaults.
        object.insert("autoCrystalAntiSuicide".to_owned(), Value::from(false));
        object.insert("autoCrystalPlayersOnly".to_owned(), Value::from(false));
        object.insert("autoCrystalRotate".to_owned(), Value::from(false));
        object.insert("autoCrystalObsidianBase".to_owned(), Value::from(false));
        object.insert(
            "autoCrystalMaxRotationDegrees".to_owned(),
            Value::from(45.0),
        );
        object.insert("autoCrystalRotationMode".to_owned(), Value::from("visible"));
        object.insert("anchorAuraRotate".to_owned(), Value::from(false));
        object.insert("anchorAuraRotationMode".to_owned(), Value::from("visible"));
        object.insert("anchorAuraMaxRotationDegrees".to_owned(), Value::from(45.0));
        object.insert("anchorAuraAntiSuicide".to_owned(), Value::from(false));
        // Inside the reach clamp's window, so the pair still moves off the default `3.0`.
        object.insert("reachMin".to_owned(), Value::from(4.0));
        object.insert("reachMax".to_owned(), Value::from(5.0));
        object.insert("freecamSpeed".to_owned(), Value::from(2.5));
        object.insert("freecamStaySneaking".to_owned(), Value::from(false));
        object.insert("freecamDisableOnDamage".to_owned(), Value::from(false));
        object.insert("freecamShowBody".to_owned(), Value::from(false));
        object.insert("baseFinderRange".to_owned(), Value::from(12));
        object.insert("baseFinderMinScore".to_owned(), Value::from(14));
        object.insert("baseFinderMinSpawnDist".to_owned(), Value::from(1000));
        object.insert("baseFinderIgnoreNatural".to_owned(), Value::from(false));
        object.insert("baseFinderColumns".to_owned(), Value::from(false));
        object.insert("baseFinderTracers".to_owned(), Value::from(false));
        object.insert("baseFinderHud".to_owned(), Value::from(false));
        object.insert("baseFinderNotify".to_owned(), Value::from(false));
        object.insert("baseFinderSaveLog".to_owned(), Value::from(true));
        object.insert("baseFinderEntities".to_owned(), Value::from(false));
        object.insert("baseFinderTunnels".to_owned(), Value::from(true));
        object.insert("baseFinderPersist".to_owned(), Value::from(false));
        object.insert("baseFinderSectionClues".to_owned(), Value::from(false));
        object.insert("baseFinderLightScan".to_owned(), Value::from(false));
        object.insert("baseFinderGrowthClues".to_owned(), Value::from(true));
        object.insert("baseFinderInspectCard".to_owned(), Value::from(false));
        object.insert("baseFinderAutoRtp".to_owned(), Value::from(true));
        object.insert("baseFinderRtpDelaySec".to_owned(), Value::from(45));
        object.insert("mascotAoko".to_owned(), Value::from(false));
        object.insert("mascotAlice".to_owned(), Value::from(false));
        object.insert("mascotSize".to_owned(), Value::from(4));
        object.insert("closestPlayerPortrait".to_owned(), Value::from(false));
        object.insert("tntTimerPulse".to_owned(), Value::from(false));
        object.insert("wTapPlayersOnly".to_owned(), Value::from(false));
        object.insert("clutchMaxBlocks".to_owned(), Value::from(3));
        object.insert("clutchRestoreSlot".to_owned(), Value::from(false));

        load_profile_from_json(&json.to_string()).expect("the fixture profile loads")
    }

    fn move_every_scalar(node: &mut Value) {
        match node {
            Value::Bool(flag) => *flag = true,
            Value::Number(_) => *node = Value::from(1),
            Value::String(text) => *text = "guard".to_owned(),
            Value::Array(items) => items.iter_mut().for_each(move_every_scalar),
            Value::Object(map) => map.values_mut().for_each(move_every_scalar),
            Value::Null => {}
        }
    }

    /// Every switch that feeds a frame key, as the controller holds them with every module
    /// on. The exceptions in [`MODULE_WIRE_KEY_EXCEPTIONS`] are not here: neither feeds a key
    /// of its own.
    fn fixture_modules() -> Vec<EnabledFlag> {
        MODULE_WIRE_KEYS.iter().map(|(flag, _)| *flag).collect()
    }

    fn keys(line: &str) -> serde_json::Map<String, Value> {
        serde_json::from_str::<Value>(line)
            .expect("the frame is JSON")
            .as_object()
            .expect("the frame is an object")
            .clone()
    }

    #[test]
    fn old_mascot_profiles_keep_character_and_size_settings() {
        for style in [0, 2] {
            let profile = load_profile_from_json(
                &serde_json::json!({
                    "schemaVersion": 3,
                    "mascotStyle": style,
                    "mascotAoko": false,
                    "mascotAlice": true,
                    "mascotSize": 4
                })
                .to_string(),
            )
            .expect("legacy mascot profile loads");
            let frame = payload(&profile, &[EnabledFlag::Mascots], false, 0);
            let wire = keys(&frame.to_line(&HudLayout::new()));
            assert!(!wire.contains_key("mascotStyle"));
            assert_eq!(wire["mascotAoko"], false);
            assert_eq!(wire["mascotAlice"], true);
            assert_eq!(wire["mascotSize"], 4);
        }
    }

    /// The completeness guard: every emitted key either moves when its source moves — the
    /// fixture profile, the fixture switch set, the controller's HUD editor mode, or its
    /// mapping-reload nonce — or is on the no-source list and stays put.
    ///
    /// A key added to `ConfigPayload` and left at its default fails the first arm. A key wired
    /// to a profile field that the fixture does not move fails it too. A key that gains a
    /// source without leaving the no-source list fails the second.
    /// A GTB answer no default can produce, so the three keys' "must move" arm is real.
    fn fixture_gtb() -> crate::app::GtbFrame {
        crate::app::GtbFrame {
            hint: "c_t".to_owned(),
            count: 3,
            preview: "cat, cot, cut".to_owned(),
        }
    }

    #[test]
    fn every_payload_key_has_a_live_source() {
        let wired = keys(
            &super::payload(
                &fixture_profile(),
                &fixture_modules(),
                true,
                7,
                true,
                &fixture_gtb(),
            )
            .to_line(&HudLayout::new()),
        );
        let defaults = keys(&ConfigPayload::default().to_line(&HudLayout::new()));

        for key in CONFIG_KEYS {
            assert!(
                wired.contains_key(*key),
                "{key} is a config key but the fixture frame does not carry it"
            );
            let moved = wired.get(*key) != defaults.get(*key);
            if NO_PROFILE_SOURCE.contains(key) {
                assert!(
                    !moved,
                    "{key} has no profile source, so it must keep the payload default"
                );
            } else {
                assert!(
                    moved,
                    "{key} did not move off its default: nothing in the mapping feeds it"
                );
            }
        }

        for key in NO_PROFILE_SOURCE {
            assert!(
                CONFIG_KEYS.contains(&key),
                "{key} is on the no-source list but is not a config key"
            );
        }
    }

    /// The block list is a derived string, so it gets a behavioural test of its own: an enabled
    /// target reaches the frame in the wire spelling, a disabled one does not reach it at all,
    /// and a repeated id appears once.
    ///
    /// The spelling is the normalised path token, not the registry id: `serialize_targets` runs
    /// `block_esp::normalize_id`, which drops the namespace, exactly as the managed
    /// `BlockEspConfig.Serialize` did — its own test pins `diamond_ore=00E5FF` from a
    /// `minecraft:diamond_ore` target (`Aoko.Tests/BlockEspTests.cs`). So the entry is
    /// `emerald_block=00FF88`, and asserting the whole entry is the stronger claim: it pins the
    /// id, the `=` separator the bridge's naive parser needs, and the uppercase colour.
    #[test]
    fn the_block_list_follows_the_profiles_enabled_targets() {
        let target = |id: &str, enabled: bool| BlockEspTargetData {
            registry_id: id.to_owned(),
            display_name: "Any".to_owned(),
            color_hex: "00FF88".to_owned(),
            enabled,
            ..BlockEspTargetData::default()
        };

        let mut profile = Profile::default();
        profile.block_esp_targets = vec![target("minecraft:emerald_block", true)];
        let enabled = payload(&profile, &[], false, 0).block_esp_blocks;
        assert_eq!(
            enabled, "emerald_block=00FF88",
            "an enabled target has to reach the frame in the normalised wire spelling"
        );

        profile.block_esp_targets = vec![target("minecraft:emerald_block", false)];
        let disabled = payload(&profile, &[], false, 0).block_esp_blocks;
        assert_eq!(
            disabled, "",
            "a disabled target must not reach the frame at all"
        );

        profile.block_esp_targets = vec![
            target("minecraft:emerald_block", true),
            target("minecraft:emerald_block", true),
        ];
        let repeated = payload(&profile, &[], false, 0).block_esp_blocks;
        assert_eq!(
            repeated, "emerald_block=00FF88",
            "a repeated id is serialised once"
        );
    }

    #[test]
    fn backtrack_range_is_finite_and_ordered_on_the_wire() {
        let mut profile = Profile::default();
        profile.backtrack_min_range = f32::NAN;
        profile.backtrack_max_range = f32::INFINITY;
        let frame = payload(&profile, &[], false, 0);
        assert_eq!(
            (frame.backtrack_min_range, frame.backtrack_max_range),
            (2.0, 4.5)
        );
        profile.backtrack_min_range = 5.0;
        let frame = payload(&profile, &[], false, 0);
        assert_eq!(
            (frame.backtrack_min_range, frame.backtrack_max_range),
            (5.0, 5.0)
        );
    }

    /// Reach is clamped to vanilla's window, the way `Clicker.cs:1412-1452` clamped its setters.
    ///
    /// The managed property clamped on assignment and pulled the other bound along when the two
    /// crossed; this port has no setter, so it clamps on the way out and `max` is the crossing
    /// rule. The pair is what `bridge.cpp` copies into the reach hook's `minRange` / `maxRange`,
    /// so a hand-edited profile or an older UI build must not be able to raise the hit range past
    /// the six blocks the game itself uses.
    #[test]
    fn reach_is_clamped_to_the_managed_window() {
        let frame = |min: f32, max: f32| {
            let mut profile = Profile::default();
            profile.reach_min = min;
            profile.reach_max = max;
            payload(&profile, &[], false, 0)
        };

        let outside = frame(1.0, 9.0);
        assert_eq!(
            (outside.reach_min, outside.reach_max),
            (3.0, 6.0),
            "both bounds clamp into 3.0..=6.0"
        );

        let crossed = frame(5.5, 3.0);
        assert_eq!(
            (crossed.reach_min, crossed.reach_max),
            (5.5, 5.5),
            "a max under the min follows it up, which is what ReachMin's setter did"
        );

        let inside = frame(3.4, 4.1);
        assert_eq!(
            (inside.reach_min, inside.reach_max),
            (3.4, 4.1),
            "a pair already inside the window passes through untouched"
        );
    }

    /// The switch-to-key table is only worth having if the frame obeys it: one switch at a
    /// time, the frame must move exactly the key the table names.
    ///
    /// This is the guard the profile guard cannot be. A module boolean left reading the
    /// profile would still move under `every_payload_key_has_a_live_source`, because the
    /// fixture profile moves every field — the frame would just keep ignoring the switch. Here
    /// the profile is fixed and only the switch set changes, so a key that does not follow its
    /// switch fails, and a key wired to the wrong switch fails twice: it does not move for its
    /// own switch, and it moves for someone else's.
    #[test]
    fn one_switch_moves_exactly_its_own_key() {
        // The nick hider's key needs an alias to be allowed on; that half is the profile's,
        // and it must not decide whether the switch reaches the wire.
        let mut profile = Profile::default();
        profile.nick_hider_alias = "Player".to_owned();
        let off = keys(&payload(&profile, &[], false, 0).to_line(&HudLayout::new()));

        for (flag, key) in MODULE_WIRE_KEYS {
            let on = keys(&payload(&profile, &[flag], false, 0).to_line(&HudLayout::new()));
            let moved: Vec<&str> = CONFIG_KEYS
                .iter()
                .copied()
                .filter(|candidate| on.get(*candidate) != off.get(*candidate))
                .collect();
            assert_eq!(
                moved,
                vec![key],
                "{flag:?} must move exactly {key} and nothing else"
            );
        }

        // The exceptions have no key at all, so their switches must leave the frame alone.
        for flag in MODULE_WIRE_KEY_EXCEPTIONS {
            let on = keys(&payload(&profile, &[flag], false, 0).to_line(&HudLayout::new()));
            assert_eq!(
                on, off,
                "{flag:?} feeds no key, so it cannot move the frame"
            );
        }
    }

    /// The seeding table, guarded from both ends: it covers exactly the switches the frame
    /// reads, every key it names is a boolean on the profile, and setting one key seeds
    /// exactly its own switch. A renamed profile field, a key paired with the wrong flag, or a
    /// switch with no saved field fails here rather than at connect, where the frame would
    /// quietly report the module off for a user who switched it on.
    #[test]
    fn every_switch_is_seeded_from_its_own_profile_field() {
        for (flag, _) in MODULE_WIRE_KEYS {
            assert!(
                SWITCH_PROFILE_KEYS
                    .iter()
                    .any(|(seeded, _)| *seeded == flag),
                "{flag:?} feeds a frame key but nothing seeds it from the profile"
            );
        }
        for (index, (flag, key)) in SWITCH_PROFILE_KEYS.iter().enumerate() {
            assert!(
                MODULE_WIRE_KEYS.iter().any(|(mapped, _)| mapped == flag),
                "{flag:?} is seeded but feeds no frame key"
            );
            assert!(
                !SWITCH_PROFILE_KEYS[..index]
                    .iter()
                    .any(|(_, other)| other == key),
                "{key} is read twice"
            );
        }

        let base: Value =
            serde_json::to_value(Profile::default()).expect("the default profile serialises");
        for (flag, key) in SWITCH_PROFILE_KEYS {
            let mut json = base.clone();
            match json.get_mut(key) {
                Some(slot) if slot.is_boolean() => *slot = Value::Bool(true),
                _ => panic!("{key} is not a boolean field on the profile"),
            }
            let profile =
                load_profile_from_json(&json.to_string()).expect("the seeded profile loads");
            assert_eq!(
                profile_switches(&profile),
                vec![flag],
                "{key} has to seed exactly {flag:?}"
            );
        }
    }

    /// The write half: every arm of [`set_switch`] has to land on the field
    /// [`profile_switches`] reads back, or a save silently drops a module.
    #[test]
    fn every_switch_writes_the_field_it_reads() {
        for (flag, _) in SWITCH_PROFILE_KEYS {
            let mut profile = Profile::default();
            set_switch(&mut profile, flag, true);
            assert_eq!(
                profile_switches(&profile),
                vec![flag],
                "{flag:?} must write the field it is saved to"
            );
            set_switch(&mut profile, flag, false);
            assert!(
                profile_switches(&profile).is_empty(),
                "{flag:?} must clear the same field"
            );
        }
    }

    /// The dev-only sweep, driven from the catalogue rather than a hard-coded module name: with
    /// Dev Mode off it drops exactly the `DevOnly` switches, in place, and reports the drop once.
    #[test]
    fn the_dev_only_sweep_drops_exactly_the_dev_only_switches() {
        let every: Vec<EnabledFlag> = SWITCH_PROFILE_KEYS.iter().map(|(flag, _)| *flag).collect();
        let dev_only: Vec<EnabledFlag> = every
            .iter()
            .copied()
            .filter(|flag| {
                module_catalog::ALL
                    .iter()
                    .any(|entry| entry.dev_only && entry.enabled_flag == *flag)
            })
            .collect();
        assert!(
            !dev_only.is_empty(),
            "the catalog has to carry a dev-only module for this to mean anything"
        );

        let mut modules = every.clone();
        assert!(
            !disable_dev_only_modules(&mut modules, true),
            "Dev Mode on leaves every switch alone"
        );
        assert_eq!(modules, every);

        assert!(disable_dev_only_modules(&mut modules, false));
        let surviving: Vec<EnabledFlag> = every
            .into_iter()
            .filter(|flag| !dev_only.contains(flag))
            .collect();
        assert_eq!(
            modules, surviving,
            "the surviving switches keep their order"
        );
        assert!(
            !disable_dev_only_modules(&mut modules, false),
            "a second sweep finds nothing to drop"
        );
    }

    #[test]
    fn kill_aura_payload_follows_flat_controls_after_a_patch() {
        let current = load_profile_from_json(
            r#"{"killAuraSettings":{"autoBlock":"morden","moveFix":"strict","smoothing":7}}"#,
        )
        .expect("fixture loads");
        let applied = apply_patch(
            &current,
            &serde_json::json!({
                "killAuraRange": 3.0,
                "killAuraMinCps": 8.0,
                "killAuraMaxCps": 12.0,
                "killAuraFov": 120,
                "killAuraRotMode": "silent",
                "killAuraRequirePress": true,
                "killAuraWeaponsOnly": true,
                "killAuraTargetMode": "single",
                "killAuraClickMode": "normal"
            }),
        );
        let profile = applied.profile.expect("patch applies");
        let frame = payload(&profile, &[EnabledFlag::KillAura], false, 0);

        assert!(frame.kill_aura, "the switch still owns the module key");
        assert_eq!(frame.kill_aura_attack_range, 3.0);
        assert_eq!(frame.kill_aura_fov, 120);
        assert_eq!(frame.kill_aura_min_cps, 8);
        assert_eq!(frame.kill_aura_max_cps, 12);
        assert_eq!(frame.kill_aura_rotations, "silent");
        assert!(frame.kill_aura_require_press);
        assert!(frame.kill_aura_weapons_only);
        assert_eq!(frame.kill_aura_mode, "single");
        assert_eq!(frame.kill_aura_cps_mode, "normal");

        assert_eq!(frame.kill_aura_auto_block, "morden");
        assert_eq!(frame.kill_aura_move_fix, "strict");
        assert_eq!(frame.kill_aura_smoothing, 7);
    }

    #[test]
    fn kill_aura_payload_follows_flat_controls_in_a_loaded_stale_profile() {
        let profile = load_profile_from_json(
            &serde_json::json!({
                "schemaVersion": 3,
                "killAuraRange": 3.0,
                "killAuraMinCps": 8.0,
                "killAuraMaxCps": 12.0,
                "killAuraFov": 120,
                "killAuraRotMode": "silent",
                "killAuraRequirePress": true,
                "killAuraWeaponsOnly": true,
                "killAuraTargetMode": "single",
                "killAuraClickMode": "normal",
                "killAuraSettings": {
                    "attackRange": 4.6,
                    "minCps": 8,
                    "maxCps": 13,
                    "fov": 90,
                    "rotations": "legit",
                    "requirePress": false,
                    "weaponsOnly": false,
                    "mode": "switch",
                    "cpsMode": "record",
                    "autoBlock": "morden",
                    "moveFix": "strict",
                    "smoothing": 7
                }
            })
            .to_string(),
        )
        .expect("stale profile loads");
        let frame = payload(&profile, &[EnabledFlag::KillAura], false, 0);

        assert_eq!(frame.kill_aura_attack_range, 3.0);
        assert_eq!(frame.kill_aura_fov, 120);
        assert_eq!(frame.kill_aura_min_cps, 8);
        assert_eq!(frame.kill_aura_max_cps, 12);
        assert_eq!(frame.kill_aura_rotations, "silent");
        assert!(frame.kill_aura_require_press);
        assert!(frame.kill_aura_weapons_only);
        assert_eq!(frame.kill_aura_mode, "single");
        assert_eq!(frame.kill_aura_cps_mode, "normal");

        assert_eq!(frame.kill_aura_auto_block, "morden");
        assert_eq!(frame.kill_aura_move_fix, "strict");
        assert_eq!(frame.kill_aura_smoothing, 7);
    }
}
