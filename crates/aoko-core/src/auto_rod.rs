//! AutoRod: settings, the `moduleAction` frames, and the acknowledgement tracker.
//!
//! **There is no AutoRod loop in the managed host, and none is invented here.**
//! The feature is a bridge-side state machine: the managed side only forwards a
//! press/release frame when the action key is used (`InputHooks.cs:120-131` calls
//! `GameStateClient.SendAutoRodActionAsync` / `SendAutoRodReleaseAsync`), and the
//! native side does the rod switching. What is portable is therefore exactly three
//! things, and all three are here:
//!
//! 1. [`AutoRodSettings`] — the clamps and defaults of `Clicker.cs:1692-1748`.
//! 2. [`action_message`] / [`release_message`] — the wire frames, byte-for-byte
//!    contract from `GameStateClient.cs:953-975`, including the newline terminator
//!    that makes them line-delimited.
//! 3. [`ActionTracker`] — the pending-request bookkeeping from
//!    `GameStateClient.cs:111-139`.
//!
//! The press latch and the six runtime gates are
//! [`crate::clicker::latch::PressLatch`] and
//! [`crate::clicker::guards::should_consume_auto_rod_action`].

use aoko_protocol::profile::Profile;

use crate::clicker::guards::should_consume_auto_rod_action;

/// `AutoRodSlotMode` clamp (`Clicker.cs:1697`).
pub const SLOT_MODE_RANGE: (i32, i32) = (0, 9);
/// `AutoRodExtensionTicks` clamp (`Clicker.cs:1732`).
pub const EXTENSION_TICKS_RANGE: (i32, i32) = (1, 40);

/// The rod settings the bridge receives.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct AutoRodSettings {
    /// `AutoRodEnabled`, **the saved copy**.
    ///
    /// Not the gate. The card's toggle writes the controller's switch set
    /// ([`crate::runtime::Runtime::set_module_enabled`]) and leaves this field at whatever was
    /// last saved, so a press gated on it is inert for the session. The action key reads
    /// `Runtime::module_enabled("autorod")` instead; this field is the profile's own record of
    /// the switch and travels with the settings a save writes.
    pub enabled: bool,
    /// `AutoRodSlotMode`, `0..=9`. `0` means automatic hotbar selection.
    pub slot_mode: i32,
    /// `AutoRodVerifyForcedSlot`.
    pub verify_forced_slot: bool,
    /// `AutoRodExtensionTicks`, `1..=40`.
    pub extension_ticks: i32,
    /// `AutoRodHoldToExtend`.
    pub hold_to_extend: bool,
}

impl Default for AutoRodSettings {
    fn default() -> Self {
        // `Clicker.cs:1679-1748` and `Profile.cs` defaults.
        Self {
            enabled: false,
            slot_mode: 0,
            verify_forced_slot: true,
            extension_ticks: 4,
            hold_to_extend: false,
        }
    }
}

impl AutoRodSettings {
    /// Applies the property clamps.
    #[must_use]
    pub fn clamped(mut self) -> Self {
        self.slot_mode = self.slot_mode.clamp(SLOT_MODE_RANGE.0, SLOT_MODE_RANGE.1);
        self.extension_ticks = self
            .extension_ticks
            .clamp(EXTENSION_TICKS_RANGE.0, EXTENSION_TICKS_RANGE.1);
        self
    }

    /// `AutoRodUsesForcedSlot` (`Clicker.cs:1706`).
    #[must_use]
    pub const fn uses_forced_slot(self) -> bool {
        self.slot_mode > 0
    }

    /// `AutoRodUsesFixedExtension` (`Clicker.cs:1749`).
    #[must_use]
    pub const fn uses_fixed_extension(self) -> bool {
        !self.hold_to_extend
    }

    /// Reads the settings out of a profile.
    #[must_use]
    pub fn from_profile(profile: &Profile) -> Self {
        Self {
            enabled: profile.auto_rod_enabled,
            slot_mode: profile.auto_rod_slot_mode(),
            verify_forced_slot: profile.auto_rod_verify_forced_slot,
            extension_ticks: profile.auto_rod_extension_ticks(),
            hold_to_extend: profile.auto_rod_hold_to_extend,
        }
        .clamped()
    }
}

/// `BuildAutoRodActionMessage` (`GameStateClient.cs:953-967`).
///
/// The trailing newline is part of the contract: the bridge reads line-delimited
/// JSON, and `AutoRodManagedTests.ActionMessage_IsNewlineDelimitedAndHasExactContract`
/// asserts it on the managed side.
#[must_use]
pub fn action_message(settings: AutoRodSettings, request_id: u32) -> String {
    let settings = settings.clamped();
    format!(
        "{{\"type\":\"moduleAction\",\"action\":\"autoRod\",\"phase\":\"press\",\
\"enabled\":true,\"requestId\":{request_id},\"slotMode\":{},\"verifyForcedSlot\":{},\
\"extensionTicks\":{},\"holdToExtend\":{}}}\n",
        settings.slot_mode,
        settings.verify_forced_slot,
        settings.extension_ticks,
        settings.hold_to_extend,
    )
}

/// `BuildAutoRodReleaseMessage` (`GameStateClient.cs:969-975`).
///
/// Deliberately carries no `enabled` field: a release must be sent even after the
/// module was switched off, or the rod stays held.
#[must_use]
pub fn release_message() -> String {
    String::from("{\"type\":\"moduleAction\",\"action\":\"autoRod\",\"phase\":\"release\"}\n")
}

/// The six gates the action has to pass (`InputHooks.cs:161-164`).
///
/// Named so a caller does not have to remember the positional order of
/// [`should_consume_auto_rod_action`], which is easy to transpose.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct ActionGates {
    /// `AutoRodEnabled`, read off the live switch that toggling the module writes.
    pub enabled: bool,
    /// Transport connected.
    pub connected: bool,
    /// Bridge advertises `autorod`.
    pub supports_module: bool,
    /// `GameState.InWorld`.
    pub in_world: bool,
    /// Any GUI screen is open.
    pub screen_open: bool,
    /// Game window is foreground.
    pub foreground: bool,
}

impl ActionGates {
    /// Whether the module owns this press.
    #[must_use]
    pub fn allows(self) -> bool {
        should_consume_auto_rod_action(
            self.enabled,
            self.supports_module,
            self.connected,
            self.foreground,
            self.in_world,
            self.screen_open,
        )
    }
}

/// What to do on one frame of the action key.
///
/// A press carries no `requestId` because this type does not own one: the ids come from the
/// single `moduleAction` counter the bind layer keeps for both AutoRod and Throwpot
/// ([`crate::runtime::actions`]). A second counter here is exactly what let an AutoRod press and
/// a Throwpot press hand out the same number (`WIRE_CONTRACT.md:266-271`).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ActionStep {
    /// Send the press frame and remember it as pending.
    Press,
    /// The key is still held and the press is already out: nothing to send.
    Hold,
    /// Send the release frame.
    Release,
    /// The key is up and nothing is held: nothing to send.
    Idle,
}

/// Coordinates the action latch and the runtime gates.
///
/// The request id is not here: `Interlocked.Increment(ref _nextActionRequestId)`
/// (`GameStateClient.cs:111-139`) is one counter for every `moduleAction` the host sends, so it
/// belongs to the bind layer that sends both of them, not to one of the two actions.
#[derive(Debug, Default)]
pub struct AutoRodAction {
    latch: crate::clicker::latch::PressLatch,
}

impl AutoRodAction {
    /// A released action with no request in flight.
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    /// One frame with the key `down`.
    ///
    /// Mirrors `InputHooks.HandleAutoRodKey` (`InputHooks.cs:120-135`): the physical
    /// key is latched first, the gate is evaluated only on the first frame of the
    /// press, and the release is emitted whenever the press was owned.
    pub fn on_key(&mut self, down: bool, gates: &ActionGates) -> ActionStep {
        if down {
            let begin = self.latch.begin(gates.allows());
            if begin.trigger {
                return ActionStep::Press;
            }
            if begin.consume {
                return ActionStep::Hold;
            }
            return ActionStep::Idle;
        }

        if self.latch.end() {
            ActionStep::Release
        } else {
            ActionStep::Idle
        }
    }

    /// Whether a press is currently latched.
    #[must_use]
    pub fn is_down(&self) -> bool {
        self.latch.is_down()
    }
}

/// The pending-`moduleAction` id bookkeeping, ported from `TrackActionAcknowledgement`
/// (`GameStateClient.cs:111-139`); with the acknowledgement observer gone it only
/// remembers the id of the last sent action.
#[derive(Debug, Default)]
pub struct ActionTracker {
    pending_id: u32,
}

impl ActionTracker {
    /// Nothing in flight.
    #[must_use]
    pub fn new() -> Self {
        Self::default()
    }

    /// Records a successfully sent action.
    pub fn note_sent(&mut self, request_id: u32) {
        if request_id == 0 {
            return;
        }
        self.pending_id = request_id;
    }

    /// Request id still waiting for an answer, `0` when idle.
    #[must_use]
    pub fn pending(&self) -> u32 {
        self.pending_id
    }

    /// Forgets the pending action, e.g. on the panic path (`GameStateClient.cs:451`).
    pub fn clear(&mut self) {
        self.pending_id = 0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn open_gates() -> ActionGates {
        ActionGates {
            enabled: true,
            connected: true,
            supports_module: true,
            in_world: true,
            screen_open: false,
            foreground: true,
        }
    }

    /// `AutoRodManagedTests.ModelAndProfile_DefaultsClampAndAllowVerificationOverride`.
    #[test]
    fn defaults_and_clamps_match_the_managed_properties() {
        let defaults = AutoRodSettings::default();
        assert!(!defaults.enabled);
        assert!(defaults.verify_forced_slot);
        assert_eq!(defaults.extension_ticks, 4);
        assert!(!defaults.hold_to_extend);
        assert_eq!(defaults.slot_mode, 0);
        assert!(!defaults.uses_forced_slot());
        assert!(defaults.uses_fixed_extension());

        let clamped = AutoRodSettings {
            enabled: true,
            slot_mode: 12,
            verify_forced_slot: false,
            extension_ticks: 99,
            hold_to_extend: true,
        }
        .clamped();
        assert_eq!(clamped.slot_mode, 9);
        assert_eq!(clamped.extension_ticks, 40);
        assert!(clamped.uses_forced_slot());
        assert!(!clamped.uses_fixed_extension());

        // The low ends clamp too: extension ticks have a floor of one.
        let low = AutoRodSettings {
            slot_mode: -3,
            extension_ticks: 0,
            ..AutoRodSettings::default()
        }
        .clamped();
        assert_eq!(low.slot_mode, 0);
        assert_eq!(low.extension_ticks, 1);
    }

    /// `AutoRodManagedTests.Profile_RoundTripPreservesAutoRodSettingsAndActionBind`.
    #[test]
    fn a_profile_round_trips_the_rod_settings() {
        let mut profile = Profile::default();
        profile.auto_rod_enabled = true;
        profile.set_auto_rod_slot_mode(7);
        profile.auto_rod_verify_forced_slot = false;
        profile.set_auto_rod_extension_ticks(12);
        profile.auto_rod_hold_to_extend = true;
        profile.auto_rod_action_key = 0x05;

        let json = serde_json::to_string(&profile).expect("profile serializes");
        let restored: Profile = serde_json::from_str(&json).expect("profile parses");

        assert!(restored.auto_rod_enabled);
        assert_eq!(restored.auto_rod_slot_mode(), 7);
        assert!(!restored.auto_rod_verify_forced_slot);
        assert_eq!(restored.auto_rod_extension_ticks(), 12);
        assert!(restored.auto_rod_hold_to_extend);
        assert_eq!(restored.auto_rod_action_key, 0x05);
    }

    /// `AutoRodManagedTests.ActionMessage_IsNewlineDelimitedAndHasExactContract`.
    #[test]
    fn the_action_frame_matches_the_wire_contract() {
        let message = action_message(
            AutoRodSettings {
                enabled: true,
                slot_mode: 12,
                verify_forced_slot: true,
                extension_ticks: 99,
                hold_to_extend: true,
            },
            42,
        );

        assert!(message.ends_with('\n'), "frames must be line-delimited");
        let value: serde_json::Value = serde_json::from_str(&message).expect("valid json");
        assert_eq!(value["type"], "moduleAction");
        assert_eq!(value["action"], "autoRod");
        assert_eq!(value["phase"], "press");
        assert_eq!(value["enabled"], true);
        assert_eq!(value["requestId"], 42);
        // Clamped on the way out, exactly like `Math.Clamp(slotMode, 0, 9)`.
        assert_eq!(value["slotMode"], 9);
        assert_eq!(value["verifyForcedSlot"], true);
        assert_eq!(value["extensionTicks"], 40);
        assert_eq!(value["holdToExtend"], true);

        let release = release_message();
        assert!(release.ends_with('\n'));
        let value: serde_json::Value = serde_json::from_str(&release).expect("valid json");
        assert_eq!(value["type"], "moduleAction");
        assert_eq!(value["action"], "autoRod");
        assert_eq!(value["phase"], "release");
        assert!(value.get("enabled").is_none(), "release carries no enabled");
    }

    /// `AutoRodManagedTests.ActionLatch_TriggersOnceUntilReleaseAndKeepsConsumptionPaired`,
    /// end to end through the gate.
    ///
    /// The step says *whether* to send, never *what number*: the one `moduleAction` request id
    /// sequence lives in the bind layer (`crate::runtime::actions`), which is what keeps AutoRod
    /// and Throwpot from colliding.
    #[test]
    fn the_action_triggers_once_per_press_and_releases_when_owned() {
        let mut action = AutoRodAction::new();
        let gates = open_gates();

        assert_eq!(action.on_key(true, &gates), ActionStep::Press);
        assert!(action.is_down());

        // Key repeat frames do not press again.
        assert_eq!(action.on_key(true, &gates), ActionStep::Hold);
        assert_eq!(action.on_key(true, &gates), ActionStep::Hold);

        assert_eq!(action.on_key(false, &gates), ActionStep::Release);
        assert!(!action.is_down());
        // A second release frame has nothing to send.
        assert_eq!(action.on_key(false, &gates), ActionStep::Idle);

        // The next press is a fresh one.
        assert_eq!(action.on_key(true, &gates), ActionStep::Press);
    }

    /// A press that starts while the gate is closed is passed through and never
    /// becomes a trigger (`InputHooks.cs:206-222`).
    #[test]
    fn a_blocked_press_is_passed_through_without_a_release() {
        let mut action = AutoRodAction::new();
        let closed = ActionGates {
            screen_open: true,
            ..open_gates()
        };

        assert_eq!(action.on_key(true, &closed), ActionStep::Idle);
        // Still down, still not owned.
        assert_eq!(action.on_key(true, &closed), ActionStep::Idle);
        assert_eq!(action.on_key(false, &closed), ActionStep::Idle);

        // Opening the gate mid-press must not turn it into a trigger.
        let gates = open_gates();
        assert_eq!(action.on_key(true, &closed), ActionStep::Idle);
        assert_eq!(action.on_key(true, &gates), ActionStep::Idle);
        assert_eq!(action.on_key(false, &gates), ActionStep::Idle);
    }

    /// `TrackActionAcknowledgement` (`GameStateClient.cs:111-139`): a sent action stays
    /// pending until the host clears it on the panic path.
    #[test]
    fn a_sent_action_is_pending_until_a_reconnect_clears_it() {
        let mut tracker = ActionTracker::new();
        assert_eq!(tracker.pending(), 0);

        tracker.note_sent(7);
        assert_eq!(tracker.pending(), 7);

        tracker.clear();
        assert_eq!(tracker.pending(), 0);
    }
}
