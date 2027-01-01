use crate::loops::ClickSink;
use crate::loops::ClickerLoops;
use crate::loops::LoopRuntime;
use crate::loops::LoopSense;
use crate::runtime::sense::ControllerSense;
use crate::runtime::surfaces::platform_surfaces;
use crate::runtime::surfaces::select_loop_surfaces;
use crate::runtime::Runtime;
use crate::SplitMix64;
use aoko_platform::InputBackend;
use aoko_platform::WindowInspector;
use aoko_protocol::module_catalog::EnabledFlag;
use aoko_protocol::module_catalog::{self as module_catalog};
use std::sync::Arc;
use std::time::Duration;
use std::time::Instant;

/// Seed the seven loop bodies start from.
///
/// One RNG per body, as `ClickerLoops::start` expects: the bodies draw click intervals from
/// it, so two bodies sharing a seed would pace identically. Deterministic on purpose — a
/// loop test that failed once can be replayed.
const LOOP_SEED: u64 = 0x00A0_C0DE;

/// The most whole seconds one [`Runtime::sample_playtime`] call may hand the tracker.
///
/// A frame loop calls the sample roughly thirty times a second, so a running app offers one
/// second per call and never reaches the cap. It is reached only after a stall — a debugger
/// break, a suspended machine — where the clock jumped by minutes: replaying those seconds
/// would put time on the Stats tab that the app was not running to observe. The managed host's
/// `Timer` coalesces the ticks it misses for the same reason, so the cap follows it instead of
/// inventing a rule. Five seconds is far beyond any frame gap a running app has.
const PLAYTIME_MAX_CATCH_UP_SECS: u64 = 5;

/// The platform's two surfaces, built once per runtime.
///
/// `aoko_platform::default_services()` is what builds them and it probes the machine, so it is
/// asked for at most once: the loop bundle takes a clone of `input`, and the playtime session
/// reads the same `windows`. A runtime that neither supervises nor starts a session — every
/// test and every capture — never asks, so nothing here reaches the platform at all.
pub(crate) struct PlatformSurfaces {
    pub(crate) input: Arc<dyn InputBackend>,
    pub(crate) windows: Option<Arc<dyn WindowInspector>>,
}

/// The session timer behind the Stats tab's playtime counter.
///
/// `StatsTracker.StartSessionTimer` (`Aoko/Core/StatsTracker.cs:123-131`) is a `Timer` that
/// fires once a second and hands `RecordPlaytimeSample` four facts: whether the game window is
/// foreground, whether the bridge is connected, the current state, and whether the cursor is
/// visible. This is that timer with the same four facts, read from the same [`LoopSense`] the
/// click bodies use, so the playtime counter and the loops cannot disagree about whether the
/// game is in front.
///
/// **It is not a thread.** [`Runtime::sample_playtime`] runs from the shell's one per-frame
/// hook and counts the whole seconds that have passed since the previous call, so a frame that
/// finds none costs one comparison and no lock. The clock is the injected seam:
/// `Runtime::with_time` hands a test a step clock, and the test advances seconds instead of
/// waiting for them.
pub(crate) struct SessionTimer {
    /// What the host can see, built when the session starts over the same window surface the
    /// loops get. No window inspection reads as "not foreground", which counts no playtime
    /// rather than counting it anyway.
    sense: Arc<dyn LoopSense>,
    /// The instant playtime is accounted up to; the next sample counts the whole seconds after
    /// it, so a sub-second remainder is carried rather than dropped.
    last: Instant,
}

/// The loop a catalog flag drives, `None` for a module that is only a setting.
///
/// The catalog has no loop column: `Entry` carries the id, the flag, the surfaces and the
/// settings, and nothing that names a thread. So the table lives here, keyed by
/// `EnabledFlag` — the catalog's own identity — rather than by a spelling of the module id,
/// which means a catalog rename cannot desynchronise it. `every_loop_driver_is_a_catalog_entry`
/// pins each arm to a real entry and pins the names to the strings `ClickerLoops` registers.
///
/// The seven arms are the seven bodies `ClickerLoops::start` spawns. Everything else
/// (`jitter`, `clickinchests`, `reach`, ...) is read by one of those bodies as a setting
/// or a guard, so enabling it starts no thread of its own.
pub(crate) fn loop_for(flag: EnabledFlag) -> Option<&'static str> {
    match flag {
        EnabledFlag::LeftClick => Some("click-left"),
        EnabledFlag::RightClick => Some("click-right"),
        EnabledFlag::AimAssist => Some("aim-assist"),
        EnabledFlag::PixelPartyAssist => Some("pixel-party"),
        EnabledFlag::Triggerbot => Some("triggerbot"),
        // The two container controllers the managed `Clicker` owned beside the clicker
        // (`_chestStealerController` / `_refillController`, `Clicker.cs:521-522`), armed by
        // `ChestStealerEnabled` (`:1076-1090`) and `RefillEnabled` (`:1174-1188`). Without these
        // arms the switches started nothing, so neither module could ever press a button.
        EnabledFlag::ChestStealer => Some("chest-stealer"),
        EnabledFlag::Refill => Some("refill"),
        _ => None,
    }
}

impl Runtime {
    /// Turns module switches into loop lifecycle and starts what is already enabled.
    ///
    /// `Shell::from_system` is the only caller, so the shipped path supervises and every
    /// test-built or capture-built runtime does not: a headless `Runtime` starts zero
    /// threads however its switches move.
    pub fn start_supervision(&mut self) {
        self.supervise = true;
        // The table may have changed since construction; do not start a body for a switch
        // the current bridge does not advertise.
        self.mask_unsupported_switches();
        self.reconcile_loops();
    }

    /// Starts the playtime session: the Stats tab's counter begins at this instant.
    ///
    /// `Shell::from_system` is the only caller, next to `start_supervision`. That is where the
    /// managed host starts its own timer (`MainWindow.xaml.cs:421`), so the two agree about when
    /// a session begins. A headless runtime and every capture never call this, and
    /// `the_session_timer_counts_playtime_from_the_clock` pins that they count nothing however
    /// long they live.
    ///
    /// The sense is built over the same window surface the loops get, so playtime is only
    /// counted while `game_is_foreground` confirms the game — the same strict rule that gates
    /// injection. A session that cannot inspect windows has no sense that says "foreground",
    /// and therefore accrues no playtime.
    pub fn start_session(&mut self) {
        if self.session.is_some() {
            return;
        }
        let windows = self.platform().windows.clone();
        let sense: Arc<dyn LoopSense> = Arc::new(
            ControllerSense::new(Arc::clone(&self.controller), windows)
                .with_advertised(self.advertised_handle()),
        );
        self.start_session_with(sense);
    }

    /// The session start with the sense handed in.
    ///
    /// The seam a test uses to drive the timer over a fake window inspector: it cannot reach
    /// [`Runtime::platform`] without a capability report that claims window inspection, and a
    /// report that claims it would build the real inspector.
    pub(crate) fn start_session_with(&mut self, sense: Arc<dyn LoopSense>) {
        let last = self.clock.now();
        self.session = Some(SessionTimer { sense, last });
    }

    /// Stops the playtime session and keeps the total.
    ///
    /// The managed host stops its timer in `OnClosed` (`MainWindow.xaml.cs:1865`) — when the
    /// window closes, not when the bridge disconnects — and `StopSessionTimer`
    /// (`StatsTracker.cs:129`) only disposes the timer: `TotalPlaytime` keeps its value until
    /// `Reset`. This follows that, so a bridge that drops and reconnects does not lose the
    /// session's time, and the shell's close hook is the only caller.
    pub fn stop_session(&mut self) {
        self.session = None;
    }

    /// The session timer's tick: offers the tracker the whole seconds since the last call.
    ///
    /// Returns how many seconds were offered, so a test can assert the clock reading rather
    /// than the total. Whether a second *counts* is the tracker's own decision:
    /// `StatsTracker.record_playtime_sample` returns early when the game is not foreground, or
    /// when the bridge is connected with a blocking GUI open
    /// (`Aoko/Core/StatsTracker.cs:181-193`), so this feeds it the four facts and adds nothing of
    /// its own.
    ///
    /// At most five seconds are offered per call (see `PLAYTIME_MAX_CATCH_UP_SECS`), and a
    /// sub-second remainder is carried into the next one.
    pub fn sample_playtime(&mut self) -> u64 {
        // Drain any bridge-requested right clicks on the same tick, firing only
        // while connected and Minecraft is foreground.
        let pending_clicks = self.controller.store().take_host_right_clicks();
        if pending_clicks > 0 {
            if let (Some(platform), Some(session)) = (self.platform.as_ref(), self.session.as_ref())
            {
                if session.sense.is_connected() && session.sense.minecraft_active() {
                    for _ in 0..pending_clicks {
                        let _ = platform.input.click(aoko_platform::MouseButton::Right);
                    }
                }
            }
        }
        // No session is the headless and capture case: one branch, and the clock is not
        // read at all.
        let Some(session) = self.session.as_mut() else {
            return 0;
        };

        let now = self.clock.now();
        let elapsed = now.saturating_duration_since(session.last);
        let whole = elapsed.as_secs();
        if whole == 0 {
            return 0;
        }

        let counted = whole.min(PLAYTIME_MAX_CATCH_UP_SECS);
        // Advance by the seconds that were counted rather than to `now`, so the sub-second
        // remainder is carried: at thirty frames a second the sample lands on the second
        // boundary every time instead of drifting a frame later on each tick. When the cap
        // clips a long stall there is no remainder worth carrying, so jump to `now` and drop
        // it — see the constant.
        session.last = if whole > PLAYTIME_MAX_CATCH_UP_SECS {
            now
        } else {
            session.last + Duration::from_secs(counted)
        };

        let sense = Arc::clone(&session.sense);
        let connected = sense.is_connected();
        let active = sense.minecraft_active();
        let cursor_visible = sense.cursor_visible();
        let snapshot = sense.snapshot();

        // No snapshot is not "no game": the managed host reads `GameStateClient.CurrentState`,
        // which is a default instance before the first frame, and still counts the second when
        // the game is foreground and no menu is open. One default per tick, not per second.
        let fallback = aoko_protocol::state::GameState::default();
        let state: &aoko_protocol::state::GameState = snapshot
            .as_deref()
            .map_or(&fallback, |snapshot| snapshot.state.as_ref());

        let mut tracker = self.stats.tracker();
        for _ in 0..counted {
            tracker.record_playtime_sample(active, connected, state, cursor_visible);
        }
        counted
    }

    /// The names the supervisor has registered, empty when nothing is running.
    ///
    /// `ClickerLoops` starts its seven bodies as one bundle, so enabling any loop-driving
    /// module registers all seven names, and the last one to be disabled stops all seven.
    /// Registered is not the same as acting: each body also checks its own switch on every
    /// tick, so the bundle can outlive the module that raised it without that module's body
    /// doing anything.
    #[must_use]
    pub fn loop_names(&self) -> Vec<&str> {
        self.loops
            .as_ref()
            .map(ClickerLoops::names)
            .unwrap_or_default()
    }

    /// How many loop threads the supervisor still owns.
    #[must_use]
    pub fn loops_owned(&self) -> usize {
        self.loops.as_ref().map_or(0, ClickerLoops::owned)
    }

    /// Starts or stops the loop bundle so it runs exactly while a loop-driving module is on.
    pub(crate) fn reconcile_loops(&mut self) {
        if !self.supervise {
            return;
        }

        match (self.wants_loops(), self.loops.is_some()) {
            (true, false) => self.start_loops(),
            (false, true) => {
                self.stop_loops("no loop-driving module is on");
            }
            _ => {}
        }
    }

    /// Stops the loop bundle outright, whatever the switches say.
    ///
    /// [`Runtime::reconcile_loops`] stops it only when the switches agree; this is the panic's
    /// own stop, the port's half of `Clicker.Disarm()` (`Clicker.cs:542`) — the same call that
    /// also resets the switches. Managed kept `IsArmed` and `LeftClickEnabled` apart, so its
    /// `Disarm()` left the clicker disarmed while `LeftClickEnabled = true` still matched the
    /// user's *preference*; this port holds one flag (`Runtime::armed`), and `PANIC_ON` turns
    /// that flag on. Stopping the bodies here is what keeps that single-flag deviation from
    /// letting a held button keep clicking after the panic key: no body survives the press, and
    /// the next switch-on rebuilds the bundle.
    pub(crate) fn stop_loops(&mut self, reason: &str) {
        if let Some(mut loops) = self.loops.take() {
            loops.stop();
            tracing::info!("automation loops stopped: {reason}");
        }
    }

    /// Whether any catalog module that drives a loop is enabled.
    ///
    /// The walk is over `module_catalog::ALL`, so the set of drivers is the catalog's, not
    /// a list kept here. [`loop_for`] only decides which of those modules own a loop.
    pub(crate) fn wants_loops(&self) -> bool {
        module_catalog::ALL.iter().any(|entry| {
            loop_for(entry.enabled_flag).is_some()
                && self.controller.is_module_enabled(entry.enabled_flag)
        })
    }

    /// The platform's two surfaces, built on first use and shared afterwards.
    ///
    /// [`select_loop_surfaces`] is still the only decision about *what* the session may reach;
    /// this decides only *when* the services behind that decision are built.
    /// `aoko_platform::default_services` probes the machine, so a session that both starts the
    /// loop bundle and counts playtime must not probe it twice. A runtime that does neither
    /// never calls this, which is why no test and no capture touches the platform.
    /// Installs the platform surfaces the loop bodies, the session and the key path read.
    ///
    /// Production builds them from the capability report (`Runtime::platform`). This is the
    /// seam for an integration test and the capture harness: the same code paths run, with a
    /// scripted `InputBackend` and `WindowInspector` instead of the machine's.
    pub fn install_platform(
        &mut self,
        input: Arc<dyn InputBackend>,
        windows: Option<Arc<dyn WindowInspector>>,
    ) {
        self.platform = Some(PlatformSurfaces { input, windows });
    }

    fn platform(&mut self) -> &PlatformSurfaces {
        let surfaces = select_loop_surfaces(self.controller.capabilities());
        // Cloned before the `get_or_insert_with` so the closure owns it: the gate it builds reads
        // the injected target pid from this cell on every acting call.
        let store = self.controller.shared_store();
        self.platform.get_or_insert_with(|| {
            let (input, windows) = platform_surfaces(&surfaces, store);
            PlatformSurfaces { input, windows }
        })
    }

    /// Starts the seven bodies on their own threads.
    ///
    /// The backend and the window surface are not chosen here:
    /// [`crate::runtime::select_loop_surfaces`] decides from the controller's capability
    /// report, and `platform_surfaces` builds exactly what that decision allows. Both surfaces
    /// come from [`Runtime::platform`], so a session that is also counting playtime shares one
    /// construction of them.
    fn start_loops(&mut self) {
        let (input, windows) = {
            let platform = self.platform();
            // Already unsized, so a plain clone — `Arc::clone` on a concrete `Arc` would need
            // the annotation to coerce, and there is nothing to coerce here.
            (Arc::clone(&platform.input), platform.windows.clone())
        };
        // The activity cell first: the sense below reads it, and a sense cannot see a cell the
        // bundle makes for itself. This is `Clicker._activity` (`Clicker.cs:249`), the fact
        // `auto_left_clicking` is defined on.
        let stream = self.controller.click_stream();
        let sense: Arc<dyn LoopSense> = Arc::new(
            ControllerSense::new(Arc::clone(&self.controller), windows)
                .with_advertised(self.advertised_handle())
                .with_input(Some(Arc::clone(&input)))
                .with_commands(self.commands.clone())
                .with_click_stream(Arc::clone(&stream)),
        );
        // The one click feed: the sink the bodies record into, which is `StatsFeed`.
        let sink: Arc<dyn ClickSink> = self.stats.clone();

        let clock = Arc::clone(&self.clock);
        let sleeper = Arc::clone(&self.sleeper);
        let make_runtime = move |seed: u64| {
            LoopRuntime::new(
                Arc::clone(&clock),
                Arc::clone(&sleeper),
                Box::new(SplitMix64::new(LOOP_SEED.wrapping_add(seed))),
            )
        };

        match ClickerLoops::start_with_stream(stream, sense, input, sink, make_runtime) {
            Ok(loops) => {
                tracing::info!(names = ?loops.names(), "automation loops started");
                self.loops = Some(loops);
            }
            Err(error) => {
                tracing::warn!("cannot start the automation loops: {error}");
            }
        }
    }
}
