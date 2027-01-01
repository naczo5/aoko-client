//! The headless runtime owner: one `AppController` every module switch writes, the
//! optional bridge reader that feeds it, the loop supervisor its switches drive, and
//! the per-frame polls the UI used to own.
//!
//! This module started as `crates/aoko-app/src/runtime.rs` and was moved here, still
//! dependency-free of any GUI, so that every module, keybind, action bind, bridge
//! command and loop can be integration-tested without launching a window
//! (`crates/aoko-core/tests/runtime_e2e.rs`).
//!
//! Layout, one domain per file:
//!
//! | File | Owns |
//! | --- | --- |
//! | this file | the [`Runtime`] struct, its constructors, module state and the catalog id mapping |
//! | [`link`] | the bridge hand-off: dial, deadline, link status and the advertised capability cell |
//! | [`keys`] | keybind dispatch over the input hook's event queue |
//! | [`supervision`] | loop supervision, the platform surfaces the bodies get, playtime |
//! | [`surfaces`] | which platform surfaces a capability report allows, and why not |
//! | [`foreground`] | the injection gate: the game must be the confirmed foreground window |
//! | [`sense`] | the [`crate::loops::LoopSense`] the loop bodies read |
//! | [`gtb`] | the GTB helper: solve the action bar into a word |
//! | [`stats`] | the click feed the Stats tab reads |
//! | [`ingest`] | the bridge reader thread: wire lines in, config frames out |
//!
//! Two constructors, deliberately:
//!
//! * [`Runtime::probed`] asks the platform what this session can do
//!   (`aoko_platform::probe_capabilities`) and is the shipped path.
//! * [`Runtime::headless`] takes the default report, so a unit test and a capture
//!   harness never depend on the machine they run on.
//!
//! ```text
//! let mut runtime = Runtime::headless();
//! runtime.set_module_enabled("autototem", true);
//! assert!(runtime.controller().is_module_enabled(EnabledFlag::AutoTotem));
//! ```

use crate::app::AppController;
use crate::loops::ClickerLoops;
use crate::runtime::actions::ActionBinds;
use crate::runtime::commands::CommandSender;
use crate::runtime::gtb::GtbHelper;
use crate::runtime::ingest::Ingest;
use crate::runtime::ingest::LinkReport;
use crate::runtime::link::advertised_read;
use crate::runtime::stats::StatsFeed;
use crate::runtime::supervision::PlatformSurfaces;
use crate::runtime::supervision::SessionTimer;
use crate::Clock;
use crate::Sleeper;
use crate::SystemClock;
use crate::ThreadSleeper;
use aoko_platform::InputEvent;
use aoko_protocol::capabilities::BridgeCapabilities;
use aoko_protocol::commands::BridgeRequestIdSource;
use aoko_protocol::module_catalog::EnabledFlag;
use aoko_protocol::module_catalog::{self as module_catalog};
use aoko_protocol::profile::Profile;
use std::sync::atomic::AtomicBool;
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::sync::RwLock;
use std::time::Instant;

pub mod actions;
pub mod commands;
pub mod foreground;
pub mod gtb;
pub mod ingest;
pub mod keys;
pub mod link;
pub mod sense;
pub mod stats;
pub mod supervision;
pub mod surfaces;
#[cfg(test)]
mod tests;
#[cfg(target_os = "linux")]
mod wayland;

/// What a pending keybind capture is for, re-exported from [`keys`].
pub use keys::KeyCapture;

/// How long a bridge dial may stay unanswered before the port calls it failed.
///
/// The managed host had no ceiling of its own: `GameStateClient`'s connect either returned or
/// threw, and the socket had whatever the OS offered (`aoko-platform/src/tcp.rs:59-62` records
/// that `TcpClient.ConnectAsync` ran without an explicit timeout). On this machine's loopback a
/// dial is answered in milliseconds — a listener accepts, a closed port refuses — so the only
/// case this deadline covers is a host that drops the SYN, where the worker thread can block for
/// the OS default and the panel would otherwise say `Connecting...` for as long as the process
/// lives.
///
/// Three seconds is a ceiling, not a target: it is far above any loopback handshake and short
/// enough that a user watching the loader gets an answer it can act on. The number is the port's,
/// there is no managed line to cite for it, and it is measured in [`Runtime::now_ms`] so a test
/// crosses it with a step clock instead of sleeping.
pub const CONNECT_DEADLINE_MS: i64 = 3_000;

/// The catalog id of the HUD editor, which is a mode rather than a stored switch.
///
/// `ModuleCatalog` lists it (`crates/aoko-protocol/src/module_catalog.rs`) with
/// `EnabledFlag::Never`, because the managed `Clicker.HudEditorActive` was a modal property and
/// `GameStateClient` shipped it from that property (`GameStateClient.cs:1540`), never from the
/// module map.
pub const HUD_EDITOR_MODULE: &str = "hudeditor";

/// The application's runtime state: the controller, the id mapping the switches need to
/// reach it, the bridge reader, and — on the shipped path only — the loop supervisor.
pub struct Runtime {
    controller: Arc<AppController>,
    /// The bridge reader, `None` until `connect_bridge` is called and on every
    /// runtime a test builds.
    ingest: Option<Ingest>,
    /// Whether a module switch starts and stops loop threads.
    ///
    /// `Shell::from_system` turns this on. Every test-built and capture-built runtime
    /// leaves it off, so a headless Runtime cannot start a thread however its switches move.
    supervise: bool,
    /// The running loop bundle, `None` while nothing is enabled.
    loops: Option<ClickerLoops>,
    /// The platform surfaces, built the first time the loops or the session ask for them.
    platform: Option<PlatformSurfaces>,
    /// The playtime session, `Some` from `Shell::from_system` until the window closes.
    session: Option<SessionTimer>,
    /// The time source the loop bodies park on; a test swaps in its own before enabling.
    clock: Arc<dyn Clock>,
    sleeper: Arc<dyn Sleeper>,
    /// The GTB helper, `None` until a line passes the guards and the module is on.
    gtb: Option<GtbHelper>,
    /// The click feed: the sink the loops record into and the tracker the Stats tab reads.
    ///
    /// One object, so there is one copy of the numbers. `Arc` because the loops hold the sink
    /// on their own threads; `Mutex` because `StatsTracker` records through `&mut self`.
    stats: Arc<StatsFeed>,
    /// The module list the bridge advertises, kept current by the reader thread.
    ///
    /// `aoko_protocol::capabilities::BridgeCapabilities` is the one authority for "this bridge
    /// supports this module", and the reader is the only thing that receives it, so the cell is
    /// shared with `crate::ingest` rather than copied here. Before the first capability frame it
    /// holds the codec's own version fallback — the table the codec would decode against — so a
    /// question asked before the handshake gets the codec's answer rather than a list this
    /// crate invented.
    advertised: Arc<RwLock<BridgeCapabilities>>,
    /// The instant [`Runtime::now_ms`] counts from: the clock's reading at construction.
    epoch: Instant,
    /// Why the link went down, as the reader reported it.
    ///
    /// Shared with the reader thread, which is the only writer: it is the thread that dials and
    /// the thread the link closes on. [`Runtime::link_failure`] reads it, so the panel's reason is
    /// the reader's report rather than a second guess about the same socket.
    link_report: LinkReport,
    /// When the current dial started, on [`Runtime::now_ms`]'s clock, `None` before the first.
    ///
    /// This is the deadline's other half: a dial that is still unanswered this many milliseconds
    /// after it started is a failure to report, even though the worker is blocked in `connect`.
    connect_started_ms: Option<i64>,
    /// The hook's event queue, drained and reused by [`Runtime::poll_module_keys`].
    ///
    /// This runs in the paint, so a fresh `Vec` per frame would be an allocation per frame for a
    /// queue that is almost always empty: the buffer keeps its capacity instead, and the drain
    /// refills it. The events are `InputEvent`s and not key presses because that is what the
    /// backend reports, which is also what makes a mouse bind one arm of the same drain; only the
    /// pointer's own movement in that queue is skipped.
    key_events: Vec<InputEvent>,
    /// The keys and mouse buttons the hook currently reports as down, so one press is one
    /// dispatch.
    ///
    /// A virtual-key code rather than a [`Key`], because a mouse button is a managed pseudo-key
    /// with no [`Key`] spelling: `0x01`..`0x06` is `VK_LBUTTON`..`VK_XBUTTON2`
    /// (`mouse_virtual_key`), which is the code the capture stores and the code a mouse bind
    /// holds, so one latch covers both families — the keyboard's codes start at `0x08`
    /// (`VK_BACK`), so the two cannot collide.
    ///
    /// Both observers repeat a held control — `WM_KEYDOWN` repeats on Windows, and evdev sends
    /// `value == 2` which the observer reports as another `KeyDown`
    /// (`linux/evdev.rs:265-273`) — and a module is a toggle, so trusting the repeats is a
    /// module flickering dozens of times a second. A press enters the list, its release leaves
    /// it, and a repeat finds it already there.
    ///
    /// The list is capped: a `KeyUp` or `ButtonUp` dropped by a full event queue would otherwise
    /// leave a control held for the life of the session and cost that one bind, so past the cap
    /// the oldest entry is dropped instead of the newest press.
    keys_held: Vec<i32>,
    /// The pending keybind capture, armed by [`Runtime::begin_key_capture`].
    ///
    /// `None` is the shipped state: every press dispatches. While a capture is armed the next
    /// press is recorded instead of dispatched, which is what keeps a bind button from toggling
    /// the module it is binding.
    capture: Option<crate::runtime::keys::KeyCapture>,
    /// The key the capture recorded, waiting for [`Runtime::take_captured_key`].
    captured: Option<(crate::runtime::keys::KeyCapture, i32)>,
    /// The three action binds' latches and request ids: AutoRod, Throwpot, panic.
    ///
    /// One object because they are one key path: the same drain that flips a module switch
    /// hands a press to `dispatch_action_key`, and each bind owns the latch that decides whether
    /// the press is its own.
    binds: ActionBinds,
    /// The process-wide `requestId` source for the account and server commands.
    ///
    /// One sequence for every caller: `BridgeCommandProtocol` correlates exactly one
    /// `commandResult` per id, so two tabs polling at once must not hand out the same number.
    request_ids: BridgeRequestIdSource,
    /// The write half of the bridge link, when the reader has one installed.
    ///
    /// Always present and usually empty: [`CommandSender::is_live`] is the question the command
    /// path asks before it builds a frame it cannot send. The reader attaches a
    /// `SocketChannel` (a `try_clone` of the dialled socket) or a `QueueChannel` (drained before
    /// each read) for the life of a link, so the runtime never touches the transport itself —
    /// see [`crate::runtime::commands`].
    commands: CommandSender,
    /// The capability revision the last tick reconciled, so a reader-thread mask is followed
    /// by a loop-bundle reconcile on the next tick.
    last_capabilities_revision: u64,
    /// Whether the current injection targets 1.21.x and still owes the in-game warning.
    ///
    /// Injection runs before the bridge connects, so the notice is armed in
    /// `set_client_version` and consumed once by the tick after `is_connected()` turns true.
    pending_unsupported_version_notice: AtomicBool,
}

impl Runtime {
    /// A runtime over a controller the caller built.
    ///
    /// This is the seam a test uses to hold the same controller the UI writes through.
    /// It builds no bridge reader, starts no loop, solves nothing and starts no session:
    /// `connect_bridge`, `start_supervision`, `start_session` and `poll_gtb` are what do work,
    /// and none of them runs on its own.
    #[must_use]
    pub fn new(controller: Arc<AppController>) -> Self {
        Self::with_time(controller, Arc::new(SystemClock), Arc::new(ThreadSleeper))
    }

    /// A runtime with an explicit time source for its loop bodies and its session timer.
    ///
    /// Production passes `SystemClock`/`ThreadSleeper` throughout [`Runtime::new`]; a test
    /// passes a step clock so a body's parks cost no real time and playtime is advanced by the
    /// test rather than by the wall.
    fn with_time(
        controller: Arc<AppController>,
        clock: Arc<dyn Clock>,
        sleeper: Arc<dyn Sleeper>,
    ) -> Self {
        // The clock's own reading is the origin of the millisecond clock, so a step clock in a
        // test moves `now_ms` by exactly the steps the test injects and never by wall time.
        let epoch = clock.now();
        let mut runtime = Self {
            controller,
            ingest: None,
            supervise: false,
            loops: None,
            platform: None,
            session: None,
            clock,
            sleeper,
            gtb: None,
            stats: Arc::new(StatsFeed::new()),
            advertised: Arc::new(RwLock::new(BridgeCapabilities::for_version_fallback(None))),
            epoch,
            link_report: LinkReport::new(),
            connect_started_ms: None,
            key_events: Vec::new(),
            keys_held: Vec::new(),
            capture: None,
            captured: None,
            binds: ActionBinds::new(),
            request_ids: BridgeRequestIdSource::new(),
            commands: CommandSender::new(),
            last_capabilities_revision: 0,
            pending_unsupported_version_notice: AtomicBool::new(false),
        };
        // A startup auto-save is adopted before this constructor runs. Mask its switches only
        // once the capability table is authoritative; the unknown-version fallback must not
        // drop saved modern-only switches before the version resolves or the handshake lands.
        runtime.mask_unsupported_switches();
        runtime.last_capabilities_revision = runtime.controller.store().capabilities_revision();
        runtime
    }

    /// A runtime that probes nothing.
    ///
    /// `AppController::default` is built over `CapabilityReport::transport_only` with
    /// `SessionKind::None` (`app.rs:315-319`), so the report says outright that no session
    /// was discovered rather than being filled in from whatever machine the suite happens
    /// to run on.
    #[must_use]
    pub fn headless() -> Self {
        Self::new(Arc::new(AppController::default()))
    }

    /// A runtime over the real capability report.
    ///
    /// Only `Shell::from_system` calls this: it is the one path where a
    /// window exists and the probe's answer is meaningful.
    #[must_use]
    pub fn probed() -> Self {
        Self::new(Arc::new(AppController::new(
            aoko_platform::probe_capabilities(),
        )))
    }

    /// The controller this runtime owns.
    ///
    /// Cloning the `Arc` gives a transport owner or a loop the same state the switches
    /// write, without going through the view.
    #[must_use]
    pub fn controller(&self) -> &Arc<AppController> {
        &self.controller
    }

    /// Milliseconds on this runtime's clock, counted from its construction.
    ///
    /// The overlay's pulse arithmetic is `i64` milliseconds (`views::command_search::CardPulse`),
    /// while [`Clock::now`] is an `Instant`, so this is the conversion: one subtraction from the
    /// epoch the constructor read off the same clock.
    /// Monotonic, and measured on the injected clock, so a test's step clock advances it by
    /// exactly the steps the test injects and nothing here reads the wall.
    #[must_use]
    pub fn now_ms(&self) -> i64 {
        let elapsed = self.clock.now().saturating_duration_since(self.epoch);
        i64::try_from(elapsed.as_millis()).unwrap_or(i64::MAX)
    }

    /// Whether the session can use an advertised module, by catalogue id.
    ///
    /// The authority is
    /// [`BridgeCapabilities::supports_module`](aoko_protocol::capabilities::BridgeCapabilities::supports_module)
    /// over the list the bridge reports at handshake, which the reader thread keeps in the
    /// shared cell; nothing in the app carries a second list. Case-insensitive, as the codec's
    /// normalisation is, and `false` for everything the bridge has not advertised — which is
    /// what makes an overlay row read unavailable rather than guessed at.
    #[must_use]
    pub fn module_supported(&self, module_id: &str) -> bool {
        advertised_read(&self.advertised).supports_module(module_id)
    }

    /// Whether the bridge advertises one setting, by the name the `config` frame uses.
    ///
    /// The other array of the same cell [`Runtime::module_supported`] reads: `settings` is what the
    /// bridge says it understands, so a press gated on one is asking the bridge rather than this
    /// crate. The reader replaces the set when a `capabilities` frame arrives and the codec's
    /// fallback stands before the handshake, which is the managed `SupportsSetting` answer exactly —
    /// including the `false` that makes a press a no-op against a bridge that never named it.
    #[must_use]
    pub fn setting_supported(&self, setting: &str) -> bool {
        advertised_read(&self.advertised).supports_setting(setting)
    }

    /// Whether the bridge advertises one session action, by its `actions` name.
    ///
    /// The fourth array of the same cell [`Runtime::module_supported`] reads, and the question the
    /// two data tabs ask before they offer a command: `BridgeCapabilities.SupportsAction`
    /// (`ServersView.xaml.cs:50-53`, `AccountsView.xaml.cs:78-82`) is the managed gate, and the
    /// names are [`aoko_protocol::capabilities::actions`]'s — `server.join`, `account.setSession`
    /// and their neighbours. The codec's fallback table carries all four before the handshake, so
    /// the answer is "no" only for a bridge that named a narrower list.
    #[must_use]
    pub fn action_supported(&self, action: &str) -> bool {
        advertised_read(&self.advertised).supports_action(action)
    }

    /// A runtime on a caller-owned step clock, which is what crosses a deadline without sleeping.
    ///
    /// Public because the shell's own suite drives the title bar and the rail through deadlines
    /// (`Shell::stepped`), and a deadline is crossed by advancing this clock rather than by
    /// sleeping. The type is a test seam, not a production surface: nothing in `main` builds one.
    #[must_use]
    pub fn stepped() -> (Self, Arc<StepClock>) {
        let controller = Arc::new(AppController::default());
        let source = Arc::new(StepClock::new());
        let clock: Arc<dyn Clock> = source.clone();
        let sleeper: Arc<dyn Sleeper> = source.clone();
        (Self::with_time(controller, clock, sleeper), source)
    }

    /// Sends the one-shot 1.21.x unsupported-version warning once the bridge is connected.
    ///
    /// The injection sets the version and arms the warning before the bridge has accepted the
    /// loopback connection, so waiting for the link here keeps the notification from being
    /// dropped on the floor. Returns whether a notification was actually sent.
    pub fn poll_unsupported_version_notice(&self) -> bool {
        if !self
            .pending_unsupported_version_notice
            .load(Ordering::Acquire)
        {
            return false;
        }
        if !self.controller.store().is_connected() {
            return false;
        }
        if !self
            .pending_unsupported_version_notice
            .swap(false, Ordering::AcqRel)
        {
            return false;
        }
        self.notify(
            "warning",
            "version",
            "Unsupported Minecraft version",
            "Minecraft 1.21 is not supported. You may experience bugs.",
        )
    }

    /// Sends an in-game notification to the connected bridge when notifications
    /// are enabled at or above `level` (`critical`, `important`/`warning`, `info`, `debug`).
    pub fn notify(&self, level: &str, source: &str, title: &str, message: &str) -> bool {
        let level_idx = aoko_protocol::config_payload::notifications_level_to_index(Some(level));
        let allowed = self.controller.with_profile(|profile| {
            profile.notifications_enabled
                && level_idx
                    <= aoko_protocol::config_payload::notifications_level_to_index(Some(
                        &profile.notifications_level,
                    ))
        });
        if !allowed || !self.controller.store().is_connected() {
            return false;
        }
        let payload = serde_json::json!({
            "type": "notify",
            "level": level,
            "source": source,
            "title": title,
            "message": message,
        });
        let line = format!("{payload}\n");
        self.send_command(&line)
    }

    /// Whether one module's switch is on, by catalog id (case-insensitive).
    ///
    /// A module id the catalog does not have, or one with no boolean behind it, reads
    /// as off.
    #[must_use]
    pub fn module_enabled(&self, module_id: &str) -> bool {
        // `hudeditor` is a mode, not a switch: the frame's `hudEditor` key is read from the
        // controller's atomic (`AppController::config_payload`), so the only honest answer is
        // that atomic. Reading `EnabledFlag::HudEditorActive` here reported a bit nothing on
        // the wire ever saw — the switch flipped and the overlay did not move.
        if module_id.eq_ignore_ascii_case(crate::runtime::HUD_EDITOR_MODULE) {
            return self.controller.hud_editor();
        }
        module_catalog::flag_for_id(module_id)
            .is_some_and(|flag| self.controller.is_module_enabled(flag))
    }

    /// Sets one module's switch, by catalog id (case-insensitive).
    ///
    /// An unknown id is ignored, and so is `panic`: the catalog maps it to
    /// [`EnabledFlag::Never`] because it is a keybind-only action with no stored
    /// boolean, which is the same reason `count_enabled_modules` skips it.
    ///
    /// A module that drives a loop starts or stops the supervisor, which is the only
    /// place work begins in this crate.
    pub fn set_module_enabled(&mut self, module_id: &str, enabled: bool) {
        // The HUD editor is the modal mode `AppController::set_hud_editor` owns, and the
        // `hudEditor` frame key reads that atomic. Routing the switch here is what makes the
        // "Edit HUD" control do something; writing `EnabledFlag::HudEditorActive` was a bit
        // no reader had.
        if module_id.eq_ignore_ascii_case(crate::runtime::HUD_EDITOR_MODULE) {
            let _ = self.controller.set_hud_editor(enabled);
            return;
        }
        if let Some(flag) = module_catalog::flag_for_id(module_id) {
            self.controller.set_module_enabled(flag, enabled);
            self.reconcile_loops();
        }
    }

    /// Adopts a whole profile: the controller's apply step, then the loop supervisor's.
    ///
    /// [`AppController::replace_profile`] is the managed `ApplyToClicker`: it normalises the
    /// action binds and **seeds the switch set** from the profile, so a loaded config can turn a
    /// module on or off. That is the half a settings edit does not do, and it is why this cannot
    /// be a plain `controller().replace_profile(profile)` call: the switches are written behind
    /// the supervisor's back, and only `Runtime::reconcile_loops` turns them into a running
    /// bundle. Without that second call a profile that enables the chest stealer left the
    /// switches on and every body parked — the module was "on" and nothing clicked until some
    /// unrelated press happened to reconcile again.
    ///
    /// Only a named config takes this path (`load_config`): it is an *apply*, and
    /// [`AppController::replace_profile`] seeds the switch set from the profile, which is what
    /// makes a config that turns a module off stop it. A settings edit is
    /// [`Runtime::patch_profile`] instead, because an edit must not touch the switches.
    pub fn apply_profile(&mut self, profile: Profile) {
        self.controller.replace_profile(profile);
        self.mask_unsupported_switches();
        self.reconcile_loops();
    }

    /// Drops every live switch whose module the current bridge table does not advertise.
    ///
    /// Only an authoritative table masks: a resolved client version or a table the bridge
    /// negotiated (`crate::app::StateStore::version` /
    /// `crate::app::StateStore::capabilities_negotiated`). Before either exists the advertised
    /// cell carries the legacy fallback guess, and masking against it at startup would
    /// permanently drop saved modern-only switches on 26.x before the version resolves or the
    /// handshake arrives. Once a table has masked a switch, masking stays one-way until an
    /// explicit [`Runtime::apply_profile`]: a broader table does not restore a dropped switch,
    /// while re-applying the saved profile seeds and masks it again. Only live switches change;
    /// saved profile fields stay intact until the next save.
    pub(crate) fn mask_unsupported_switches(&self) -> bool {
        let store = self.controller.store();
        if store.version().is_none() && !store.capabilities_negotiated() {
            tracing::debug!(
                "capability table is the unknown-version fallback; keeping saved switches unmasked"
            );
            return false;
        }
        // Clone the snapshot so the advertised read guard is dropped before taking the
        // controller's locks.
        let advertised = advertised_read(&self.advertised).clone();
        self.controller
            .mask_unsupported_modules(|id| advertised.supports_module(id))
    }

    /// Adopts a settings edit in place: the controller's own update step, then the supervisor's.
    ///
    /// [`AppController::update_profile`] writes the one profile the controller holds and leaves
    /// the live module switch set alone, which is what an edit means: a slider moved while the
    /// AutoClicker is on must not turn it off. [`AppController::replace_profile`] — the path
    /// [`Runtime::apply_profile`] takes — reseeds the switches from the profile it is handed, so
    /// a patch routed through it wiped every switch a card press or a module key had set since
    /// the profile was last adopted, and the bundle stopped under the user.
    ///
    /// The reconcile stays: Dev Mode turned off sweeps the `DevOnly` switches inside the
    /// controller's update step, and the bundle has to follow that the same way a press does.
    pub fn patch_profile(&mut self, profile: Profile) {
        self.controller.update_profile(|current| {
            *current = profile;
            true
        });
        self.reconcile_loops();
    }

    /// Flips one module's switch, returning whether the id named a module with a
    /// boolean behind it.
    ///
    /// The return value is what makes `cx.notify()` honest: a click on a row that has no
    /// state to change does not repaint the window.
    pub fn flip_module(&mut self, module_id: &str) -> bool {
        // Panic and the HUD editor have no stored boolean in the catalog
        // (`EnabledFlag::Never`, `flag_for_id` returns `None`), which is the refusal that made
        // both keybinds dead. Neither is a switch: panic runs the reset, and the editor is a
        // mode. Both are answered before the flag lookup.
        if module_id.eq_ignore_ascii_case(crate::runtime::actions::PANIC_MODULE) {
            self.panic();
            return true;
        }
        if module_id.eq_ignore_ascii_case(crate::runtime::HUD_EDITOR_MODULE) {
            let next = !self.controller.hud_editor();
            let _ = self.controller.set_hud_editor(next);
            return true;
        }
        let Some(flag) = module_catalog::flag_for_id(module_id) else {
            return false;
        };
        let enabled = !self.controller.is_module_enabled(flag);
        self.controller.set_module_enabled(flag, enabled);
        self.reconcile_loops();
        true
    }

    /// `Clicker.IsArmed` — as far as this port models it, which is one flag where managed had two.
    ///
    /// The catalog models the AutoClicker's armed state as [`EnabledFlag::LeftClick`]: its entry's
    /// overlay probe is `cfg.armed` (`module_catalog.rs:228-233`), which is the string the injected
    /// bridge reports for `IsArmed`. There is no separate armed bit on the controller, so this flag
    /// is the only honest source and a second copy would be exactly the split this slice removes.
    ///
    /// **This is a recorded deviation.** Managed held two bits — `IsArmed` and
    /// `LeftClickEnabled` (`Clicker.cs`) — so its `Disarm()` left the clicker disarmed with left
    /// click still enabled, and its chip could say one thing while the other was true. The port
    /// holds one, and two consequences follow. The title chip's `armed` reports the left clicker
    /// rather than a separate arm state; and a panic leaves this flag **off**, because
    /// [`Runtime::panic`] clears every loop-driving switch beside the bundle it stopped
    /// (`crate::clicker::toggles::PANIC_ON` alone would leave it on, and a single bit cannot say
    /// armed while no body exists to click). The frame's `armed` reads this same flag, so the
    /// chip and the wire agree with each other even where both differ from managed.
    #[must_use]
    pub fn armed(&self) -> bool {
        self.controller.is_module_enabled(EnabledFlag::LeftClick)
    }

    /// How many catalog modules are on, which is what the title chip counts.
    ///
    /// Counted from the catalog rather than from `AppController::count_enabled_modules`:
    /// that method is `ModuleCatalog.CountEnabledForDiscord` and answers a different
    /// question (Discord-RPC surface, dev-mode visibility), and this number is shown to
    /// the user as "N on".
    #[must_use]
    pub fn enabled_count(&self) -> usize {
        module_catalog::ALL
            .iter()
            .filter(|entry| entry.enabled_flag != EnabledFlag::Never)
            .filter(|entry| self.controller.is_module_enabled(entry.enabled_flag))
            .count()
    }
}

/// A clock and sleeper that move only when a body parks, or when a test says so.
///
/// Lives at module level rather than inside this file's test module because two suites drive it:
/// the runtime's own (a loop body's parks, playtime's second boundaries) and the loader's, where a
/// connect deadline is crossed by advancing the clock instead of sleeping through it. The bodies
/// never read the wall clock (`LoopRuntime` hands them this), so a park costs no real time.
pub struct StepClock {
    now: std::sync::Mutex<Instant>,
}

impl StepClock {
    /// A clock at the current instant.
    #[must_use]
    pub fn new() -> Self {
        Self {
            now: std::sync::Mutex::new(Instant::now()),
        }
    }

    /// Moves the clock forward.
    ///
    /// A loop body only moves this clock by parking on the sleeper, and the playtime timer never
    /// parks, so this is how a test crosses a second boundary — or a connect deadline — at no real
    /// cost.
    pub fn advance(&self, by: std::time::Duration) {
        let mut now = self.now.lock().expect("clock");
        *now += by;
    }
}

impl Clock for StepClock {
    fn now(&self) -> Instant {
        *self.now.lock().expect("clock")
    }
}

impl Default for StepClock {
    /// The clock at the current instant, which is what [`StepClock::new`] answers.
    fn default() -> Self {
        Self::new()
    }
}

impl Sleeper for StepClock {
    fn sleep_until(&self, deadline: Instant) {
        let mut now = self.now.lock().expect("clock");
        if deadline.checked_duration_since(*now).is_some() {
            *now = deadline;
        }
    }
}
