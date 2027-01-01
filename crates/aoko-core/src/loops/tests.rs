//! Thread-lifecycle tests for the loop executors.
//!
//! Every test here is deterministic: the loop thread coordinates with the test
//! through a condvar ([`GateSleeper`]), through its own token
//! ([`FakeInput::cancel_after_clicks`], [`CancelAfterSleeper`]) or through a
//! channel. No test asserts an elapsed duration, and no test sleeps.

use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

use aoko_platform::{InputBackend, Key, MouseButton, MouseState};
use aoko_protocol::state::{EntityInfo, GameState};

use super::{ClickSink, LoopHandle, LoopRuntime, LoopSense};
use crate::clicker::{AdvancedClickTimingState, ClickRandomizationMode};
use crate::clock::{Clock, SplitMix64, SystemClock};
use crate::concurrency::CancelToken;
use crate::testing::{CancelAfterSleeper, FakeInput, GateSleeper, InputCall, VirtualClock};

/// A [`LoopSense`] over fixed values.
struct StaticSense {
    snapshot: Option<Arc<crate::app::StateSnapshot>>,
    connected: bool,
    injected: bool,
    active: bool,
    cursor_visible: bool,
    modules: Vec<&'static str>,
    fields: Vec<&'static str>,
    framebuffer: Option<(i32, i32)>,
    /// The focused game window's client area.
    ///
    /// Non-empty on purpose: the chest stealer and refill map a slot through this rect and park
    /// when it is missing, so a fixture that answered `None` could never exercise either body.
    /// It matches [`Self::framebuffer`] at 1:1 scaling, which keeps a mapped slot's coordinate
    /// the slot's own — [`Self::without_rect`] is the case where the window reports nothing.
    rect: Option<crate::chest_stealer::ScreenRect>,
    /// Module switches the bodies see through [`LoopSense::module_enabled`].
    ///
    /// **Empty by default, which is every switch off.** A fixture that silently answered "on"
    /// would let a test assert a body acted without naming the module that owns it, and a body
    /// whose guard had been deleted would pass the very same assertion. `with_switches` names the
    /// modules that are on; nothing else is.
    switches: Vec<&'static str>,
    /// Live settings handed over through [`LoopSense::loop_configs`]; `None` keeps the settings
    /// the body was started with.
    configs: Option<super::ClickerLoopConfigs>,
    /// The button the user is holding, when this fixture models a mouse at all.
    mouse: Option<Arc<ScriptedMouse>>,
    /// A switch that turns itself off after a fixed number of reads; `None` for the fixed set in
    /// [`Self::switches`].
    scripted_switch: Option<Arc<ScriptedSwitch>>,
    /// The generation stamped into the snapshot this fixture serves.
    snapshot_generation: u64,
    /// The generation this fixture reports as live on the connection.
    connection_generation: u64,
}

/// A mouse whose hold is scripted: down for the first `down_reads` samples, up after.
///
/// The click engines sample the button between clicks and while they wait for one, so a test
/// that wants "pressed, then released" without depending on the virtual clock's arithmetic can
/// simply let the first few reads report down and every later read report up.
struct ScriptedMouse {
    left: bool,
    right: bool,
    down_reads: usize,
    reads: AtomicUsize,
}

impl ScriptedMouse {
    /// A mouse that reports `left`/`right` down for the first `down_reads` samples.
    fn held_for(down_reads: usize, left: bool, right: bool) -> Arc<Self> {
        Arc::new(Self {
            left,
            right,
            down_reads,
            reads: AtomicUsize::new(0),
        })
    }

    /// A mouse that is held for the whole run.
    fn always_held(left: bool, right: bool) -> Arc<Self> {
        Self::held_for(usize::MAX, left, right)
    }

    fn state(&self) -> MouseState {
        let read = self.reads.fetch_add(1, Ordering::AcqRel);
        if read < self.down_reads {
            MouseState {
                left_down: self.left,
                right_down: self.right,
            }
        } else {
            MouseState::default()
        }
    }
}

/// A switch that turns itself off, so a test can disable a module between two clicks.
///
/// The click engines read their own switch once per tick and once per slice of the wait between
/// clicks, so "the AutoClicker was switched off while the next click was already scheduled" is a
/// count of reads rather than a clock reading: coupling a disable to a sleep would tie the test
/// to the sleeper's arithmetic.
struct ScriptedSwitch {
    /// The module this switch answers for. Every other id falls through to the sense's list, so
    /// a guard reading `hitselect` is unaffected.
    module: &'static str,
    /// How many reads report the module on.
    on_reads: usize,
    reads: AtomicUsize,
}

impl ScriptedSwitch {
    /// A switch that is on for the first `on_reads` reads of `module`, off after them.
    fn off_after(module: &'static str, on_reads: usize) -> Arc<Self> {
        Arc::new(Self {
            module,
            on_reads,
            reads: AtomicUsize::new(0),
        })
    }

    /// The answer for `module`, `None` for an id this switch does not speak for.
    fn answer(&self, module: &str) -> Option<bool> {
        if module != self.module {
            return None;
        }
        Some(self.reads.fetch_add(1, Ordering::AcqRel) < self.on_reads)
    }
}

impl StaticSense {
    fn new(state: Option<GameState>) -> Self {
        Self {
            snapshot: state.map(|state| {
                Arc::new(crate::app::StateSnapshot {
                    state: Arc::new(state),
                    at: Instant::now(),
                    generation: 0,
                })
            }),
            connected: true,
            injected: true,
            active: true,
            cursor_visible: false,
            modules: vec!["aimassist", "triggerbot", "pixelpartyassist"],
            fields: vec!["pixelpartyyawdelta"],
            framebuffer: Some((1600, 900)),
            rect: Some(client_rect()),
            switches: Vec::new(),
            configs: None,
            mouse: None,
            scripted_switch: None,
            snapshot_generation: 0,
            connection_generation: 0,
        }
    }

    /// Stamps the snapshot with one generation while reporting another as the live connection,
    /// modelling a frame left over from before a disconnect/reconnect transition.
    fn with_generation(mut self, snapshot_generation: u64, connection_generation: u64) -> Self {
        self.snapshot_generation = snapshot_generation;
        self.connection_generation = connection_generation;
        if let Some(snapshot) = self.snapshot.as_mut() {
            Arc::make_mut(snapshot).generation = snapshot_generation;
        }
        self
    }

    fn inactive(mut self) -> Self {
        self.active = false;
        self
    }

    fn with_cursor_visible(mut self) -> Self {
        self.cursor_visible = true;
        self
    }

    /// Answers [`LoopSense::module_enabled`] from `switches`, so only the named modules are on.
    fn with_switches(mut self, switches: &[&'static str]) -> Self {
        self.switches = switches.to_vec();
        self
    }

    /// A window that cannot report its client area, which is the transient case both container
    /// bodies have to wait out without forgetting their slot cooldowns.
    fn without_rect(mut self) -> Self {
        self.rect = None;
        self
    }
    /// Hands the bodies a live settings set instead of the one they were started with.
    fn with_configs(mut self, configs: super::ClickerLoopConfigs) -> Self {
        self.configs = Some(configs);
        self
    }

    /// Models a held button, so the click engines' hold gate has something to read.
    fn with_mouse(mut self, mouse: Arc<ScriptedMouse>) -> Self {
        self.mouse = Some(mouse);
        self
    }

    /// Models one module being switched off partway through the run.
    fn with_scripted_switch(mut self, switch: Arc<ScriptedSwitch>) -> Self {
        self.scripted_switch = Some(switch);
        self
    }
}

/// The client rect every fixture reports: the game window's area, 1:1 with the state's own
/// screen size so a mapped slot keeps the coordinates the bridge reported.
///
/// `WindowDetection.GetMinecraftClientRectOnScreen()` (`WindowDetection.cs:256-276`) is what the
/// two container bodies map a slot through, and 1600x900 is the `screenWidth`/`screenHeight`
/// these fixtures publish, which is why a slot's x/y arrives unmoved.
fn client_rect() -> crate::chest_stealer::ScreenRect {
    crate::chest_stealer::ScreenRect {
        left: 0,
        top: 0,
        right: SCREEN_WIDTH,
        bottom: SCREEN_HEIGHT,
    }
}

/// The GUI-scaled screen a container state reports, 1:1 with [`client_rect`].
const SCREEN_WIDTH: i32 = 1600;
/// Height of the same screen.
const SCREEN_HEIGHT: i32 = 900;

impl LoopSense for StaticSense {
    fn snapshot(&self) -> Option<Arc<crate::app::StateSnapshot>> {
        self.snapshot.clone()
    }
    fn snapshot_with_generation(&self) -> Option<(Arc<crate::app::StateSnapshot>, u64)> {
        self.snapshot
            .clone()
            .map(|snapshot| (snapshot, self.snapshot_generation))
    }
    fn connection_generation(&self) -> u64 {
        self.connection_generation
    }
    fn is_connected(&self) -> bool {
        self.connected
    }
    fn is_injected(&self) -> bool {
        self.injected
    }
    fn minecraft_active(&self) -> bool {
        self.active
    }
    fn cursor_visible(&self) -> bool {
        self.cursor_visible
    }
    fn supports_module(&self, module: &str) -> bool {
        self.modules.contains(&module)
    }
    fn supports_state_field(&self, field: &str) -> bool {
        self.fields.contains(&field)
    }
    fn framebuffer_size(&self) -> Option<(i32, i32)> {
        self.framebuffer
    }
    fn client_rect(&self) -> Option<crate::chest_stealer::ScreenRect> {
        self.rect
    }
    /// The switches this fixture models: only the named modules are on, and none is on until
    /// [`Self::with_switches`] names it.
    ///
    /// Said here rather than left to a trait default, because a body cannot tell a missing guard
    /// from a working one: this fixture used to answer "every switch on" for a set it was never
    /// given, which is the permissive default that lets a dead guard look alive.
    fn module_enabled(&self, module: &str) -> bool {
        if let Some(switch) = self.scripted_switch.as_ref() {
            if let Some(answer) = switch.answer(module) {
                return answer;
            }
        }
        self.switches.contains(&module)
    }
    fn loop_configs(&self) -> Option<super::ClickerLoopConfigs> {
        self.configs
    }
    fn physical_mouse(&self) -> MouseState {
        self.mouse
            .as_ref()
            .map_or_else(MouseState::default, |mouse| mouse.state())
    }
}

/// A sense that behaves like a live bridge: every read produces a snapshot stamped
/// with the current virtual instant, so freshness is always satisfied.
struct LiveSense {
    state: GameState,
    clock: Arc<VirtualClock>,
    /// The modules this bridge reports on; nothing is on until [`Self::with_switches`] says so,
    /// so a body's own guard has to be named rather than assumed.
    switches: Vec<&'static str>,
}

impl LiveSense {
    fn new(state: GameState, clock: &Arc<VirtualClock>) -> Self {
        Self {
            state,
            clock: Arc::clone(clock),
            switches: Vec::new(),
        }
    }

    /// The modules that are switched on.
    fn with_switches(mut self, switches: &[&'static str]) -> Self {
        self.switches = switches.to_vec();
        self
    }
}

impl LoopSense for LiveSense {
    fn snapshot(&self) -> Option<Arc<crate::app::StateSnapshot>> {
        Some(Arc::new(crate::app::StateSnapshot {
            state: Arc::new(self.state.clone()),
            at: self.clock.now(),
            generation: 0,
        }))
    }
    fn is_connected(&self) -> bool {
        true
    }
    fn is_injected(&self) -> bool {
        true
    }
    fn minecraft_active(&self) -> bool {
        true
    }
    fn cursor_visible(&self) -> bool {
        false
    }
    fn supports_module(&self, module: &str) -> bool {
        matches!(module, "aimassist" | "triggerbot" | "pixelpartyassist")
    }
    fn supports_state_field(&self, _field: &str) -> bool {
        true
    }
    fn framebuffer_size(&self) -> Option<(i32, i32)> {
        Some((1600, 900))
    }
    fn client_rect(&self) -> Option<crate::chest_stealer::ScreenRect> {
        Some(client_rect())
    }
    /// The bridge's switch table, which starts empty: these freshness tests name the one module
    /// they run, so a body that acted on a guard nobody set would fail rather than pass.
    fn module_enabled(&self, module: &str) -> bool {
        self.switches.contains(&module)
    }
    fn loop_configs(&self) -> Option<super::ClickerLoopConfigs> {
        None
    }
    fn physical_mouse(&self) -> MouseState {
        MouseState::default()
    }
}

#[derive(Default)]
struct CountingSink {
    clicks: AtomicUsize,
}

impl ClickSink for CountingSink {
    fn record_click(&self, _cps: f32, _left_button: bool) {
        let _ = self.clicks.fetch_add(1, Ordering::AcqRel);
    }
}

fn runtime(
    clock: &Arc<VirtualClock>,
    sleeper: Arc<dyn crate::clock::Sleeper>,
    seed: u64,
) -> LoopRuntime {
    LoopRuntime::new(clock.clone(), sleeper, Box::new(SplitMix64::new(seed)))
}

/// A timing state whose clock is never read: the tests use `Basic`, which is pure
/// RNG, so nothing here depends on real time.
/// Releases a gate and cancels its loop if the test panics, so a failed assertion
/// cannot leave a thread parked forever and turn a test failure into a hang.
struct GateGuard {
    gate: Arc<GateSleeper>,
    token: CancelToken,
}

impl GateGuard {
    fn new(gate: &Arc<GateSleeper>, token: CancelToken) -> Self {
        Self {
            gate: Arc::clone(gate),
            token,
        }
    }
}

impl Drop for GateGuard {
    fn drop(&mut self) {
        self.token.cancel();
        self.gate.release();
    }
}

fn timing() -> AdvancedClickTimingState {
    AdvancedClickTimingState::new(Arc::new(SystemClock), Box::new(SplitMix64::new(101)))
}

fn click_config(left: bool) -> super::click::ClickLoopConfig {
    super::click::ClickLoopConfig {
        mode: ClickRandomizationMode::Basic,
        min_cps: 10.0,
        max_cps: 10.0,
        ..if left {
            super::click::ClickLoopConfig::left()
        } else {
            super::click::ClickLoopConfig::right()
        }
    }
}

/// A state that lets the left click loop click immediately.
fn clicking_state() -> GameState {
    GameState {
        is_connected: true,
        in_world: true,
        health: 20.0,
        ..GameState::default()
    }
}

#[test]
fn a_started_loop_reports_running_and_joins_on_stop() {
    let clock = Arc::new(VirtualClock::new());
    let input = Arc::new(FakeInput::new());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .inactive();
    let sink = Arc::new(CountingSink::default());
    let loop_runtime = runtime(&clock, clock.clone(), 7);

    let input_for_loop = Arc::clone(&input);
    let sink_for_loop = Arc::clone(&sink);
    let mut handle = LoopHandle::spawn("click-lifecycle", loop_runtime, move |runtime| {
        let mut state = timing();
        super::click::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            sink_for_loop.as_ref(),
            &click_config(true),
            &mut state,
        );
    })
    .expect("thread starts");

    assert!(handle.is_running());
    handle.stop();
    assert!(!handle.is_running());
    assert!(handle.token().is_cancelled());
    // The window was never active, so nothing was injected.
    assert_eq!(input.call_count(), 0);
    assert_eq!(sink.clicks.load(Ordering::Acquire), 0);
}

#[test]
fn the_click_loop_injects_exactly_until_it_is_cancelled() {
    let clock = Arc::new(VirtualClock::new());
    let input = Arc::new(FakeInput::new());
    // Held, because the hold gate is not optional: a fixture that models no button no
    // longer clicks on its switch alone.
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::always_held(true, false));
    let sink = Arc::new(CountingSink::default());
    let loop_runtime = runtime(&clock, clock.clone(), 3);

    // Cancelling from inside the backend is the only coordination point, so the
    // count is exact rather than best-effort.
    let token = loop_runtime.token().clone();
    input.cancel_after_clicks(3, token.clone());

    let input_for_loop = Arc::clone(&input);
    let sink_for_loop = Arc::clone(&sink);
    let mut handle = LoopHandle::spawn("click-budget", loop_runtime, move |runtime| {
        let mut state = timing();
        super::click::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            sink_for_loop.as_ref(),
            &click_config(true),
            &mut state,
        );
    })
    .expect("thread starts");

    // The token is cancelled by the third click, so this wait ends exactly then. The
    // timeout is a safety net, not a schedule.
    assert!(
        token.wait_for(Duration::from_secs(10)),
        "loop did not self-cancel"
    );
    handle.stop();

    assert_eq!(input.click_count(), 3);
    assert_eq!(sink.clicks.load(Ordering::Acquire), 3);
    assert!(input
        .calls()
        .iter()
        .all(|call| matches!(call, InputCall::Click(MouseButton::Left))));
}

// ---------------------------------------------------------------------------
// The hold gate (`InputHooks.cs:565-585`, `:606-625`).
//
// The managed click stream was started by the mouse hook, not by the module switch:
// arming the AutoClicker only allowed the *next press* to start one
// (`Clicker.cs:462-470`). A body that clicks on its own switch alone clicks with nobody
// touching the mouse, which is what these pin.
// ---------------------------------------------------------------------------

/// Runs one click engine on the test thread with a virtual clock that cancels after `sleeps`.
fn run_click_engine(
    sense: &StaticSense,
    input: &Arc<FakeInput>,
    sink: &Arc<CountingSink>,
    left: bool,
    sleeps: u32,
    stream: Option<&crate::clicker::ClickStream>,
) {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), sleeps));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(0x51 + u64::from(left))),
    );
    sleeper.attach(loop_runtime.token().clone());

    let mut state = timing();
    super::click::run_with_stream(
        &loop_runtime,
        sense,
        input.as_ref(),
        sink.as_ref(),
        &click_config(left),
        &mut state,
        stream,
    );
}

#[test]
fn an_armed_clicker_does_not_click_until_the_button_is_held() {
    let input = Arc::new(FakeInput::new());
    let sink = Arc::new(CountingSink::default());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::held_for(0, true, false));

    // Three 8 ms polls of a loop that would otherwise click every 100 ms.
    run_click_engine(&sense, &input, &sink, true, 3, None);

    assert_eq!(
        input.click_count(),
        0,
        "the module is armed and the cursor is in the game, but nothing is held"
    );
    assert_eq!(sink.clicks.load(Ordering::Acquire), 0);
}

#[test]
fn a_press_starts_the_stream_and_the_release_cancels_the_click_already_scheduled() {
    let input = Arc::new(FakeInput::new());
    let sink = Arc::new(CountingSink::default());
    // Down for the press and for the first look at the wait, up from then on: exactly one click
    // lands, and the one the schedule had already placed at +100 ms never does.
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::held_for(2, true, false));

    run_click_engine(&sense, &input, &sink, true, 6, None);

    assert_eq!(
        input.click_count(),
        1,
        "one press is one click; the release cancelled the next one, as StopClicking cancelled \
         the managed Task.Delay"
    );
}

/// Switching the clicker off during the delay ends it, as `Disarm`'s `StopClicking` did.
///
/// `Clicker.Disarm` cancelled the running stream (`Clicker.cs:459`, `:516-524`), so the click
/// the 100 ms schedule had already placed never fired and the body stopped waiting at once. A
/// wait that only watched the button kept the body parked for the rest of the interval — at the
/// slowest cadence that is ten seconds of a module that is already off.
///
/// The two waits are distinguishable on the clock rather than by counting: the click wait slices
/// at `HOLD_POLL` (8 ms) and the module-off park at `CANCEL_SLICE` (25 ms).
#[test]
fn switching_the_clicker_off_during_the_delay_ends_the_wait() {
    let clock = Arc::new(VirtualClock::new());
    // Eight sleeps: the module-off park is `MODULE_OFF_POLL` (100 ms) in four slices, twice.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 8));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(167)),
    );
    sleeper.attach(loop_runtime.token().clone());

    // On for the one read the tick makes and off for every read after it: the AutoClicker
    // switched off between the click and the one the schedule had already placed.
    let sense = StaticSense::new(Some(clicking_state()))
        .with_mouse(ScriptedMouse::always_held(true, false))
        .with_scripted_switch(ScriptedSwitch::off_after(super::AUTOCLICKER_MODULE, 1));
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();

    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(true),
        &mut state,
    );

    assert_eq!(
        input.click_count(),
        1,
        "the click that was already due landed, and no more"
    );
    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(25); 8],
        "the wait ran its 8 ms schedule instead of ending on the switch"
    );
}

#[test]
fn the_second_button_never_starts_while_the_first_stream_owns_the_mouse() {
    let input = Arc::new(FakeInput::new());
    let sink = Arc::new(CountingSink::default());
    let stream = crate::clicker::ClickStream::new();
    assert!(
        stream.claim(true),
        "the left button is already held and streaming"
    );

    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::RIGHT_CLICK_MODULE])
        .with_mouse(ScriptedMouse::always_held(false, true));

    run_click_engine(&sense, &input, &sink, false, 3, Some(&stream));

    assert_eq!(
        input.click_count(),
        0,
        "`if (Activity != ClickerActivity.None) return;` — the right press is refused"
    );
    assert_eq!(
        stream.activity(),
        crate::clicker::ClickActivity::Left,
        "and the refused press did not take the mouse from the running stream"
    );
}

#[test]
fn a_released_stream_hands_the_mouse_to_the_other_button() {
    let stream = crate::clicker::ClickStream::new();
    assert!(stream.claim(true));
    // What `StreamHold` does on every path out of the left engine.
    stream.release(true);

    let input = Arc::new(FakeInput::new());
    let sink = Arc::new(CountingSink::default());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::RIGHT_CLICK_MODULE])
        .with_mouse(ScriptedMouse::always_held(false, true));

    run_click_engine(&sense, &input, &sink, false, 4, Some(&stream));

    assert_eq!(
        input.click_count(),
        1,
        "with the mouse free, the right press starts its own stream"
    );
    assert_eq!(
        stream.activity(),
        crate::clicker::ClickActivity::None,
        "and the engine gives it back when its body ends"
    );
}

#[test]
fn a_modelled_mouse_that_is_never_held_never_clicks_even_when_the_switch_flips_on() {
    // The shape of the reported bug, from the other side: the switch is on for the whole run,
    // the game is focused, and the engine still does nothing, because a stream needs a press.
    let input = Arc::new(FakeInput::new());
    let sink = Arc::new(CountingSink::default());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE, super::RIGHT_CLICK_MODULE])
        .with_mouse(ScriptedMouse::held_for(0, true, true));

    run_click_engine(&sense, &input, &sink, true, 4, None);
    run_click_engine(&sense, &input, &sink, false, 4, None);

    assert_eq!(input.click_count(), 0);
}

#[test]
fn the_right_click_engine_clicks_the_right_button() {
    let clock = Arc::new(VirtualClock::new());
    let input = Arc::new(FakeInput::new());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::RIGHT_CLICK_MODULE])
        .with_mouse(ScriptedMouse::always_held(false, true));
    let sink = Arc::new(CountingSink::default());
    let loop_runtime = runtime(&clock, clock.clone(), 9);
    let token = loop_runtime.token().clone();
    input.cancel_after_clicks(2, token.clone());

    let input_for_loop = Arc::clone(&input);
    let sink_for_loop = Arc::clone(&sink);
    let mut handle = LoopHandle::spawn("right-click", loop_runtime, move |runtime| {
        let mut state = timing();
        super::click::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            sink_for_loop.as_ref(),
            &click_config(false),
            &mut state,
        );
    })
    .expect("thread starts");

    assert!(
        token.wait_for(Duration::from_secs(10)),
        "loop did not self-cancel"
    );
    handle.stop();
    assert_eq!(input.click_count(), 2);
    assert!(input
        .calls()
        .iter()
        .all(|call| matches!(call, InputCall::Click(MouseButton::Right))));
}

/// The AutoClicker's own switch gates the left body, not the bundle's.
///
/// The state here is the one that produced the shipped bug: another loop-driving module is on,
/// so the bundle (and this body) exists, but the AutoClicker is off. `Clicker.StartClicking`
/// refused to start such a stream (`Clicker.cs:470-476`), so nothing may be clicked.
#[test]
fn the_click_body_parks_while_its_own_switch_is_off() {
    let clock = Arc::new(VirtualClock::new());
    // `MODULE_OFF_POLL` is 100 ms: four 25 ms slices, twice.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 8));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(151)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let sense = StaticSense::new(Some(clicking_state())).with_switches(&["aimassist"]);
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();

    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(true),
        &mut state,
    );

    assert!(token.is_cancelled());
    assert_eq!(input.click_count(), 0, "an off module must not click");
    assert_eq!(sink.clicks.load(Ordering::Acquire), 0);
    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(25); 8],
        "the body parks at MODULE_OFF_POLL instead of clicking"
    );
}

/// Each click engine answers to its own module id.
///
/// The two engines are one catalog pair, and a gate keyed on the wrong id would run the right
/// clicker whenever the left one was armed: `StartClicking(false)` checked
/// `RightClickEnabled` (`Clicker.cs:477-481`).
#[test]
fn the_right_click_body_does_not_run_on_the_left_modules_switch() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 4));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(157)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let sense = StaticSense::new(Some(clicking_state())).with_switches(&["autoclicker"]);
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();

    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(false),
        &mut state,
    );

    assert_eq!(input.click_count(), 0);
    assert_eq!(clock.gaps(), vec![Duration::from_millis(25); 4]);
}

/// The engine runs the settings the sense reports now, not the ones it was started with.
///
/// The state is a physical chest with the cursor visible, which the guard chain blocks unless
/// `ClickInChests` is on (`Clicker.cs:3145-3157`). The started config has it off, so a click can
/// only come from the live settings — which is the wiring that was missing: every clicker
/// setting a user changed in the GUI was ignored until the bundle restarted.
#[test]
fn the_click_body_reads_its_settings_live() {
    use aoko_protocol::state::ChestStealerState;

    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(163)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let mut state = clicking_state();
    state.chest_stealer_state = Some(ChestStealerState {
        ready: true,
        physical: true,
        ..ChestStealerState::default()
    });
    state.gui_open = true;
    state.screen_name = "GuiChest".to_owned();

    let mut live = click_config(true);
    live.guards.click_in_chests = true;
    let configs = super::ClickerLoopConfigs {
        left: live,
        ..super::ClickerLoopConfigs::defaults()
    };

    let sense = StaticSense::new(Some(state))
        .with_cursor_visible()
        .with_switches(&["autoclicker"])
        .with_configs(configs)
        .with_mouse(ScriptedMouse::always_held(true, false));
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state_timing = timing();

    // The starting config blocks chest clicks, so a click proves the live set was used.
    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(true),
        &mut state_timing,
    );

    assert_eq!(
        input.click_count(),
        1,
        "the live `ClickInChests` must reach the guard chain"
    );
}

/// `ClickInChests` and the Chest Stealer menu check are engine-agnostic in managed
/// (`Clicker.cs:3145-3157`, evaluated before the `leftButton` branch), so both engines have to
/// carry them. The right engine used to start with `ClickConfig::default()`, which is
/// `click_in_chests: false` — "Click in Chests" turned on left the right clicker blocked in
/// every chest GUI.
#[test]
fn both_click_engines_share_the_chest_menu_guards() {
    use aoko_protocol::profile::Profile;

    let mut profile = Profile::default();
    profile.click_in_chests = true;
    profile.right_click_only_block = true;

    let configs = super::ClickerLoopConfigs::from_profile(&profile, false);

    assert!(configs.left.guards.click_in_chests);
    assert!(
        configs.right.guards.click_in_chests,
        "the right engine clicks in chests too when the user allowed it"
    );
    assert_eq!(
        configs.left.guards.chest_stealer_menu_check, configs.right.guards.chest_stealer_menu_check,
        "one menu-check row, both engines"
    );
    assert!(configs.left.guards.chest_stealer_menu_check);
    // The two engine-specific terms stay where they belong.
    assert!(!configs.left.guards.right_click_only_block);
    assert!(configs.right.guards.right_click_only_block);
}

/// The Hit Select card is a module switch, so `EnabledFlag::HitSelect` is the only truth for it
/// between a save and the next load; the profile field this config is built from lags. A body
/// that trusted the config kept clicking through the target's hurt window with the module on.
#[test]
fn the_hit_select_switch_reaches_the_click_guard() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(167)),
    );
    sleeper.attach(loop_runtime.token().clone());

    // On target, still inside its invulnerability window: a click here is one the server drops.
    let mut state = clicking_state();
    state.looking_at_entity = true;
    state.looking_at_entity_hurt_time = 2;

    let sense = StaticSense::new(Some(state))
        .with_switches(&["autoclicker", "hitselect"])
        .with_configs(super::ClickerLoopConfigs::defaults())
        .with_mouse(ScriptedMouse::always_held(true, false));
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state_timing = timing();

    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(true),
        &mut state_timing,
    );

    assert_eq!(
        input.click_count(),
        0,
        "the live `hitselect` switch must reach the guard chain"
    );
}

#[test]
fn cancelling_mid_sleep_does_not_inject_another_click() {
    let clock = Arc::new(VirtualClock::new());
    let gate = Arc::new(GateSleeper::new());
    let input = Arc::new(FakeInput::new());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::always_held(true, false));
    let sink = Arc::new(CountingSink::default());
    let loop_runtime = runtime(&clock, gate.clone(), 5);
    let token = loop_runtime.token().clone();

    let input_for_loop = Arc::clone(&input);
    let sink_for_loop = Arc::clone(&sink);
    let mut handle = LoopHandle::spawn("click-mid-sleep", loop_runtime, move |runtime| {
        let mut state = timing();
        super::click::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            sink_for_loop.as_ref(),
            &click_config(true),
            &mut state,
        );
    })
    .expect("thread starts");

    // The loop clicked once and then parked inside the gate: the wait is provably
    // in progress, not "probably in progress".
    gate.wait_until_entered();
    let clicks_before = input.click_count();
    assert_eq!(clicks_before, 1);

    token.cancel();
    gate.release();
    handle.stop();

    assert_eq!(
        input.click_count(),
        clicks_before,
        "a cancel that lands during the wait must not be followed by another click"
    );
}

#[test]
fn stopping_a_blocked_loop_cancels_before_the_thread_joins() {
    let clock = Arc::new(VirtualClock::new());
    let gate = Arc::new(GateSleeper::new());
    let input = Arc::new(FakeInput::new());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::always_held(true, false));
    let sink = Arc::new(CountingSink::default());
    let loop_runtime = runtime(&clock, gate.clone(), 13);

    let input_for_loop = Arc::clone(&input);
    let sink_for_loop = Arc::clone(&sink);
    let handle = LoopHandle::spawn("click-blocked", loop_runtime, move |runtime| {
        let mut state = timing();
        super::click::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            sink_for_loop.as_ref(),
            &click_config(true),
            &mut state,
        );
    })
    .expect("thread starts");

    gate.wait_until_entered();
    let clicks_at_block = input.click_count();

    // `stop` joins, so it cannot run on the test thread while the gate is closed.
    // The channel makes "the token is already set" an ordering fact before the gate
    // opens, so the loop cannot slip another click in.
    let (tx, rx) = std::sync::mpsc::channel();
    let stopper = std::thread::spawn(move || {
        let token = handle.token().clone();
        token.cancel();
        tx.send(()).expect("receiver alive");
        let mut handle = handle;
        handle.stop();
        handle
    });

    rx.recv().expect("cancel reported");
    gate.release();
    let handle = stopper.join().expect("stopper thread");

    assert!(!handle.is_running(), "the handle must be joined after stop");
    assert!(handle.token().is_cancelled());
    assert_eq!(input.click_count(), clicks_at_block);
}

#[test]
fn a_dropped_handle_stops_its_loop() {
    let clock = Arc::new(VirtualClock::new());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .inactive();
    let input = Arc::new(FakeInput::new());
    let sink = Arc::new(CountingSink::default());
    let loop_runtime = runtime(&clock, clock.clone(), 23);
    let token = loop_runtime.token().clone();

    let handle = LoopHandle::spawn("click-drop", loop_runtime, move |runtime| {
        let mut state = timing();
        super::click::run(
            runtime,
            &sense,
            input.as_ref(),
            sink.as_ref(),
            &click_config(true),
            &mut state,
        );
    })
    .expect("thread starts");

    assert!(!token.is_cancelled());
    drop(handle);
    assert!(
        token.is_cancelled(),
        "dropping the handle must stop the loop rather than leak the thread"
    );
}

#[test]
fn a_stopped_loop_never_touches_the_backend_again() {
    let clock = Arc::new(VirtualClock::new());
    let gate = Arc::new(GateSleeper::new());
    let input = Arc::new(FakeInput::new());
    let sense = StaticSense::new(Some(clicking_state()))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::always_held(true, false));
    let sink = Arc::new(CountingSink::default());
    let loop_runtime = runtime(&clock, gate.clone(), 47);

    let input_for_loop = Arc::clone(&input);
    let sink_for_loop = Arc::clone(&sink);
    let mut handle = LoopHandle::spawn("click-quiet", loop_runtime, move |runtime| {
        let mut state = timing();
        super::click::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            sink_for_loop.as_ref(),
            &click_config(true),
            &mut state,
        );
    })
    .expect("thread starts");

    gate.wait_until_entered();
    gate.release();
    handle.stop();
    let after_stop = input.call_count();
    // The thread is joined, so a late tick is impossible; reading twice makes the
    // guarantee explicit.
    assert_eq!(input.call_count(), after_stop);
    assert!(!handle.is_running());
}

#[test]
fn the_click_loop_polls_at_one_hundred_milliseconds_while_not_connected() {
    let clock = Arc::new(VirtualClock::new());
    // 100 ms is four 25 ms slices, so the fourth sleep is the last.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 4));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(31)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();
    // Not connected *and* the OS cursor is visible: the only not-connected branch
    // that polls instead of clicking (`Clicker.cs:3175-3183`).
    let sense = StaticSense::new(None)
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_cursor_visible()
        .with_mouse(ScriptedMouse::always_held(true, false));
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();

    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(true),
        &mut state,
    );

    assert!(token.is_cancelled());
    assert_eq!(
        clock.gaps(),
        vec![
            Duration::from_millis(25),
            Duration::from_millis(25),
            Duration::from_millis(25),
            Duration::from_millis(25)
        ]
    );
    assert_eq!(input.call_count(), 0);
}

#[test]
fn the_triggerbot_polls_at_one_hundred_milliseconds_when_disabled() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 8));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(59)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();
    // `TriggerbotEnabled` off: an empty switch set, since the switch is the sense's now and
    // not a field of the settings (`Clicker.cs:2201` started and cancelled the loop on it).
    let sense = StaticSense::new(None).with_switches(&[]);
    let input = FakeInput::new();

    let config = super::triggerbot::TriggerbotConfig::default();

    super::triggerbot::run(&loop_runtime, &sense, &input, &config);

    assert!(token.is_cancelled());
    // `MODULE_OFF_POLL` is 100 ms, sliced into four 25 ms waits per tick.
    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(25); 8],
        "a disabled body parks rather than polling at the enabled cadence"
    );
    assert_eq!(input.call_count(), 0);
}

#[test]
fn the_triggerbot_stops_at_the_stale_state_poll() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(63)),
    );
    sleeper.attach(loop_runtime.token().clone());
    // A state that has been sitting since the clock's origin: far older than 35 ms
    // after the first slice.
    let sense = StaticSense::new(Some(clicking_state())).with_switches(&[super::TRIGGERBOT_MODULE]);
    let input = FakeInput::new();

    let config = super::triggerbot::TriggerbotConfig::default();

    super::triggerbot::run(&loop_runtime, &sense, &input, &config);
    assert_eq!(clock.gaps(), vec![Duration::from_millis(8)]);
    assert_eq!(input.call_count(), 0);
}

#[test]
fn the_aim_loop_never_moves_when_the_module_is_off() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 2));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(37)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let input = FakeInput::new();
    // `AimAssistEnabled` off. The body still exists — the bundle keeps seven threads alive —
    // so it has to park on its own switch instead of moving the crosshair.
    let sense = StaticSense::new(Some(aim_target_state())).with_switches(&[]);
    let mut controller = crate::aim_assist::AimAssistMotionController::new();

    super::aim::run(
        &loop_runtime,
        &sense,
        &input,
        &super::aim::AimLoopConfig {
            adaptive: None,
            targeting: Default::default(),
            params: crate::aim_assist::AimAssistParams {
                width: 1600,
                height: 900,
                game_fov: 70.0,
                aim_assist_fov: 30.0,
                range: 6.0,
                strength: 100,
            },
            // A licensed tick: without the switch this configuration does move.
            auto_left_clicking: true,
        },
        &mut controller,
    );

    assert_eq!(input.move_count(), 0);
    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(25); 2],
        "an off module parks at MODULE_OFF_POLL (100 ms, four 25 ms slices)"
    );
}

#[test]
fn the_aim_loop_uses_sixteen_milliseconds_while_a_gui_owns_the_cursor() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(61)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let mut state = clicking_state();
    state.gui_open = true;
    let sense = StaticSense::new(Some(state))
        .with_switches(&[super::AIM_ASSIST_MODULE])
        .with_cursor_visible();
    let input = FakeInput::new();
    let mut controller = crate::aim_assist::AimAssistMotionController::new();

    super::aim::run(
        &loop_runtime,
        &sense,
        &input,
        &super::aim::AimLoopConfig {
            adaptive: None,
            targeting: Default::default(),
            params: crate::aim_assist::AimAssistParams {
                width: 1600,
                height: 900,
                game_fov: 70.0,
                aim_assist_fov: 30.0,
                range: 6.0,
                strength: 50,
            },
            auto_left_clicking: true,
        },
        &mut controller,
    );

    assert_eq!(clock.gaps(), vec![Duration::from_millis(16)]);
    assert_eq!(input.move_count(), 0);
}

#[test]
fn adaptive_aim_learns_physical_corrections_without_learning_injected_moves() {
    fn run(learning: bool) -> Vec<InputCall> {
        let clock = Arc::new(VirtualClock::new());
        let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 20));
        let rt = LoopRuntime::new(
            clock.clone(),
            sleeper.clone(),
            Box::new(SplitMix64::new(67)),
        );
        sleeper.attach(rt.token().clone());
        let input = FakeInput::new();
        let mut samples = vec![(1, 0); 18];
        samples.push((-2, 0));
        samples.push((0, 0));
        input.set_motion(samples);
        let mut state = aim_target_state();
        state.entities[0].sy = 480.0;
        let sense =
            ScriptedSense::new(vec![state], &clock).with_switches(&[super::AIM_ASSIST_MODULE]);
        let mut config = aim_config(true);
        config.adaptive = Some(super::aim::AdaptiveSettings {
            remember: false,
            learning,
            influence: 100,
            vertical: 0,
        });
        super::aim::run(
            &rt,
            &sense,
            &input,
            &config,
            &mut crate::aim_assist::AimAssistMotionController::new(),
        );
        input.calls()
    }
    let learned = run(true);
    let frozen = run(false);
    assert_eq!(
        learned.len(),
        19,
        "manual reversal suppresses the entire step"
    );
    let (Some(InputCall::Move(learned_x, 0)), Some(InputCall::Move(frozen_x, 0))) =
        (learned.last(), frozen.last())
    else {
        panic!("expected final aim moves, got {learned:?} vs {frozen:?}");
    };
    assert!(
        learned_x < frozen_x,
        "learned pace ({learned_x}) should stay below frozen standard step ({frozen_x})"
    );
}

#[test]
fn adaptive_aim_does_not_suppress_assist_before_samples_exist() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let rt = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(109)),
    );
    sleeper.attach(rt.token().clone());
    let input = FakeInput::new();
    input.set_motion(vec![(3, 0)]);
    let sense =
        LiveSense::new(aim_target_state(), &clock).with_switches(&[super::AIM_ASSIST_MODULE]);
    let mut config = aim_config(true);
    config.adaptive = Some(super::aim::AdaptiveSettings {
        remember: false,
        learning: true,
        influence: 100,
        vertical: 0,
    });
    super::aim::run(
        &rt,
        &sense,
        &input,
        &config,
        &mut crate::aim_assist::AimAssistMotionController::new(),
    );
    assert_eq!(
        input.calls(),
        vec![InputCall::Move(2, 0)],
        "the first adaptive tick has no observations yet, so manual motion must not reduce the standard step"
    );
}

#[test]
fn standard_aim_scales_with_elapsed_time_without_adaptive() {
    struct SpacedSleeper {
        clock: Arc<VirtualClock>,
        remaining: AtomicUsize,
        step: Duration,
        token: parking_lot::Mutex<Option<CancelToken>>,
    }
    impl crate::clock::Sleeper for SpacedSleeper {
        fn sleep_until(&self, _deadline: Instant) {
            self.clock.advance(self.step);
            if self.remaining.fetch_sub(1, Ordering::AcqRel) == 1 {
                if let Some(token) = self.token.lock().as_ref() {
                    token.cancel();
                }
            }
        }
    }

    fn run(step_ms: u64, ticks: usize) -> Vec<i32> {
        let clock = Arc::new(VirtualClock::new());
        let sleeper = Arc::new(SpacedSleeper {
            clock: clock.clone(),
            remaining: AtomicUsize::new(ticks),
            step: Duration::from_millis(step_ms),
            token: parking_lot::Mutex::new(None),
        });
        let rt = LoopRuntime::new(
            clock.clone(),
            sleeper.clone(),
            Box::new(SplitMix64::new(117)),
        );
        *sleeper.token.lock() = Some(rt.token().clone());
        let input = FakeInput::new();
        let mut state = aim_target_state();
        state.entities[0].sx = 1100.0;
        let sense = LiveSense::new(state, &clock).with_switches(&[super::AIM_ASSIST_MODULE]);
        let mut config = aim_config(true);
        config.params.aim_assist_fov = 120.0;
        config.adaptive = None;
        super::aim::run(
            &rt,
            &sense,
            &input,
            &config,
            &mut crate::aim_assist::AimAssistMotionController::new(),
        );
        input
            .calls()
            .into_iter()
            .filter_map(|call| match call {
                InputCall::Move(dx, _) => Some(dx),
                _ => None,
            })
            .collect()
    }

    let fast = run(8, 20);
    let slow = run(16, 10);
    let fast_total: i32 = fast.iter().sum();
    let slow_total: i32 = slow.iter().sum();
    assert!(
        slow.last().copied().unwrap_or(0) > fast.last().copied().unwrap_or(0),
        "16 ms ticks must emit larger per-tick steps than 8 ms ticks: slow={slow:?} fast={fast:?}"
    );
    // Tick 1 uses DEFAULT_DT_S (8 ms) before a previous timestamp exists, so
    // `slow` integrates 152 ms (8 + 9*16) while `fast` integrates 160 ms (20*8).
    assert!(
        (slow_total - fast_total).abs() <= 20,
        "total motion over ~160 ms should match regardless of tick spacing: slow={slow_total} fast={fast_total}"
    );
}

/// Counts when a test reader's closure is dropped.
struct ReaderToken(Arc<AtomicUsize>);

impl Drop for ReaderToken {
    fn drop(&mut self) {
        self.0.fetch_add(1, Ordering::AcqRel);
    }
}

/// An [`InputBackend`] whose physical-motion reader and hold state are scripted, so
/// the test can observe reader creation/drop and queue stale raw samples across ticks.
struct MotionReaderInput {
    motion: Arc<parking_lot::Mutex<std::collections::VecDeque<(i32, i32)>>>,
    holds: parking_lot::Mutex<std::collections::VecDeque<bool>>,
    reader_opens: AtomicUsize,
    reader_drops: Arc<AtomicUsize>,
    moves: parking_lot::Mutex<Vec<(i32, i32)>>,
    left_down: AtomicBool,
}

impl MotionReaderInput {
    fn new(
        samples: impl IntoIterator<Item = (i32, i32)>,
        holds: impl IntoIterator<Item = bool>,
    ) -> Self {
        Self {
            motion: Arc::new(parking_lot::Mutex::new(samples.into_iter().collect())),
            holds: parking_lot::Mutex::new(holds.into_iter().collect()),
            reader_opens: AtomicUsize::new(0),
            reader_drops: Arc::new(AtomicUsize::new(0)),
            moves: parking_lot::Mutex::new(Vec::new()),
            left_down: AtomicBool::new(false),
        }
    }

    fn next_held(&self) -> bool {
        let mut holds = self.holds.lock();
        let held = if holds.len() > 1 {
            holds.pop_front().unwrap_or(false)
        } else {
            holds.front().copied().unwrap_or(false)
        };
        self.left_down.store(held, Ordering::Release);
        held
    }
}

impl InputBackend for MotionReaderInput {
    fn physical_motion_reader(&self) -> Option<Box<dyn FnMut() -> (i32, i32) + '_>> {
        self.reader_opens.fetch_add(1, Ordering::AcqRel);
        let motion = Arc::clone(&self.motion);
        let token = ReaderToken(Arc::clone(&self.reader_drops));
        Some(Box::new(move || {
            let _keep_alive = &token;
            motion.lock().pop_front().unwrap_or_default()
        }))
    }

    fn probe_mouse_state(&self) -> Option<MouseState> {
        let left_down = self.next_held();
        Some(MouseState {
            left_down,
            right_down: false,
        })
    }

    fn probe_key_state(&self, _key: Key) -> Option<bool> {
        Some(false)
    }

    fn mouse_state(&self) -> MouseState {
        MouseState {
            left_down: self.left_down.load(Ordering::Acquire),
            right_down: false,
        }
    }

    fn key_state(&self, _key: Key) -> bool {
        false
    }

    fn click(&self, _button: MouseButton) -> Result<(), aoko_platform::PlatformError> {
        Ok(())
    }

    fn move_relative(&self, dx: i32, dy: i32) -> Result<(), aoko_platform::PlatformError> {
        self.moves.lock().push((dx, dy));
        Ok(())
    }

    fn key_press(&self, _key: Key) -> Result<(), aoko_platform::PlatformError> {
        Ok(())
    }

    fn poll_events(
        &self,
        _out: &mut Vec<aoko_platform::InputEvent>,
    ) -> Result<(), aoko_platform::PlatformError> {
        Ok(())
    }
}

#[test]
fn adaptive_aim_keeps_its_reader_on_interrupt_and_discards_stale_motion() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 3));
    let rt = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(113)),
    );
    sleeper.attach(rt.token().clone());
    let input = MotionReaderInput::new([(0, 0), (500, 0), (0, 0)], [true, false, true]);
    let sense =
        LiveSense::new(aim_target_state(), &clock).with_switches(&[super::AIM_ASSIST_MODULE]);
    let mut config = aim_config(false);
    config.adaptive = Some(super::aim::AdaptiveSettings {
        remember: false,
        learning: true,
        influence: 100,
        vertical: 0,
    });
    super::aim::run(
        &rt,
        &sense,
        &input,
        &config,
        &mut crate::aim_assist::AimAssistMotionController::new(),
    );
    assert_eq!(
        input.reader_opens.load(Ordering::Acquire),
        1,
        "releasing the button must not recreate the raw-input reader while adaptive stays enabled"
    );
    assert_eq!(
        *input.moves.lock(),
        vec![(2, 0), (2, 0)],
        "the interrupt must drain the stale (500, 0) sample instead of suppressing the next shot"
    );
    assert_eq!(
        input.reader_drops.load(Ordering::Acquire),
        1,
        "the reader drops when the adaptive session ends"
    );
}

#[test]
fn aim_consumes_a_bridge_frame_only_once() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 8));
    let rt = LoopRuntime::new(clock, sleeper.clone(), Box::new(SplitMix64::new(67)));
    sleeper.attach(rt.token().clone());
    let input = FakeInput::new();
    let sense =
        StaticSense::new(Some(aim_target_state())).with_switches(&[super::AIM_ASSIST_MODULE]);
    super::aim::run(
        &rt,
        &sense,
        &input,
        &aim_config(true),
        &mut crate::aim_assist::AimAssistMotionController::new(),
    );
    assert_eq!(input.move_count(), 1);
}

#[test]
fn the_aim_loop_injects_a_move_and_ticks_eight_milliseconds() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(67)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let mut state = clicking_state();
    state.viewport_width = 1600;
    state.viewport_height = 900;
    state.fov = 70.0;
    state.entities = vec![EntityInfo {
        sx: 900.0,
        sy: 450.0,
        dist: 3.0,
        name: "Target".to_owned(),
        ..EntityInfo::default()
    }];
    let sense = StaticSense::new(Some(state)).with_switches(&[super::AIM_ASSIST_MODULE]);
    let input = FakeInput::new();
    input.set_left_down(true);
    let mut controller = crate::aim_assist::AimAssistMotionController::new();

    super::aim::run(
        &loop_runtime,
        &sense,
        &input,
        &super::aim::AimLoopConfig {
            adaptive: None,
            targeting: Default::default(),
            params: crate::aim_assist::AimAssistParams {
                width: 1600,
                height: 900,
                game_fov: 70.0,
                aim_assist_fov: 30.0,
                range: 6.0,
                strength: 100,
            },
            auto_left_clicking: false,
        },
        &mut controller,
    );

    assert!(
        input.move_count() >= 1,
        "expected an aim move, got {:?}",
        input.calls()
    );
    assert_eq!(clock.gaps(), vec![Duration::from_millis(8)]);
}

#[test]
fn the_triggerbot_never_clicks_when_it_is_not_enabled() {
    let clock = Arc::new(VirtualClock::new());
    let gate = Arc::new(GateSleeper::new());
    let input = Arc::new(FakeInput::new());
    // `TriggerbotEnabled` off: the switch is the sense's, see `TriggerbotConfig`.
    let sense = StaticSense::new(Some(clicking_state())).with_switches(&[]);
    let loop_runtime = runtime(&clock, gate.clone(), 41);

    let input_for_loop = Arc::clone(&input);
    let mut handle = LoopHandle::spawn("triggerbot-off", loop_runtime, move |runtime| {
        super::triggerbot::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            &super::triggerbot::TriggerbotConfig::default(),
        );
    })
    .expect("thread starts");

    gate.wait_until_entered();
    input.clear();
    // Release before joining: `stop` joins, and the loop is parked inside the gate.
    gate.release();
    handle.stop();
    assert_eq!(input.call_count(), 0);
}

#[test]
fn the_triggerbot_clicks_once_the_reaction_and_cooldown_are_ready() {
    let clock = Arc::new(VirtualClock::new());
    // The first tick arms the target, the reaction is at most 220 ms, and the tick
    // is 4 ms: 120 ticks is past the deadline without depending on the draw.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 120));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(71)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let mut state = clicking_state();
    state.viewport_width = 1600;
    state.viewport_height = 900;
    state.attack_cooldown = 1.0;
    state.attack_cooldown_per_tick = 0.05;
    state.looking_at_entity = true;
    // `CanAttackTargetNow` requires a live entity even when the bridge already
    // reports the crosshair as on a target (`Clicker.cs:2988-2990`).
    state.entities = vec![EntityInfo {
        sx: 800.0,
        sy: 450.0,
        dist: 3.0,
        hp: 20.0,
        ..EntityInfo::default()
    }];
    // A live bridge keeps the state fresh; a frozen snapshot would age out after
    // 35 ms and the loop would never reach the reaction deadline.
    let sense = LiveSense::new(state, &clock).with_switches(&[super::TRIGGERBOT_MODULE]);
    let input = FakeInput::new();
    input.set_left_down(true);

    super::triggerbot::run(
        &loop_runtime,
        &sense,
        &input,
        &super::triggerbot::TriggerbotConfig {
            require_click: true,
            only_crosshair: true,
            only_if_can_attack: true,
            cooldown_threshold: 90,
            hit_chance: 100,
            break_blocks_enabled: false,
            ..super::triggerbot::TriggerbotConfig::default()
        },
    );

    assert!(token.is_cancelled());
    // A 90 % cooldown threshold with 0.05 s per tick means a 900 ms minimum
    // interval, so 480 ms of ticks admits exactly one click.
    assert_eq!(input.click_count(), 1, "one click per armed target");
    assert!(input
        .calls()
        .iter()
        .all(|call| matches!(call, InputCall::Click(MouseButton::Left))));
}

/// A [`LoopSense`] whose state advances one entry per `snapshot()` call.
///
/// The triggerbot calls `snapshot()` exactly once per iteration, so a list of
/// states is a tick-by-tick script: "the crit window is shut for N ticks, then
/// open". That is what makes the no-reaction-reset rule assertable at the wiring
/// level instead of by calling the predicate.
struct ScriptedSense {
    states: Vec<GameState>,
    index: AtomicUsize,
    clock: Arc<VirtualClock>,
    switches: Vec<&'static str>,
}

impl ScriptedSense {
    fn new(states: Vec<GameState>, clock: &Arc<VirtualClock>) -> Self {
        assert!(!states.is_empty(), "a script needs at least one tick");
        Self {
            states,
            index: AtomicUsize::new(0),
            clock: Arc::clone(clock),
            switches: Vec::new(),
        }
    }

    fn with_switches(mut self, switches: &[&'static str]) -> Self {
        self.switches = switches.to_vec();
        self
    }
}

impl LoopSense for ScriptedSense {
    fn snapshot(&self) -> Option<Arc<crate::app::StateSnapshot>> {
        let taken = self.index.fetch_add(1, Ordering::AcqRel);
        let state = self.states[taken.min(self.states.len() - 1)].clone();
        Some(Arc::new(crate::app::StateSnapshot {
            state: Arc::new(state),
            at: self.clock.now(),
            generation: 0,
        }))
    }
    fn is_connected(&self) -> bool {
        true
    }
    fn is_injected(&self) -> bool {
        true
    }
    fn minecraft_active(&self) -> bool {
        true
    }
    fn cursor_visible(&self) -> bool {
        false
    }
    fn supports_module(&self, module: &str) -> bool {
        matches!(module, super::TRIGGERBOT_MODULE | super::AIM_ASSIST_MODULE)
    }
    fn supports_state_field(&self, _field: &str) -> bool {
        true
    }
    fn framebuffer_size(&self) -> Option<(i32, i32)> {
        Some((1600, 900))
    }
    fn client_rect(&self) -> Option<crate::chest_stealer::ScreenRect> {
        Some(client_rect())
    }
    fn module_enabled(&self, module: &str) -> bool {
        self.switches.contains(&module)
    }
    fn loop_configs(&self) -> Option<super::ClickerLoopConfigs> {
        None
    }
    fn physical_mouse(&self) -> MouseState {
        MouseState::default()
    }
}

/// Runs the triggerbot over `horizon` polls against one fixed state and reports how
/// many clicks it made and how many polls it took.
fn triggerbot_run(
    state: GameState,
    config: super::triggerbot::TriggerbotConfig,
    horizon: u32,
    seed: u64,
) -> (u32, u32) {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), horizon));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(seed)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let sense = LiveSense::new(state, &clock).with_switches(&[super::TRIGGERBOT_MODULE]);
    let input = FakeInput::new();
    input.set_left_down(true);
    super::triggerbot::run(&loop_runtime, &sense, &input, &config);
    (input.click_count() as u32, sleeper.sleeps() as u32)
}

/// Runs the triggerbot over a scripted list of states, one per poll.
fn triggerbot_run_scripted(
    states: Vec<GameState>,
    config: super::triggerbot::TriggerbotConfig,
    seed: u64,
) -> u32 {
    let horizon = states.len() as u32;
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), horizon));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(seed)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let sense = ScriptedSense::new(states, &clock).with_switches(&[super::TRIGGERBOT_MODULE]);
    let input = FakeInput::new();
    input.set_left_down(true);
    super::triggerbot::run(&loop_runtime, &sense, &input, &config);
    input.click_count() as u32
}

/// The v2 triggerbot configuration with the four new settings spelled out, so a
/// test that is about a v2 behavior names it.
fn triggerbot_v2_config(
    cooldown_aware: bool,
    min_cooldown_scale: i32,
    only_crit: bool,
    reaction_jitter_ms: i32,
) -> super::triggerbot::TriggerbotConfig {
    super::triggerbot::TriggerbotConfig {
        cooldown_aware,
        min_cooldown_scale,
        only_crit,
        reaction_jitter_ms,
        ..triggerbot_config(true)
    }
}

#[test]
fn the_triggerbot_reads_one_snapshot_per_poll() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(71)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let sense = ScriptedSense::new(vec![triggerbot_target_state(); 4], &clock)
        .with_switches(&[super::TRIGGERBOT_MODULE]);
    let input = FakeInput::new();
    input.set_left_down(true);

    super::triggerbot::run(&loop_runtime, &sense, &input, &triggerbot_config(true));

    assert_eq!(
        sense.index.load(Ordering::Acquire),
        1,
        "age and fields must come from one snapshot read per poll"
    );
}

#[test]
fn the_crit_gate_sees_fields_updated_by_a_partial_state_patch() {
    // The modern bridge emits the crit fields on its 5 ms fast patch. Before
    // the merger applied them, the loop saw them only on the 25 ms full frame,
    // so a shorter crit window could be missed entirely.
    let mut state = triggerbot_target_state();
    state.fall_distance = 0.0;
    state.on_ground = true;
    let patch = serde_json::json!({"partial": true, "fallDistance": 1.5, "onGround": false});
    aoko_protocol::state_patch::apply_into(&mut state, patch.as_object().expect("patch object"));
    let crit = triggerbot_v2_config(false, 90, true, 0);
    let clicks = triggerbot_run_scripted(vec![state; 90], crit, 71);
    assert!(
        clicks >= 1,
        "a fast patch opening the crit window must let the triggerbot fire"
    );
}

#[test]
fn the_triggerbot_yields_the_attack_resource_to_kill_aura() {
    // Same fixture, same seed, same horizon; only the bridge's KillAura snapshot moves.
    // Both modules emit a left click, so one of them has to stand down.
    let (free_clicks, _) =
        triggerbot_run(triggerbot_target_state(), triggerbot_config(true), 120, 71);
    assert!(
        free_clicks >= 1,
        "the fixture is one the triggerbot fires on"
    );

    let mut engaged = triggerbot_target_state();
    engaged.kill_aura_has_target = true;
    let (yielded_clicks, _) = triggerbot_run(engaged, triggerbot_config(true), 120, 71);
    assert_eq!(
        yielded_clicks, 0,
        "Kill Aura owns the attack resource while it has a target"
    );

    let mut blocking = triggerbot_target_state();
    blocking.kill_aura_blocking = true;
    let (blocked_clicks, _) = triggerbot_run(blocking, triggerbot_config(true), 120, 71);
    assert_eq!(
        blocked_clicks, 0,
        "Kill Aura auto-block keeps Triggerbot from attacking into the use-animation tick"
    );

    let mut placing = triggerbot_target_state();
    placing.block_in_active = true;
    let (placing_clicks, _) = triggerbot_run(placing, triggerbot_config(true), 120, 71);
    assert_eq!(
        placing_clicks, 0,
        "Block In owns the hand while a cover transaction is active"
    );
}

#[test]
fn the_crit_gate_fires_inside_the_window_and_holds_fire_outside_it() {
    let mut open = triggerbot_target_state();
    open.fall_distance = 1.5;
    open.on_ground = false;

    // The window never opens: ninety polls is 720 ms, far past any reaction draw.
    let mut shut = triggerbot_target_state();
    shut.fall_distance = 0.0;
    shut.on_ground = true;
    assert_eq!(
        triggerbot_run_scripted(vec![shut; 90], triggerbot_v2_config(false, 90, true, 0), 71),
        0,
        "a closed crit window never fires"
    );

    // The window is open from the first poll.
    assert!(
        triggerbot_run_scripted(vec![open; 90], triggerbot_v2_config(false, 90, true, 0), 71) >= 1,
        "an open crit window fires"
    );
}

#[test]
fn the_crit_gate_does_not_restart_the_reaction_timer() {
    // The trick is the horizon. The window stays shut for 71 polls (568 ms at the
    // 8 ms no-target cadence) and opens on the 72nd. By then the 45..=220 ms
    // reaction armed on the first poll has long since elapsed, so an implementation
    // that leaves the timer alone fires on that very poll.
    //
    // A crit gate that reset `had_target` would re-arm the reaction and need at
    // least another 45 ms - six more polls - which this horizon does not have. So a
    // single click is proof the timer was not restarted, and the assertion cannot
    // pass by accident.
    let mut shut = triggerbot_target_state();
    shut.fall_distance = 0.0;
    shut.on_ground = true;
    let mut open = triggerbot_target_state();
    open.fall_distance = 1.5;
    open.on_ground = false;

    let mut script = vec![shut; 71];
    script.push(open);

    assert_eq!(
        triggerbot_run_scripted(script, triggerbot_v2_config(false, 90, true, 0), 71),
        1,
        "the crit gate must not re-elapse the reaction window"
    );
}

#[test]
fn the_crit_gate_holds_fire_below_the_attack_strength_floor() {
    // Falling and off the ground is not enough: the server only crits above 90 %
    // attack strength, so a gate that ignores the cooldown fires non-crits on
    // exactly the ticks the user asked it to avoid.
    let mut weak = triggerbot_target_state();
    weak.fall_distance = 1.5;
    weak.on_ground = false;
    weak.attack_cooldown = 0.90;
    assert_eq!(
        triggerbot_run_scripted(vec![weak; 90], triggerbot_v2_config(false, 10, true, 0), 71),
        0,
        "0.90 attack strength is below the vanilla crit floor"
    );

    // The floor is 91 %, not "always shut".
    let mut strong = triggerbot_target_state();
    strong.fall_distance = 1.5;
    strong.on_ground = false;
    strong.attack_cooldown = 0.91;
    assert!(
        triggerbot_run_scripted(
            vec![strong; 90],
            triggerbot_v2_config(false, 10, true, 0),
            71
        ) >= 1,
        "0.91 attack strength opens the crit window"
    );
}

#[test]
fn the_cooldown_aware_gate_holds_fire_below_the_minimum_scale() {
    // Attack strength 0.50 with a 40 % threshold: the four managed gates are all
    // happy, so the legacy configuration fires.
    let mut state = triggerbot_target_state();
    state.attack_cooldown = 0.50;
    state.attack_cooldown_per_tick = 0.05;
    let legacy = super::triggerbot::TriggerbotConfig {
        cooldown_threshold: 40,
        ..triggerbot_config(true)
    };
    let (legacy_clicks, _) = triggerbot_run(state.clone(), legacy, 120, 71);
    assert!(
        legacy_clicks >= 1,
        "the fixture is one the legacy gates fire on"
    );

    // A 90 % minimum blocks 0.50 outright.
    let blocked = super::triggerbot::TriggerbotConfig {
        cooldown_threshold: 40,
        ..triggerbot_v2_config(true, 90, false, 0)
    };
    assert_eq!(
        triggerbot_run(state.clone(), blocked, 120, 71).0,
        0,
        "0.50 attack strength is below a 90 % minimum"
    );

    // A 40 % minimum is exactly what 0.50 satisfies, so the gate is reading the
    // setting rather than a constant.
    let allowed = super::triggerbot::TriggerbotConfig {
        cooldown_threshold: 40,
        ..triggerbot_v2_config(true, 40, false, 0)
    };
    assert!(
        triggerbot_run(state, allowed, 120, 71).0 >= 1,
        "0.50 attack strength meets a 40 % minimum"
    );
}

#[test]
fn the_reaction_jitter_only_ever_defers_the_first_shot() {
    // The jitter widens the reaction draw and nothing else, so the monotone
    // invariant holds at every horizon: a jittered run never fires more often than
    // the plain one.
    for horizon in [4_u32, 6, 8, 12, 20, 40] {
        let (plain, _) = triggerbot_run(
            triggerbot_target_state(),
            triggerbot_config(true),
            horizon,
            71,
        );
        let (jittered, _) = triggerbot_run(
            triggerbot_target_state(),
            triggerbot_v2_config(false, 90, false, 250),
            horizon,
            71,
        );
        assert!(
            jittered <= plain,
            "jitter must not make the triggerbot quicker (horizon {horizon}): \
             plain {plain} jittered {jittered}"
        );
    }

    // And it is not a no-op. Forty polls is 160 ms at the 4 ms steady cadence: with a
    // 90 % threshold the plain reaction band is 45..=112 ms, so every seed clicks
    // exactly once. Adding a draw of up to 250 ms to it can push the first shot past
    // the horizon, and across eight seeds it must - otherwise the setting would be
    // dead.
    let mut jittered_total = 0;
    let mut deferred_at_least_once = false;
    for seed in 1_u64..=8 {
        let (plain, _) =
            triggerbot_run(triggerbot_target_state(), triggerbot_config(true), 40, seed);
        assert_eq!(plain, 1, "160 ms clears the plain reaction (seed {seed})");

        let (jittered, _) = triggerbot_run(
            triggerbot_target_state(),
            triggerbot_v2_config(false, 90, false, 250),
            40,
            seed,
        );
        jittered_total += jittered;
        deferred_at_least_once |= jittered == 0;
    }
    assert!(
        deferred_at_least_once,
        "a 250 ms jitter draw must defer at least one of eight seeds past 160 ms"
    );
    assert!(
        jittered_total <= 8,
        "and it can never fire more often than the plain run"
    );
}

#[test]
fn pixel_party_treats_chat_as_a_text_input_screen() {
    assert!(super::pixel_party::screen_owns_text_input(
        "net.minecraft.client.gui.screens.ChatScreen"
    ));
    assert!(super::pixel_party::screen_owns_text_input("GuiChat"));
    assert!(!super::pixel_party::screen_owns_text_input(
        "net.minecraft.client.gui.screens.inventory.InventoryScreen"
    ));
}

#[test]
fn the_pixel_party_loop_releases_its_keys_when_cancelled() {
    let clock = Arc::new(VirtualClock::new());
    let gate = Arc::new(GateSleeper::new());
    let input = Arc::new(FakeInput::new());
    let state = GameState {
        is_connected: true,
        in_world: true,
        pixel_party_target_found: true,
        pixel_party_target_dist: 8.0,
        pixel_party_yaw_delta: 5.0,
        ..GameState::default()
    };
    let sense = StaticSense::new(Some(state)).with_switches(&[super::PIXEL_PARTY_MODULE]);

    let loop_runtime = runtime(&clock, gate.clone(), 43);
    let token = loop_runtime.token().clone();
    let input_for_loop = Arc::clone(&input);
    let handle = LoopHandle::spawn("pixel-party", loop_runtime, move |runtime| {
        let mut keys = super::pixel_party::WalkKeys::default();
        super::pixel_party::run(
            runtime,
            &sense,
            input_for_loop.as_ref(),
            &super::pixel_party::PixelPartyConfig {
                auto_look: true,
                auto_walk: true,
            },
            &mut keys,
        );
    })
    .expect("thread starts");

    let _guard = GateGuard::new(&gate, token.clone());
    gate.wait_until_entered();
    let calls = input.calls();
    assert!(
        calls
            .iter()
            .any(|call| matches!(call, InputCall::KeyDown(Key::Char('w')))),
        "forward should be held while a distant target is in the walk cone: {calls:?}"
    );

    // `stop` joins, so it runs beside the gate: cancel first, prove it through the
    // channel, release the gate, and only then let the join complete.
    let (tx, rx) = std::sync::mpsc::channel();
    let stopper = std::thread::spawn(move || {
        handle.token().cancel();
        tx.send(()).expect("receiver alive");
        let mut handle = handle;
        handle.stop();
        handle
    });
    rx.recv().expect("cancel reported");
    gate.release();
    let handle = stopper.join().expect("stopper thread");
    assert!(!handle.is_running());

    let calls = input.calls();
    assert!(
        calls
            .iter()
            .any(|call| matches!(call, InputCall::KeyUp(Key::Char('w')))),
        "the loop must release forward on the way out: {calls:?}"
    );
    assert!(!super::pixel_party::WalkKeys::default().any_held());
}

#[test]
fn every_body_starts_on_its_own_thread_and_stops_together() {
    let clock = Arc::new(VirtualClock::new());
    let sense: Arc<dyn LoopSense> = Arc::new(
        StaticSense::new(Some(clicking_state()))
            .with_switches(&[super::AUTOCLICKER_MODULE])
            .inactive(),
    );
    let fake = Arc::new(FakeInput::new());
    let input: Arc<dyn InputBackend> = Arc::clone(&fake) as Arc<dyn InputBackend>;
    let sink: Arc<dyn ClickSink> = Arc::new(CountingSink::default());

    let make_runtime = {
        let clock = Arc::clone(&clock);
        move |seed: u64| {
            LoopRuntime::new(
                clock.clone(),
                clock.clone(),
                Box::new(SplitMix64::new(0x1000 + seed)),
            )
        }
    };

    let mut loops = super::ClickerLoops::start(sense, Arc::clone(&input), sink, make_runtime)
        .expect("all seven bodies start");

    assert_eq!(
        loops.names(),
        vec![
            "click-left",
            "click-right",
            "aim-assist",
            "pixel-party",
            "triggerbot",
            "chest-stealer",
            "refill"
        ]
    );
    assert_eq!(loops.running(), 7);

    loops.stop();
    assert_eq!(loops.running(), 0);
    // The window was never active, so no body injected anything.
    assert_eq!(fake.call_count(), 0);

    // Stop is idempotent and dropping afterwards is harmless.
    loops.stop();
    drop(loops);
}

// ---------------------------------------------------------------------------
// The not-connected branch (`Clicker.cs:3175-3183`).
//
// A missing snapshot is *not* "do nothing": managed falls through to the click
// logic when the cursor is hidden, which is what keeps standalone clicking alive.
// ---------------------------------------------------------------------------

#[test]
fn a_missing_snapshot_with_a_hidden_cursor_still_clicks() {
    let clock = Arc::new(VirtualClock::new());
    // One sleep: the click lands first, then the post-click wait cancels us.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(71)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    // No snapshot at all, cursor hidden, window active: before the fix this parked
    // forever and standalone clicking was dead.
    let sense = StaticSense::new(None)
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::always_held(true, false));
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();

    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(true),
        &mut state,
    );

    assert!(token.is_cancelled());
    assert_eq!(
        input.click_count(),
        1,
        "an un-injected session with a hidden cursor must click"
    );
    assert_eq!(sink.clicks.load(Ordering::Acquire), 1);
}

#[test]
fn a_missing_snapshot_with_a_visible_cursor_never_clicks() {
    let clock = Arc::new(VirtualClock::new());
    // `NOT_FOREGROUND_POLL` is 100 ms, sliced into four 25 ms waits.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 4));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(73)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let sense = StaticSense::new(None)
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_cursor_visible();
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();

    super::click::run(
        &loop_runtime,
        &sense,
        &input,
        &sink,
        &click_config(true),
        &mut state,
    );

    assert_eq!(input.call_count(), 0);
    assert_eq!(sink.clicks.load(Ordering::Acquire), 0);
}

/// A frame published before a disconnect is rejected by generation even when a reconnect
/// happened inside the freshness window.
///
/// The stale state says the right clicker is holding a block, which would authorize a click.
/// Rejecting it falls back to the disconnected default state, where "only hold block" refuses,
/// so the stale pre-disconnect snapshot cannot authorize the click.
#[test]
fn a_stale_pre_disconnect_snapshot_cannot_authorize_the_right_clicker() {
    let clock = Arc::new(VirtualClock::new());
    // `RIGHT_CLICK_BLOCK_POLL` is 100 ms, sliced into four 25 ms waits.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 4));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(89)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let mut stale = clicking_state();
    stale.holding_block = true;
    let sense = StaticSense::new(Some(stale))
        .with_switches(&[super::RIGHT_CLICK_MODULE])
        .with_mouse(ScriptedMouse::always_held(false, true))
        .with_generation(1, 2);
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();
    let mut config = click_config(false);
    config.guards.right_click_only_block = true;

    super::click::run(&loop_runtime, &sense, &input, &sink, &config, &mut state);

    assert!(token.is_cancelled());
    assert_eq!(
        input.click_count(),
        0,
        "a pre-disconnect holding_block must not authorize a right click"
    );
    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(25); 4],
        "the rejected snapshot takes the disconnected refuse path"
    );
}

/// A frame whose bound generation matches the live connection is still used.
#[test]
fn a_current_generation_snapshot_still_authorizes_the_right_clicker() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(97)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let mut current = clicking_state();
    current.holding_block = true;
    let sense = StaticSense::new(Some(current))
        .with_switches(&[super::RIGHT_CLICK_MODULE])
        .with_mouse(ScriptedMouse::always_held(false, true))
        .with_generation(2, 2);
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();
    let mut config = click_config(false);
    config.guards.right_click_only_block = true;

    super::click::run(&loop_runtime, &sense, &input, &sink, &config, &mut state);

    assert!(token.is_cancelled());
    assert_eq!(input.click_count(), 1);
}

/// A stale left-click snapshot falls back to the disconnected default rather than using its
/// old world state (here, the stale break-blocks guard would suppress the click).
#[test]
fn a_stale_pre_disconnect_snapshot_falls_back_to_disconnected_for_the_left_clicker() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(101)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let mut stale = clicking_state();
    stale.looking_at_block = true;
    let sense = StaticSense::new(Some(stale))
        .with_switches(&[super::AUTOCLICKER_MODULE])
        .with_mouse(ScriptedMouse::always_held(true, false))
        .with_generation(3, 4);
    let input = FakeInput::new();
    let sink = CountingSink::default();
    let mut state = timing();
    let mut config = click_config(true);
    config.guards.break_blocks_enabled = true;

    super::click::run(&loop_runtime, &sense, &input, &sink, &config, &mut state);

    assert!(token.is_cancelled());
    assert_eq!(
        input.click_count(),
        1,
        "the stale looking_at_block is ignored, leaving the disconnected default"
    );
}

// ---------------------------------------------------------------------------
// GUI before freshness (`Clicker.cs:2676-2696` and `:2741-2768`).
//
// A stale state that also has a GUI open and the cursor visible must take the
// 16 ms GUI path, not the 8 ms stale path.
// ---------------------------------------------------------------------------

#[test]
fn the_aim_loop_checks_the_gui_before_a_stale_state() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(79)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let mut state = clicking_state();
    state.gui_open = true;
    let sense = StaticSense::new(Some(state))
        .with_switches(&[super::AIM_ASSIST_MODULE])
        .with_cursor_visible();
    // The snapshot is stamped at the clock's origin; a second of virtual time makes
    // it far older than `AIM_STATE_FRESH_MS` (220 ms) without touching the wall
    // clock.
    clock.advance(Duration::from_secs(1));

    let input = FakeInput::new();
    let mut controller = crate::aim_assist::AimAssistMotionController::new();
    super::aim::run(
        &loop_runtime,
        &sense,
        &input,
        &super::aim::AimLoopConfig {
            adaptive: None,
            targeting: Default::default(),
            params: crate::aim_assist::AimAssistParams {
                width: 1600,
                height: 900,
                game_fov: 70.0,
                aim_assist_fov: 30.0,
                range: 6.0,
                strength: 50,
            },
            auto_left_clicking: true,
        },
        &mut controller,
    );

    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(16)],
        "the GUI gate runs before the staleness check, so the delay is 16 ms"
    );
    assert_eq!(input.move_count(), 0);
}

#[test]
fn the_pixel_party_loop_checks_the_gui_before_a_stale_state() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(83)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let mut state = clicking_state();
    state.gui_open = true;
    let sense = StaticSense::new(Some(state))
        .with_switches(&[super::PIXEL_PARTY_MODULE])
        .with_cursor_visible();
    // Far older than `PIXEL_PARTY_STATE_FRESH_MS` (120 ms).
    clock.advance(Duration::from_secs(1));

    let input = FakeInput::new();
    let mut keys = super::pixel_party::WalkKeys::default();
    super::pixel_party::run(
        &loop_runtime,
        &sense,
        &input,
        &super::pixel_party::PixelPartyConfig {
            auto_look: true,
            auto_walk: true,
        },
        &mut keys,
    );

    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(16)],
        "the GUI gate runs before the staleness check, so the delay is 16 ms"
    );
    assert_eq!(input.call_count(), 0);
}

// ---------------------------------------------------------------------------
// Liveness (`ClickerLoops::running`).
// ---------------------------------------------------------------------------

#[test]
fn a_body_that_returned_early_is_not_reported_as_running() {
    let clock = Arc::new(VirtualClock::new());
    let loop_runtime = runtime(&clock, clock.clone(), 89);
    let (done_tx, done_rx) = std::sync::mpsc::channel();

    let mut handle = LoopHandle::spawn("early-exit", loop_runtime, move |runtime| {
        assert!(!runtime.is_cancelled());
        let _ = done_tx.send(());
        // Returns without ever consulting the token: a body that finished on its
        // own.
    })
    .expect("thread starts");

    done_rx
        .recv_timeout(Duration::from_secs(10))
        .expect("body ran");

    // The flag clears as the body leaves its scope, so wait for that fact rather
    // than asserting an elapsed time.
    let mut spins = 0_u32;
    while handle.is_running() {
        std::hint::spin_loop();
        spins += 1;
        assert!(spins < 10_000_000, "the liveness flag never cleared");
    }

    assert!(!handle.is_running());
    assert!(
        handle.owns_thread(),
        "the thread handle is still owned until stop"
    );

    handle.stop();
    assert!(!handle.owns_thread());
    assert!(!handle.is_running());
}

// ---------------------------------------------------------------------------
// Unobservable input (`InputBackend::probe_mouse_state` returning `None`).
//
// `None` is "this session cannot see the mouse", not "no button is held". Both
// hold guards are licensed by proof of a hold, so unknown parks the tick without
// pretending to have observed a free button, and the loop keeps polling so it
// recovers the moment the session becomes observable.
// ---------------------------------------------------------------------------

/// Flips a [`FakeInput`] to observable (and held, if asked) on the `flip_at`-th
/// sleep and cancels `cancel_at` sleeps later, so the loop's own polling drives
/// the recovery instead of the test's timing.
struct FlipInputOnSleep {
    clock: Arc<VirtualClock>,
    input: Arc<FakeInput>,
    flip_at: usize,
    left_down: bool,
    cancel_at: usize,
    token: parking_lot::Mutex<Option<CancelToken>>,
    sleeps: AtomicUsize,
}

impl FlipInputOnSleep {
    fn new(
        clock: Arc<VirtualClock>,
        input: Arc<FakeInput>,
        flip_at: usize,
        left_down: bool,
        cancel_at: usize,
    ) -> Self {
        Self {
            clock,
            input,
            flip_at,
            left_down,
            cancel_at,
            token: parking_lot::Mutex::new(None),
            sleeps: AtomicUsize::new(0),
        }
    }

    fn attach(&self, token: CancelToken) {
        *self.token.lock() = Some(token);
    }
}

impl crate::clock::Sleeper for FlipInputOnSleep {
    fn sleep_until(&self, deadline: Instant) {
        self.clock.sleep_until(deadline);
        let count = self.sleeps.fetch_add(1, Ordering::AcqRel) + 1;
        if count == self.flip_at {
            self.input.set_mouse_unobservable(false);
            self.input.set_left_down(self.left_down);
        }
        if count >= self.cancel_at {
            if let Some(token) = self.token.lock().as_ref() {
                token.cancel();
            }
        }
    }
}

/// A state with one target a little right of centre, so a licensed aim tick moves.
fn aim_target_state() -> GameState {
    let mut state = clicking_state();
    state.viewport_width = 1600;
    state.viewport_height = 900;
    state.fov = 70.0;
    state.entities = vec![EntityInfo {
        sx: 900.0,
        sy: 450.0,
        dist: 3.0,
        name: "Target".to_owned(),
        ..EntityInfo::default()
    }];
    state
}

fn aim_config(auto_left_clicking: bool) -> super::aim::AimLoopConfig {
    super::aim::AimLoopConfig {
        adaptive: None,
        targeting: Default::default(),
        params: crate::aim_assist::AimAssistParams {
            width: 1600,
            height: 900,
            game_fov: 70.0,
            aim_assist_fov: 30.0,
            range: 6.0,
            strength: 100,
        },
        auto_left_clicking,
    }
}

#[test]
fn block_in_keeps_the_camera_while_aim_and_pixel_party_are_enabled() {
    let mut state = aim_target_state();
    state.block_in_active = true;
    state.pixel_party_target_found = true;
    state.pixel_party_target_dist = 8.0;
    state.pixel_party_yaw_delta = 15.0;
    let sense = StaticSense::new(Some(state))
        .with_switches(&[super::AIM_ASSIST_MODULE, super::PIXEL_PARTY_MODULE]);
    let input = FakeInput::new();
    for aim in [true, false] {
        let clock = Arc::new(VirtualClock::new());
        let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 2));
        let rt = LoopRuntime::new(clock, sleeper.clone(), Box::new(SplitMix64::new(1)));
        sleeper.attach(rt.token().clone());
        if aim {
            super::aim::run(
                &rt,
                &sense,
                &input,
                &aim_config(true),
                &mut crate::aim_assist::AimAssistMotionController::new(),
            );
        } else {
            super::pixel_party::run(
                &rt,
                &sense,
                &input,
                &super::pixel_party::PixelPartyConfig {
                    auto_look: true,
                    auto_walk: true,
                },
                &mut super::pixel_party::WalkKeys::default(),
            );
        }
    }
    assert!(input.calls().is_empty());
}

#[test]
fn the_aim_loop_does_not_move_while_the_mouse_is_unobservable() {
    let clock = Arc::new(VirtualClock::new());
    // Five 8 ms polls of the reset path: enough ticks that a mistaken "free
    // button" reading would have produced a move.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 5));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(97)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let input = FakeInput::new();
    input.set_mouse_unobservable(true);
    let sense =
        StaticSense::new(Some(aim_target_state())).with_switches(&[super::AIM_ASSIST_MODULE]);
    let mut controller = crate::aim_assist::AimAssistMotionController::new();

    super::aim::run(
        &loop_runtime,
        &sense,
        &input,
        &aim_config(false),
        &mut controller,
    );

    assert!(token.is_cancelled());
    assert_eq!(input.move_count(), 0, "unknown must not license a move");
    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(8); 5],
        "the loop keeps polling rather than breaking out"
    );
    assert!(!controller.has_latched_target());
}

#[test]
fn the_aim_loop_recovers_when_the_mouse_becomes_observable() {
    let clock = Arc::new(VirtualClock::new());
    let input = Arc::new(FakeInput::new());
    input.set_mouse_unobservable(true);
    let backend: &dyn InputBackend = input.as_ref();
    // Unobservable for four polls, then provably held.
    let sleeper = Arc::new(FlipInputOnSleep::new(
        clock.clone(),
        Arc::clone(&input),
        4,
        true,
        12,
    ));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(101)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let sense =
        StaticSense::new(Some(aim_target_state())).with_switches(&[super::AIM_ASSIST_MODULE]);
    let mut controller = crate::aim_assist::AimAssistMotionController::new();

    super::aim::run(
        &loop_runtime,
        &sense,
        backend,
        &aim_config(false),
        &mut controller,
    );

    assert!(token.is_cancelled());
    assert!(
        input.move_count() >= 1,
        "the loop must resume once the sample exists again"
    );
}

#[test]
fn the_aim_loop_still_needs_the_hold_when_the_mouse_is_observable() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 5));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(103)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let input = FakeInput::new();
    // Observable and provably *not* held: the guard is unchanged.
    input.set_left_down(false);
    let sense =
        StaticSense::new(Some(aim_target_state())).with_switches(&[super::AIM_ASSIST_MODULE]);
    let mut controller = crate::aim_assist::AimAssistMotionController::new();

    super::aim::run(
        &loop_runtime,
        &sense,
        &input,
        &aim_config(false),
        &mut controller,
    );

    assert_eq!(input.move_count(), 0);
}

#[test]
fn auto_left_clicking_licenses_the_aim_loop_without_an_observation() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 1));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(107)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let input = FakeInput::new();
    input.set_mouse_unobservable(true);
    let sense =
        StaticSense::new(Some(aim_target_state())).with_switches(&[super::AIM_ASSIST_MODULE]);
    let mut controller = crate::aim_assist::AimAssistMotionController::new();

    super::aim::run(
        &loop_runtime,
        &sense,
        &input,
        &aim_config(true),
        &mut controller,
    );

    assert!(
        input.move_count() >= 1,
        "the hold the guard asks for comes from the clicker itself, so an \
         unobservable physical button is not part of the decision"
    );
}

/// The clicking triggerbot configuration and state used by the hold-guard tests.
fn triggerbot_target_state() -> GameState {
    let mut state = clicking_state();
    state.viewport_width = 1600;
    state.viewport_height = 900;
    state.attack_cooldown = 1.0;
    state.attack_cooldown_per_tick = 0.05;
    state.looking_at_entity = true;
    state.entities = vec![EntityInfo {
        sx: 800.0,
        sy: 450.0,
        dist: 3.0,
        hp: 20.0,
        ..EntityInfo::default()
    }];
    state
}

fn triggerbot_config(require_click: bool) -> super::triggerbot::TriggerbotConfig {
    super::triggerbot::TriggerbotConfig {
        require_click,
        only_crosshair: true,
        only_if_can_attack: true,
        cooldown_threshold: 90,
        hit_chance: 100,
        break_blocks_enabled: false,
        ..super::triggerbot::TriggerbotConfig::default()
    }
}

#[test]
fn the_triggerbot_does_not_fire_while_the_mouse_is_unobservable() {
    let clock = Arc::new(VirtualClock::new());
    // 30 polls is 240 ms of virtual time: far past the 45..220 ms reaction window,
    // so an unlicensed click would have happened.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 30));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(109)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let input = FakeInput::new();
    input.set_mouse_unobservable(true);
    let sense = LiveSense::new(triggerbot_target_state(), &clock)
        .with_switches(&[super::TRIGGERBOT_MODULE]);

    super::triggerbot::run(&loop_runtime, &sense, &input, &triggerbot_config(true));

    assert!(token.is_cancelled());
    assert_eq!(input.click_count(), 0, "unknown must not fire the trigger");
    assert_eq!(
        clock.gaps(),
        vec![Duration::from_millis(8); 30],
        "the loop keeps polling at the hold guard's cadence"
    );
}

#[test]
fn the_triggerbot_recovers_when_the_mouse_becomes_observable() {
    let clock = Arc::new(VirtualClock::new());
    let input = Arc::new(FakeInput::new());
    input.set_mouse_unobservable(true);
    let backend: &dyn InputBackend = input.as_ref();
    // Unobservable for 30 polls, then observable and held for the remaining 200.
    let sleeper = Arc::new(FlipInputOnSleep::new(
        clock.clone(),
        Arc::clone(&input),
        30,
        true,
        230,
    ));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(113)),
    );
    sleeper.attach(loop_runtime.token().clone());
    let token = loop_runtime.token().clone();

    let sense = LiveSense::new(triggerbot_target_state(), &clock)
        .with_switches(&[super::TRIGGERBOT_MODULE]);

    super::triggerbot::run(&loop_runtime, &sense, backend, &triggerbot_config(true));

    assert!(token.is_cancelled());
    assert_eq!(
        input.click_count(),
        1,
        "exactly one click once the hold is observable, none before"
    );
}

#[test]
fn the_triggerbot_ignores_an_unobservable_mouse_when_the_hold_guard_is_off() {
    let clock = Arc::new(VirtualClock::new());
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 120));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(127)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let input = FakeInput::new();
    input.set_mouse_unobservable(true);
    let sense = LiveSense::new(triggerbot_target_state(), &clock)
        .with_switches(&[super::TRIGGERBOT_MODULE]);

    // `require_click` is what needs the observation; with it off the trigger does
    // not over-block.
    super::triggerbot::run(&loop_runtime, &sense, &input, &triggerbot_config(false));

    assert_eq!(input.click_count(), 1);
}

// ---------------------------------------------------------------------------
// The two container bodies (`ChestStealerController.cs:143-207`,
// `RefillController.cs:143-296`).
//
// Neither has a click cadence or a hold-to-click gate: each maps one container slot through
// the window's client rect, holds a synthetic Shift, presses and releases, and then blocks
// that slot for its retry cooldown (`:77` at 85 ms, `RefillController.cs:83` at 150 ms). What
// they read per tick is the client rect and the container state, so the fixture below scripts
// both — a sequence, not a race, which is how "a cooldown survives a tick with no rect" can be
// asserted at all.
// ---------------------------------------------------------------------------

/// One call a container body made into the input backend, in order.
#[derive(Debug, Clone, Copy, PartialEq)]
enum ContainerCall {
    /// `move_to(x, y)`, the absolute placement `SetCursorPos` is
    /// (`ChestStealerController.cs:305`, `RefillController.cs:247`).
    MoveTo(f32, f32),
    /// `button_down` (`down: true`) or `button_up`.
    Button {
        /// Which button.
        button: MouseButton,
        /// Down versus up.
        down: bool,
    },
    /// `key_down`/`key_up` of the synthetic Shift.
    Key {
        /// Which key.
        key: Key,
        /// Down versus up.
        down: bool,
    },
}

/// The input surface both container bodies need, recording instead of injecting.
///
/// The shared [`FakeInput`](crate::testing::FakeInput) implements `click` and `move_relative`,
/// which is what the click engines call; a container body uses absolute placement, the
/// press/release pair and the synthetic Shift instead, and it asks `probe_key_state(Shift)`
/// whether the user is already holding one. Recording all of it is what makes "pressed and
/// released Shift", "moved onto that slot" and "pressed at all" assertions rather than
/// inferences.
struct ContainerInput {
    /// Every call, with the instant the loop made it, so a cooldown is a difference of two
    /// readings on the loop's own clock.
    calls: std::sync::Mutex<Vec<(Instant, ContainerCall)>>,
    /// What `mouse_position` answers: where the cursor is before the first move.
    cursor: (i32, i32),
    /// Whether the *user* is holding Shift, which is what the probe reports.
    real_shift: AtomicBool,
    /// The press this run stops on.
    cancel_after_presses: usize,
    /// The loop's token, attached once the runtime exists.
    token: std::sync::Mutex<Option<CancelToken>>,
    clock: Arc<VirtualClock>,
}

impl ContainerInput {
    /// Nothing recorded, the cursor at the origin, the user not holding Shift.
    fn new(clock: &Arc<VirtualClock>) -> Self {
        Self {
            calls: std::sync::Mutex::new(Vec::new()),
            cursor: (0, 0),
            real_shift: AtomicBool::new(false),
            cancel_after_presses: usize::MAX,
            token: std::sync::Mutex::new(None),
            clock: Arc::clone(clock),
        }
    }

    /// Ends the run on the `presses`-th left press.
    ///
    /// A press count rather than a sleep count: the body sleeps a variable number of times per
    /// click (the settle, the hold, and one or more polls while a slot cools), so counting
    /// sleeps would tie the test to the RNG's draw. Cancelling from inside the press stops the
    /// body on the click under test, exactly where the assertion wants it.
    fn cancel_after_presses(mut self, presses: usize) -> Self {
        self.cancel_after_presses = presses;
        self
    }

    /// Attaches the loop's token, so a recorded press can stop it.
    fn attach(&self, token: CancelToken) {
        *self.token.lock().expect("token") = Some(token);
    }

    /// Says the user is holding Shift themselves, which `EnsureShiftHeld` must leave alone.
    fn hold_shift(&self, down: bool) {
        self.real_shift.store(down, Ordering::Release);
    }

    fn record(&self, call: ContainerCall) {
        let at = self.clock.now();
        let presses = {
            let mut calls = self.calls.lock().expect("calls");
            calls.push((at, call));
            calls
                .iter()
                .filter(|(_, call)| matches!(call, ContainerCall::Button { down: true, .. }))
                .count()
        };
        if presses >= self.cancel_after_presses {
            if let Some(token) = self.token.lock().expect("token").as_ref() {
                token.cancel();
            }
        }
    }

    /// The calls in order, without their timestamps.
    fn calls(&self) -> Vec<ContainerCall> {
        self.calls
            .lock()
            .expect("calls")
            .iter()
            .map(|(_, call)| *call)
            .collect()
    }

    /// When each left press landed, on the loop's clock.
    fn presses(&self) -> Vec<Instant> {
        self.calls
            .lock()
            .expect("calls")
            .iter()
            .filter(|(_, call)| matches!(call, ContainerCall::Button { down: true, .. }))
            .map(|(at, _)| *at)
            .collect()
    }

    /// Where the pointer was placed, in order.
    fn moves(&self) -> Vec<(f32, f32)> {
        self.calls
            .lock()
            .expect("calls")
            .iter()
            .filter_map(|(_, call)| match call {
                ContainerCall::MoveTo(x, y) => Some((*x, *y)),
                _ => None,
            })
            .collect()
    }

    /// The Shift transitions, in order, as `true` for a press.
    fn shift_edges(&self) -> Vec<bool> {
        self.calls
            .lock()
            .expect("calls")
            .iter()
            .filter_map(|(_, call)| match call {
                ContainerCall::Key {
                    key: Key::Shift,
                    down,
                } => Some(*down),
                _ => None,
            })
            .collect()
    }
}

impl InputBackend for ContainerInput {
    fn probe_mouse_state(&self) -> Option<MouseState> {
        Some(MouseState::default())
    }

    /// `GetAsyncKeyState(VK_SHIFT)`: observable, and up unless the test says the user holds it.
    fn probe_key_state(&self, key: Key) -> Option<bool> {
        Some(key == Key::Shift && self.real_shift.load(Ordering::Acquire))
    }

    fn mouse_state(&self) -> MouseState {
        MouseState::default()
    }

    fn key_state(&self, key: Key) -> bool {
        key == Key::Shift && self.real_shift.load(Ordering::Acquire)
    }

    fn click(&self, button: MouseButton) -> Result<(), aoko_platform::PlatformError> {
        self.record(ContainerCall::Button { button, down: true });
        Ok(())
    }

    fn move_relative(&self, _dx: i32, _dy: i32) -> Result<(), aoko_platform::PlatformError> {
        Ok(())
    }

    fn move_to(&self, x: f32, y: f32) -> Result<(), aoko_platform::PlatformError> {
        self.record(ContainerCall::MoveTo(x, y));
        Ok(())
    }

    fn key_press(&self, key: Key) -> Result<(), aoko_platform::PlatformError> {
        self.record(ContainerCall::Key { key, down: true });
        self.record(ContainerCall::Key { key, down: false });
        Ok(())
    }

    fn key_down(&self, key: Key) -> Result<(), aoko_platform::PlatformError> {
        self.record(ContainerCall::Key { key, down: true });
        Ok(())
    }

    fn key_up(&self, key: Key) -> Result<(), aoko_platform::PlatformError> {
        self.record(ContainerCall::Key { key, down: false });
        Ok(())
    }

    fn button_down(&self, button: MouseButton) -> Result<(), aoko_platform::PlatformError> {
        self.record(ContainerCall::Button { button, down: true });
        Ok(())
    }

    fn button_up(&self, button: MouseButton) -> Result<(), aoko_platform::PlatformError> {
        self.record(ContainerCall::Button {
            button,
            down: false,
        });
        Ok(())
    }

    fn poll_events(
        &self,
        _out: &mut Vec<aoko_platform::InputEvent>,
    ) -> Result<(), aoko_platform::PlatformError> {
        Ok(())
    }

    fn mouse_position(&self) -> Option<(i32, i32)> {
        Some(self.cursor)
    }
}

/// A sense the container bodies can be driven through: one state and one client rect per tick.
///
/// The switch set is explicit and **starts empty**, so a body can only run because a test named
/// its module. Both scripts answer their last entry once they run out, so a test writes the
/// ticks it cares about and lets the rest repeat.
struct ContainerSense {
    clock: Arc<VirtualClock>,
    /// The container state per tick.
    states: Vec<GameState>,
    /// How many `snapshot` calls were served.
    state_reads: AtomicUsize,
    /// The window's client rect per tick; `None` is the window that reports nothing.
    rects: Vec<Option<crate::chest_stealer::ScreenRect>>,
    /// How many `client_rect` calls were served.
    rect_reads: AtomicUsize,
    /// The modules this session has on.
    switches: Vec<&'static str>,
}

impl ContainerSense {
    /// One state and one rect for every tick, with `switches` on.
    fn new(clock: &Arc<VirtualClock>, state: GameState, switches: &[&'static str]) -> Self {
        Self::scripted(clock, vec![state], vec![Some(client_rect())]).with_switches(switches)
    }

    /// A per-tick script: `states` and `rects` are read one entry per tick, last one repeating.
    fn scripted(
        clock: &Arc<VirtualClock>,
        states: Vec<GameState>,
        rects: Vec<Option<crate::chest_stealer::ScreenRect>>,
    ) -> Self {
        assert!(!states.is_empty(), "a container sense needs a state");
        assert!(!rects.is_empty(), "a container sense needs a rect script");
        Self {
            clock: Arc::clone(clock),
            states,
            state_reads: AtomicUsize::new(0),
            rects,
            rect_reads: AtomicUsize::new(0),
            switches: Vec::new(),
        }
    }

    /// The modules that are on.
    fn with_switches(mut self, switches: &[&'static str]) -> Self {
        self.switches = switches.to_vec();
        self
    }

    /// The next scripted entry, clamped at the last one.
    fn next<'a, T>(reads: &AtomicUsize, script: &'a [T]) -> &'a T {
        &script[reads.fetch_add(1, Ordering::AcqRel).min(script.len() - 1)]
    }
}

impl LoopSense for ContainerSense {
    fn snapshot(&self) -> Option<Arc<crate::app::StateSnapshot>> {
        let index = self
            .state_reads
            .fetch_add(1, Ordering::AcqRel)
            .min(self.states.len() - 1);
        Some(Arc::new(crate::app::StateSnapshot {
            state: Arc::new(self.states[index].clone()),
            at: self.clock.now(),
            generation: 0,
        }))
    }

    fn is_connected(&self) -> bool {
        true
    }

    fn is_injected(&self) -> bool {
        true
    }

    fn minecraft_active(&self) -> bool {
        true
    }

    fn cursor_visible(&self) -> bool {
        false
    }

    fn supports_module(&self, _module: &str) -> bool {
        true
    }

    fn supports_state_field(&self, _field: &str) -> bool {
        true
    }

    fn framebuffer_size(&self) -> Option<(i32, i32)> {
        Some((SCREEN_WIDTH, SCREEN_HEIGHT))
    }

    fn client_rect(&self) -> Option<crate::chest_stealer::ScreenRect> {
        *Self::next(&self.rect_reads, &self.rects)
    }

    /// Always fresh, stamped with the loop's own clock: these tests are about slot choice and
    /// retry cooldowns, not about the freshness term of the gate.
    fn state_age_ms(&self, _now: Instant) -> Option<u64> {
        Some(0)
    }

    fn module_enabled(&self, module: &str) -> bool {
        self.switches.contains(&module)
    }

    fn loop_configs(&self) -> Option<super::ClickerLoopConfigs> {
        None
    }

    fn physical_mouse(&self) -> MouseState {
        MouseState::default()
    }
}

/// A chest state the stealer accepts: a physical chest, `ready`, with `(x, y)` slots.
///
/// `guiOpen` is what the gate's `GuiOpen || IsCursorVisible` term needs, and `is_connected`
/// plus `in_world` are the two state facts the body is not told apart from the snapshot.
fn chest_state(window_id: i32, slots: &[(i32, i32)]) -> GameState {
    GameState {
        is_connected: true,
        in_world: true,
        gui_open: true,
        health: 20.0,
        chest_stealer_state: Some(aoko_protocol::state::ChestStealerState {
            ready: true,
            physical: true,
            window_id,
            screen_width: SCREEN_WIDTH,
            screen_height: SCREEN_HEIGHT,
            slots: container_slots(slots),
        }),
        ..GameState::default()
    }
}

/// The refill equivalent: the survival inventory's healing slots (`RefillController.cs:155-156`).
fn refill_state(window_id: i32, slots: &[(i32, i32)]) -> GameState {
    GameState {
        is_connected: true,
        in_world: true,
        gui_open: true,
        health: 20.0,
        refill_state: Some(aoko_protocol::state::RefillState {
            ready: true,
            window_id,
            screen_width: SCREEN_WIDTH,
            screen_height: SCREEN_HEIGHT,
            slots: container_slots(slots),
        }),
        ..GameState::default()
    }
}

/// `(x, y)` pairs as the bridge's slot list, numbered from one.
fn container_slots(slots: &[(i32, i32)]) -> Vec<aoko_protocol::state::ChestStealerSlot> {
    slots
        .iter()
        .enumerate()
        .map(|(index, (x, y))| aoko_protocol::state::ChestStealerSlot {
            index: i32::try_from(index).expect("a test slot list fits in i32"),
            slot_number: i32::try_from(index).expect("a test slot list fits in i32") + 1,
            x: *x,
            y: *y,
        })
        .collect()
}

/// A container runtime, its recording input and the sleeper that bounds the run.
///
/// `presses` is where the run stops (see [`ContainerInput::cancel_after_presses`]); `sleeps` is
/// the budget that turns "the body never clicked again" into a failing assertion instead of a
/// hung test. Both cancellations end the same token, and either one is enough.
fn container_runtime(
    clock: &Arc<VirtualClock>,
    presses: usize,
    sleeps: u32,
) -> (LoopRuntime, Arc<ContainerInput>, Arc<CancelAfterSleeper>) {
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), sleeps));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(0x00C0_57EA)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let input = Arc::new(ContainerInput::new(clock).cancel_after_presses(presses));
    input.attach(loop_runtime.token().clone());
    (loop_runtime, input, sleeper)
}

/// `ChestStealerDelayMs` at its floor (`:249`, clamped 50..=500), so the cadence arithmetic in
/// these tests is the interval clamp and nothing else.
fn chest_config() -> super::chest_stealer::ChestStealerLoopConfig {
    super::chest_stealer::ChestStealerLoopConfig {
        delay_ms: 50,
        menu_check: false,
    }
}

/// `RefillDelayMs` at a value above the retry cooldown: with 120 ms the body would re-click a
/// 150 ms block after the wait, which is exactly the tick the cooldown tests need.
fn refill_config() -> super::refill::RefillLoopConfig {
    super::refill::RefillLoopConfig { delay_ms: 120 }
}

/// Every press landed with the synthetic Shift down, and the body gave it back at the end.
///
/// `EnsureShiftHeld` *re-sends* an owned press rather than skipping it (`:300-316`), so two
/// clicks in one container legitimately carry two `key_down`s and one `key_up`. This walks the
/// calls and checks the invariant instead of counting them.
fn assert_shift_held_through_the_presses(input: &ContainerInput) {
    let mut held = false;
    let mut presses = 0;
    for call in input.calls() {
        match call {
            ContainerCall::Key {
                key: Key::Shift,
                down,
            } => held = down,
            ContainerCall::Button {
                button: MouseButton::Left,
                down: true,
            } => {
                assert!(held, "a press landed without the synthetic Shift held");
                presses += 1;
            }
            _ => {}
        }
    }
    assert!(presses > 0, "the body never pressed");
    assert!(!held, "the body left the synthetic Shift down");
}

#[test]
fn the_chest_stealer_clicks_the_nearest_slot_and_holds_shift() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 2, 200);
    // Two slots, the cursor at the origin: the near one is (200, 200) and, once that is
    // cooling, the far one is next. A body that ignored the cooldown would click the same slot
    // twice, which is what the two moves below distinguish.
    let sense = ContainerSense::new(
        &clock,
        chest_state(7, &[(200, 200), (1200, 700)]),
        &[super::CHEST_STEALER_MODULE],
    );

    super::chest_stealer::run(&loop_runtime, &sense, input.as_ref(), &chest_config());

    let moves = input.moves();
    assert_eq!(moves.len(), 2, "two presses, one placement each: {moves:?}");
    // `CURSOR_JITTER_PX` is 2 (`RefillController.cs:46`), so a mapped slot lands within it.
    assert!(
        (moves[0].0 - 200.0).abs() <= 2.0 && (moves[0].1 - 200.0).abs() <= 2.0,
        "the nearer slot was not chosen: {moves:?}"
    );
    assert!(
        (moves[1].0 - 1200.0).abs() <= 2.0 && (moves[1].1 - 700.0).abs() <= 2.0,
        "the second click did not move on to the other live slot: {moves:?}"
    );

    // `EnsureShiftHeld` (`:300-316`) before the press and `ReleaseSyntheticShift`
    // (`:318-326`) when the body ends.
    assert_shift_held_through_the_presses(&input);
    assert!(
        input.calls().iter().any(|call| matches!(
            call,
            ContainerCall::Button {
                button: MouseButton::Left,
                down: true
            }
        )),
        "the click is a left press"
    );
}

#[test]
fn the_chest_stealer_waits_out_the_slot_retry_cooldown() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 2, 400);
    // One slot, so the only way to press twice is to wait for its block to expire.
    let sense = ContainerSense::new(
        &clock,
        chest_state(7, &[(200, 200)]),
        &[super::CHEST_STEALER_MODULE],
    );

    super::chest_stealer::run(&loop_runtime, &sense, input.as_ref(), &chest_config());

    let presses = input.presses();
    assert_eq!(presses.len(), 2, "the slot came back exactly once");
    let gap = presses[1].saturating_duration_since(presses[0]);
    assert!(
        gap >= Duration::from_millis(crate::chest_stealer::SLOT_RETRY_COOLDOWN_MS),
        "the same slot was pressed again after {gap:?}, inside its 85 ms block"
    );
}

/// The block is the round trip the snapshot reports, not the managed 85 ms.
///
/// The arithmetic has its own test; this one pins the wiring, which is the half a unit test on
/// `slot_retry_cooldown_ms` cannot see. A snapshot that says 264 ms must hold the only slot in the
/// container for 344 ms, so a body that read the constant instead of the field fails here.
#[test]
fn the_chest_stealer_holds_a_slot_for_the_round_trip_it_measured() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 2, 400);
    let measured = crate::chest_stealer::slot_retry_cooldown_ms(264);
    assert!(
        measured > crate::chest_stealer::SLOT_RETRY_COOLDOWN_MS,
        "the case under test has to differ from the fixed window"
    );
    let sense = ContainerSense::new(
        &clock,
        GameState {
            ping_ms: 264,
            ..chest_state(7, &[(200, 200)])
        },
        &[super::CHEST_STEALER_MODULE],
    );

    super::chest_stealer::run(&loop_runtime, &sense, input.as_ref(), &chest_config());

    let presses = input.presses();
    assert_eq!(presses.len(), 2, "the slot came back exactly once");
    let gap = presses[1].saturating_duration_since(presses[0]);
    assert!(
        gap >= Duration::from_millis(measured),
        "a 264 ms round trip holds the slot for {measured} ms, not 85: the same slot was pressed \
         again after {gap:?}"
    );
}

#[test]
fn a_new_container_window_clears_the_chest_stealers_retry_blocks() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 2, 400);
    // The second tick opens a different container, which is `:178-185`: the retry blocks belong
    // to the window they were recorded in, so the same slot is fair game again immediately.
    let sense = ContainerSense::scripted(
        &clock,
        vec![chest_state(7, &[(200, 200)]), chest_state(9, &[(200, 200)])],
        vec![Some(client_rect())],
    )
    .with_switches(&[super::CHEST_STEALER_MODULE]);

    super::chest_stealer::run(&loop_runtime, &sense, input.as_ref(), &chest_config());

    let presses = input.presses();
    assert_eq!(presses.len(), 2);
    let gap = presses[1].saturating_duration_since(presses[0]);
    assert!(
        gap < Duration::from_millis(crate::chest_stealer::SLOT_RETRY_COOLDOWN_MS),
        "a new container kept the old window's cooldowns: {gap:?}"
    );
}

#[test]
fn the_refill_waits_out_the_slot_retry_cooldown() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 2, 600);
    let sense = ContainerSense::new(
        &clock,
        refill_state(5, &[(300, 300)]),
        &[super::REFILL_MODULE],
    );

    super::refill::run(&loop_runtime, &sense, input.as_ref(), &refill_config());

    let presses = input.presses();
    assert_eq!(presses.len(), 2, "the pot came back exactly once");
    let gap = presses[1].saturating_duration_since(presses[0]);
    assert!(
        gap >= Duration::from_millis(crate::refill::SLOT_RETRY_COOLDOWN_MS),
        "the same slot was pressed again after {gap:?}, inside its 150 ms block"
    );
    // The refill body presses and releases the synthetic Shift the same way the stealer does.
    assert_shift_held_through_the_presses(&input);
    let moves = input.moves();
    assert_eq!(moves.len(), 2);
    assert!(
        (moves[0].0 - 300.0).abs() <= 2.0 && (moves[0].1 - 300.0).abs() <= 2.0,
        "the only pot was not the target: {moves:?}"
    );
}

#[test]
fn a_missing_client_rect_keeps_the_refills_retry_blocks() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 2, 600);
    // Tick two is the window that reports no client area (`RefillController.cs:167-172`). It is
    // transient: the body releases the synthetic Shift and waits 20 ms, and the cooldown it
    // recorded on tick one has to survive, or the same pot is clicked inside its 150 ms block.
    let sense = ContainerSense::scripted(
        &clock,
        vec![refill_state(5, &[(300, 300)])],
        vec![Some(client_rect()), None, Some(client_rect())],
    )
    .with_switches(&[super::REFILL_MODULE]);

    super::refill::run(&loop_runtime, &sense, input.as_ref(), &refill_config());

    let presses = input.presses();
    assert_eq!(presses.len(), 2, "the tick with no rect clicked anyway");
    let gap = presses[1].saturating_duration_since(presses[0]);
    assert!(
        gap >= Duration::from_millis(crate::refill::SLOT_RETRY_COOLDOWN_MS),
        "the missing rect forgot the slot's cooldown: pressed again after {gap:?}"
    );
    assert_eq!(
        input.shift_edges(),
        vec![true, false, true, false],
        "the wait released the synthetic Shift and the next click took it again"
    );
}

/// A missing client rect is a pause, not a fresh container: it clicks nothing and the slot keeps
/// its block.
///
/// The managed `GetMinecraftClientRectOnScreen()` returning nothing was not one of the gate's
/// failures (`ChestStealerController.cs:157-176`): the body released the synthetic Shift and
/// waited, and `:190-192` pruned the retry blocks against the live slots instead of clearing
/// them. This pins the observable half — the gap presses nothing, gives the Shift back, and the
/// next press lands only after the slot's 85 ms block has run out.
///
/// The block is spent by then however the gap is handled: the body cannot look again before
/// `interval + IDLE_POLL_MS`, and that is 87 ms at the shortest cadence (`next_interval_ms`
/// clamps its base at 50 and draws at least -8), above [`SLOT_RETRY_COOLDOWN_MS`]. So unlike the
/// refill's the same shape cannot fail on a regression that clears the blocks; the retention is
/// pinned where it lives, in the missing-rect branch of [`super::chest_stealer::run`].
#[test]
fn a_missing_client_rect_keeps_the_chest_stealers_retry_blocks() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 2, 400);
    // One slot, so the only way to press twice is to wait for its block to expire, and one
    // missing rect in the middle, which is the window the block has to outlive.
    let sense = ContainerSense::scripted(
        &clock,
        vec![chest_state(7, &[(200, 200)])],
        vec![Some(client_rect()), None, Some(client_rect())],
    )
    .with_switches(&[super::CHEST_STEALER_MODULE]);

    super::chest_stealer::run(&loop_runtime, &sense, input.as_ref(), &chest_config());

    let presses = input.presses();
    assert_eq!(presses.len(), 2, "the tick with no rect clicked anyway");
    let gap = presses[1].saturating_duration_since(presses[0]);
    assert!(
        gap >= Duration::from_millis(crate::chest_stealer::SLOT_RETRY_COOLDOWN_MS),
        "the missing rect forgot the slot's cooldown: pressed again after {gap:?}"
    );
    assert_eq!(
        input.moves().len(),
        2,
        "a placement was made for the tick that had no rect"
    );
    assert_eq!(
        input.shift_edges(),
        vec![true, false, true, false],
        "the wait released the synthetic Shift and the next click took it again"
    );
}

#[test]
fn the_chest_stealer_parks_while_its_module_is_off() {
    let clock = Arc::new(VirtualClock::new());
    // `MODULE_OFF_POLL` is 100 ms, four 25 ms slices: eight sleeps is two polls.
    let (loop_runtime, input, sleeper) = container_runtime(&clock, 1, 8);
    let switchless = ContainerSense::new(&clock, chest_state(7, &[(200, 200)]), &[]);

    super::chest_stealer::run(&loop_runtime, &switchless, input.as_ref(), &chest_config());

    assert_eq!(input.calls(), Vec::new(), "a switched-off module clicked");
    assert_eq!(sleeper.sleeps(), 8, "the body parked at MODULE_OFF_POLL");
}

#[test]
fn the_refill_parks_while_its_module_is_off() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, sleeper) = container_runtime(&clock, 1, 8);
    let switchless = ContainerSense::new(&clock, refill_state(5, &[(300, 300)]), &[]);

    super::refill::run(&loop_runtime, &switchless, input.as_ref(), &refill_config());

    assert_eq!(input.calls(), Vec::new(), "a switched-off module clicked");
    assert_eq!(sleeper.sleeps(), 8, "the body parked at MODULE_OFF_POLL");
}

#[test]
fn the_chest_stealer_waits_without_a_client_rect_instead_of_clicking() {
    let clock = Arc::new(VirtualClock::new());
    // `IDLE_POLL_MS` is 45 ms, which the 25 ms cancel slice splits in two: four sleeps is two
    // polls, and neither may reach the input.
    let sleeper = Arc::new(CancelAfterSleeper::new(clock.clone(), 4));
    let loop_runtime = LoopRuntime::new(
        clock.clone(),
        sleeper.clone(),
        Box::new(SplitMix64::new(0x00C0_57EB)),
    );
    sleeper.attach(loop_runtime.token().clone());

    let sense = StaticSense::new(Some(chest_state(7, &[(200, 200)])))
        .without_rect()
        .with_switches(&[super::CHEST_STEALER_MODULE]);
    let input = ContainerInput::new(&clock);

    super::chest_stealer::run(&loop_runtime, &sense, &input, &chest_config());

    assert_eq!(
        input.calls(),
        Vec::new(),
        "a slot was clicked at a position nothing could map"
    );
    assert_eq!(sleeper.sleeps(), 4, "the body parked at IDLE_POLL_MS");
}

#[test]
fn the_refill_never_claims_a_genuine_shift_press() {
    let clock = Arc::new(VirtualClock::new());
    let (loop_runtime, input, _sleeper) = container_runtime(&clock, 1, 200);
    let sense = ContainerSense::new(
        &clock,
        refill_state(5, &[(300, 300)]),
        &[super::REFILL_MODULE],
    );
    // The user is holding Shift themselves: `EnsureShiftHeld` short-circuits on a genuine press
    // (`RefillController.cs:300-316`), so the body must send neither a press nor a release.
    input.hold_shift(true);

    super::refill::run(&loop_runtime, &sense, input.as_ref(), &refill_config());

    assert_eq!(input.presses().len(), 1, "the pot was still clicked");
    assert!(
        input.shift_edges().is_empty(),
        "the body claimed a Shift the user was holding: {:?}",
        input.shift_edges()
    );
}

#[test]
fn pixel_party_steering_scales_mouse_counts_with_sensitivity() {
    fn total_move(input: &FakeInput) -> i32 {
        input
            .calls()
            .iter()
            .filter_map(|call| match call {
                InputCall::Move(dx, _) => Some(*dx),
                _ => None,
            })
            .map(i32::abs)
            .sum()
    }
    let low = FakeInput::new();
    let minimum = FakeInput::new();
    super::pixel_party::apply_steer(&minimum, 90.0, false, 0.0);
    assert!((total_move(&minimum) as f32 * 0.064 - 450.0).abs() < 1.0);
    super::pixel_party::apply_steer(&low, 10.0, false, 0.2);
    let mid = FakeInput::new();
    super::pixel_party::apply_steer(&mid, 10.0, false, 0.5);
    let high = FakeInput::new();
    super::pixel_party::apply_steer(&high, 10.0, false, 0.8);
    assert!(total_move(&low) > total_move(&mid));
    assert!(total_move(&mid) > total_move(&high));
    assert!(total_move(&mid) > 0);
    let negative = FakeInput::new();
    super::pixel_party::apply_steer(&negative, -10.0, false, 0.5);
    assert!(negative
        .calls()
        .iter()
        .filter_map(|call| match call {
            InputCall::Move(dx, _) => Some(*dx),
            _ => None,
        })
        .all(|dx| dx < 0));
}

#[test]
fn synthetic_left_button_tracks_attempt_and_pending_release() {
    use super::chest_stealer::SyntheticLeftButton;

    let mut left = SyntheticLeftButton::default();
    assert!(!left.needs_release());

    // Accepted and refused downs intentionally share one pending bit: an error
    // is not proof the OS saw nothing, so both owe the same conservative up.
    left.note_down_attempt();
    assert!(left.needs_release());
    assert!(left.note_release(false));
    assert!(left.needs_release());
    assert!(!left.note_release(true));
    assert!(!left.needs_release());

    // A later attempt starts a new pending cycle and clears only on accepted up.
    left.note_down_attempt();
    assert!(left.needs_release());
    assert!(!left.note_release(true));
    assert!(!left.needs_release());
}

#[test]
fn pixel_party_steer_reports_skipped_and_delivered_outcomes() {
    let skipped = FakeInput::new();
    assert_eq!(
        super::pixel_party::apply_steer_with_outcome(&skipped, 0.1, false, 0.5),
        super::pixel_party::SteerOutcome::Skipped
    );
    assert_eq!(skipped.call_count(), 0);

    let delivered = FakeInput::new();
    assert_eq!(
        super::pixel_party::apply_steer_with_outcome(&delivered, 10.0, false, 0.5),
        super::pixel_party::SteerOutcome::Delivered
    );
    assert!(delivered.move_count() > 0);
}

#[test]
fn wayland_chest_stealer_and_refill_click_slots_through_bridge_without_cursor_warps() {
    struct BridgeSlotSense {
        inner: StaticSense,
        clicks: std::sync::Mutex<Vec<(i32, i32, i32, i32)>>,
    }
    impl LoopSense for BridgeSlotSense {
        fn snapshot(&self) -> Option<Arc<super::StateSnapshot>> {
            self.inner.snapshot()
        }
        fn is_connected(&self) -> bool {
            self.inner.is_connected()
        }
        fn is_injected(&self) -> bool {
            self.inner.is_injected()
        }
        fn minecraft_active(&self) -> bool {
            self.inner.minecraft_active()
        }
        fn cursor_visible(&self) -> bool {
            self.inner.cursor_visible()
        }
        fn supports_module(&self, module: &str) -> bool {
            self.inner.supports_module(module)
        }
        fn supports_state_field(&self, field: &str) -> bool {
            self.inner.supports_state_field(field)
        }
        fn framebuffer_size(&self) -> Option<(i32, i32)> {
            self.inner.framebuffer_size()
        }
        fn client_rect(&self) -> Option<crate::chest_stealer::ScreenRect> {
            None
        }
        fn supports_bridge_slot_click(&self) -> bool {
            true
        }
        fn click_container_slot(
            &self,
            window_id: i32,
            slot: i32,
            button: i32,
            mode: i32,
            _generation: u64,
        ) -> bool {
            self.clicks
                .lock()
                .expect("clicks")
                .push((window_id, slot, button, mode));
            true
        }
        fn module_enabled(&self, module: &str) -> bool {
            self.inner.module_enabled(module)
        }
        fn loop_configs(&self) -> Option<super::ClickerLoopConfigs> {
            self.inner.loop_configs()
        }
        fn physical_mouse(&self) -> aoko_platform::MouseState {
            self.inner.physical_mouse()
        }
    }

    let clock = Arc::new(VirtualClock::new());
    let (rt1, input1, _s1) = container_runtime(&clock, 1, 200);
    let cs_sense = BridgeSlotSense {
        inner: StaticSense::new(Some(chest_state(7, &[(200, 200)])))
            .without_rect()
            .with_switches(&[super::CHEST_STEALER_MODULE]),
        clicks: std::sync::Mutex::new(Vec::new()),
    };
    super::chest_stealer::run(&rt1, &cs_sense, input1.as_ref(), &chest_config());
    assert!(
        input1.calls().is_empty(),
        "bridge slot mode must never warp the cursor or press desktop buttons"
    );
    let cs_clicks = cs_sense.clicks.lock().expect("clicks").clone();
    assert!(!cs_clicks.is_empty(), "expected bridge-side chest click");
    assert!(
        cs_clicks.iter().all(|&c| c == (7, 1, 0, 1)),
        "unexpected chest clicks: {cs_clicks:?}"
    );

    let clock2 = Arc::new(VirtualClock::new());
    let (rt2, input2, _s2) = container_runtime(&clock2, 1, 200);
    let rf_sense = BridgeSlotSense {
        inner: StaticSense::new(Some(refill_state(5, &[(300, 300)])))
            .without_rect()
            .with_switches(&[super::REFILL_MODULE]),
        clicks: std::sync::Mutex::new(Vec::new()),
    };
    super::refill::run(&rt2, &rf_sense, input2.as_ref(), &refill_config());
    assert!(
        input2.calls().is_empty(),
        "bridge slot mode must never warp the cursor or press desktop buttons"
    );
    let rf_clicks = rf_sense.clicks.lock().expect("clicks").clone();
    assert!(!rf_clicks.is_empty(), "expected bridge-side refill click");
    assert!(
        rf_clicks.iter().all(|&c| c == (5, 1, 0, 1)),
        "unexpected refill clicks: {rf_clicks:?}"
    );
}
