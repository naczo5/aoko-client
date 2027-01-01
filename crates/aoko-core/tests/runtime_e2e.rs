//! The headless end-to-end suite: a real loopback bridge, a scripted input backend.
//!
//! Every module in `crates/aoko-core/src/loops/` is proved against the runtime the shipped
//! binary runs ([`aoko_core::runtime::Runtime`]), not against a stubbed helper: the reader is
//! the production one, dialling a `TcpListener` this file binds, and the codes are the config
//! frames the production writer produces. What is faked is exactly the two OS boundaries —
//! the bridge on the other end of the socket, and the keyboard, mouse and window surfaces.
//!
//! Split by domain, one file per concern:
//!
//! | File | Covers |
//! | --- | --- |
//! | this file | the fake bridge, the scripted input, the mounted game, and the shared waits |
//! | [`mod@link`] | the dial, the handshake, the config frame and the command frames |
//! | [`mod@modules`] | each module: disarmed does nothing, its real trigger starts it, and it stops |
//! | [`mod@binds`] | keybind and action-bind dispatch, panic, and the stop paths |
//!
//! Every test waits on a deadline rather than a sleep, so a slow machine flakes into a
//! readable failure instead of a hang.

#[path = "runtime_e2e/binds.rs"]
mod binds;
#[path = "runtime_e2e/link.rs"]
mod link;
#[path = "runtime_e2e/modules.rs"]
mod modules;

use std::io::{BufRead, BufReader, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::atomic::{AtomicBool, AtomicI32, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use aoko_core::runtime::Runtime;
use aoko_platform::{
    InputBackend, InputEvent, Key, MouseButton, MouseState, PlatformError, Rect, WindowHandle,
    WindowInfo, WindowInspector,
};
use aoko_protocol::profile::Profile;

/// How long any wait may take before the test calls it a failure.
pub(crate) const DEADLINE: Duration = Duration::from_secs(20);

/// A fake bridge: one accepted connection, lines in and out.
///
/// It speaks the wire contract directly (`docs/rust/WIRE_CONTRACT.md`) — a capabilities frame
/// per connection, state frames on demand, and every line the host writes is captured — so the
/// production reader and writer are both exercised.
pub(crate) struct FakeBridge {
    address: std::net::SocketAddr,
    /// Every line the host wrote, in order.
    lines: Arc<Mutex<Vec<String>>>,
    /// The socket to write on, `None` until the host dialled.
    socket: Arc<Mutex<Option<TcpStream>>>,
    /// Raised when the test wants the peer to hang up.
    closed: Arc<AtomicBool>,
}

impl FakeBridge {
    /// Binds an ephemeral loopback port and accepts one connection on a worker thread.
    pub(crate) fn start() -> Self {
        let listener = TcpListener::bind("127.0.0.1:0").expect("bind");
        let address = listener.local_addr().expect("address");
        let lines = Arc::new(Mutex::new(Vec::new()));
        let socket = Arc::new(Mutex::new(None));
        let closed = Arc::new(AtomicBool::new(false));

        let reading = {
            let lines = Arc::clone(&lines);
            let socket = Arc::clone(&socket);
            let closed = Arc::clone(&closed);
            move || {
                let (stream, _) = match listener.accept() {
                    Ok(pair) => pair,
                    Err(error) => {
                        eprintln!("fake bridge accept failed: {error}");
                        return;
                    }
                };
                let reader = match stream.try_clone() {
                    Ok(reader) => BufReader::new(reader),
                    Err(error) => {
                        eprintln!("fake bridge clone failed: {error}");
                        return;
                    }
                };
                *socket.lock().expect("socket") = Some(stream);
                for line in reader.lines() {
                    if closed.load(Ordering::SeqCst) {
                        break;
                    }
                    match line {
                        Ok(line) => lines.lock().expect("lines").push(line),
                        Err(_) => break,
                    }
                }
            }
        };
        std::thread::Builder::new()
            .name("fake-bridge".to_owned())
            .spawn(reading)
            .expect("fake bridge thread");

        Self {
            address,
            lines,
            socket,
            closed,
        }
    }

    pub(crate) fn address(&self) -> std::net::SocketAddr {
        self.address
    }

    /// Writes one line to the host, waiting until it has dialled.
    pub(crate) fn send(&self, line: &str) {
        let deadline = Instant::now() + DEADLINE;
        loop {
            if let Some(stream) = self.socket.lock().expect("socket").as_mut() {
                stream
                    .write_all(format!("{line}\n").as_bytes())
                    .expect("write line");
                stream.flush().expect("flush");
                return;
            }
            assert!(Instant::now() < deadline, "the host never dialled");
            std::thread::sleep(Duration::from_millis(2));
        }
    }

    /// The `capabilities` frame a real bridge sends once per connection.
    pub(crate) fn handshake(&self, modules: &[&str]) {
        let list = modules
            .iter()
            .map(|module| format!("\"{module}\""))
            .collect::<Vec<_>>()
            .join(",");
        self.send(&format!(
            "{{\"type\":\"capabilities\",\"modules\":[{list}],\"settings\":[],\
\"state\":[],\"actions\":[\"account.getSession\",\"account.setSession\",\
\"account.restoreSession\",\"server.join\"]}}"
        ));
    }

    /// One `state` line carrying `in_world`, `gui_open` and a health value.
    pub(crate) fn state(&self, health: f32, in_world: bool, gui_open: bool) {
        self.send(&format!(
            "{{\"health\":{health},\"inWorld\":{in_world},\"guiOpen\":{gui_open},\
\"inGame\":{in_world}}}"
        ));
    }

    /// Every line the host has written that contains `needle`.
    pub(crate) fn written(&self, needle: &str) -> Vec<String> {
        self.lines
            .lock()
            .expect("lines")
            .iter()
            .filter(|line| line.contains(needle))
            .cloned()
            .collect()
    }

    /// Waits until the host has written a line containing `needle`.
    pub(crate) fn wait_for(&self, needle: &str) -> String {
        let deadline = Instant::now() + DEADLINE;
        loop {
            if let Some(line) = self.written(needle).into_iter().next() {
                return line;
            }
            assert!(
                Instant::now() < deadline,
                "the host never wrote {needle}: {:?}",
                self.lines.lock().expect("lines")
            );
            std::thread::sleep(Duration::from_millis(5));
        }
    }

    /// Hangs up, which is what the reader reports as `Disconnected`.
    pub(crate) fn drop_link(&self) {
        self.closed.store(true, Ordering::SeqCst);
        // A `take` drops one clone; the reader half keeps the connection alive until both ends
        // are shut, so the shutdown is what makes the reader see its end of stream.
        if let Some(stream) = self.socket.lock().expect("socket").take() {
            let _ = stream.shutdown(std::net::Shutdown::Both);
        }
    }
}

impl Drop for FakeBridge {
    fn drop(&mut self) {
        self.closed.store(true, Ordering::SeqCst);
    }
}

/// The scripted keyboard, mouse and injection surface.
///
/// `queue` is what the hook reports, `left`/`right` are the physical buttons
/// ([`LoopSense::physical_mouse`](aoko_core::loops::LoopSense::physical_mouse)), and `clicks`
/// counts the input the loops actually synthesised — which is how "the stream ran" and "the
/// stream stopped" are asserted without looking at a thread count.
///
/// The two container bodies drive a different half of the backend — absolute placement, a whole
/// press/release pair and the synthetic Shift — so those calls are recorded too, in order, and
/// `keys_held` is what `probe_key_state` answers for `EnsureShiftHeld`.
#[derive(Default)]
pub(crate) struct FakeInput {
    queue: Mutex<Vec<InputEvent>>,
    left: AtomicBool,
    right: AtomicBool,
    pub(crate) clicks: AtomicUsize,
    pub(crate) moved: AtomicI32,
    /// Every `move_to`, as the container bodies called it.
    moves: Mutex<Vec<(f32, f32)>>,
    /// Every whole press and release, as `(button, down)`.
    buttons: Mutex<Vec<(MouseButton, bool)>>,
    /// Every whole key press and release, as `(key, down)`.
    key_calls: Mutex<Vec<(Key, bool)>>,
    /// The keys a test says the user is physically holding.
    keys_held: Mutex<Vec<(Key, bool)>>,
    /// Where `mouse_position` says the pointer is; `None` before the first `move_to`.
    pointer: Mutex<Option<(i32, i32)>>,
}

impl FakeInput {
    pub(crate) fn new() -> Arc<Self> {
        Arc::new(Self::default())
    }

    pub(crate) fn push(&self, event: InputEvent) {
        self.queue.lock().expect("queue").push(event);
    }

    pub(crate) fn press(&self, key: Key) {
        self.push(InputEvent::KeyDown(key));
        self.push(InputEvent::KeyUp(key));
    }

    /// Holds or releases the physical left button, as the converted hook would report it.
    pub(crate) fn hold_left(&self, down: bool) {
        self.left.store(down, Ordering::SeqCst);
    }

    pub(crate) fn hold_right(&self, down: bool) {
        self.right.store(down, Ordering::SeqCst);
    }

    pub(crate) fn click_count(&self) -> usize {
        self.clicks.load(Ordering::SeqCst)
    }

    /// Makes `probe_key_state` report the key as physically held.
    ///
    /// The container bodies ask before every click (`EnsureShiftHeld`): a user already holding
    /// Shift is never claimed as a synthetic press. `None` is the default, which answers "up".
    pub(crate) fn hold_key(&self, key: Key, down: bool) {
        self.keys_held
            .lock()
            .expect("keys")
            .retain(|(known, _)| *known != key);
        if down {
            self.keys_held.lock().expect("keys").push((key, true));
        }
    }

    /// Where the pointer is, as the "before" of a container click's absolute placement.
    pub(crate) fn place_pointer(&self, x: i32, y: i32) {
        *self.pointer.lock().expect("pointer") = Some((x, y));
    }

    /// Every `move_to`, in order.
    pub(crate) fn moves(&self) -> Vec<(f32, f32)> {
        self.moves.lock().expect("moves").clone()
    }

    /// Every whole mouse press and release, in order, as `(button, down)`.
    pub(crate) fn buttons(&self) -> Vec<(MouseButton, bool)> {
        self.buttons.lock().expect("buttons").clone()
    }

    /// How many whole left-button presses were synthesised.
    pub(crate) fn press_count(&self) -> usize {
        self.buttons
            .lock()
            .expect("buttons")
            .iter()
            .filter(|(button, down)| *button == MouseButton::Left && *down)
            .count()
    }

    /// Every whole key press and release, in order, as `(key, down)`.
    pub(crate) fn key_edges(&self) -> Vec<(Key, bool)> {
        self.key_calls.lock().expect("key calls").clone()
    }
}

impl InputBackend for FakeInput {
    fn probe_mouse_state(&self) -> Option<MouseState> {
        Some(self.mouse_state())
    }

    /// Observable, and up unless a test says the key is held: the container bodies read this
    /// through `probe_key_state(Key::Shift)` before claiming a synthetic press.
    fn probe_key_state(&self, key: Key) -> Option<bool> {
        Some(
            self.keys_held
                .lock()
                .expect("keys")
                .iter()
                .any(|(known, down)| *known == key && *down),
        )
    }

    fn mouse_state(&self) -> MouseState {
        MouseState {
            left_down: self.left.load(Ordering::SeqCst),
            right_down: self.right.load(Ordering::SeqCst),
        }
    }

    fn key_state(&self, key: Key) -> bool {
        self.probe_key_state(key).unwrap_or(false)
    }

    fn click(&self, button: MouseButton) -> Result<(), PlatformError> {
        self.clicks.fetch_add(1, Ordering::SeqCst);
        self.buttons.lock().expect("buttons").push((button, true));
        self.buttons.lock().expect("buttons").push((button, false));
        Ok(())
    }

    fn move_relative(&self, dx: i32, _dy: i32) -> Result<(), PlatformError> {
        self.moved.fetch_add(dx, Ordering::SeqCst);
        Ok(())
    }

    /// Absolute placement, which is what the chest stealer and refill call before a press
    /// (`SetCursorPos`): recorded so a test can assert *which* slot was aimed at.
    fn move_to(&self, x: f32, y: f32) -> Result<(), PlatformError> {
        self.moves.lock().expect("moves").push((x, y));
        *self.pointer.lock().expect("pointer") = Some((x.round() as i32, y.round() as i32));
        Ok(())
    }

    fn button_down(&self, button: MouseButton) -> Result<(), PlatformError> {
        self.buttons.lock().expect("buttons").push((button, true));
        Ok(())
    }

    fn button_up(&self, button: MouseButton) -> Result<(), PlatformError> {
        self.buttons.lock().expect("buttons").push((button, false));
        Ok(())
    }

    fn key_press(&self, key: Key) -> Result<(), PlatformError> {
        self.key_calls.lock().expect("key calls").push((key, true));
        self.key_calls.lock().expect("key calls").push((key, false));
        Ok(())
    }

    fn key_down(&self, key: Key) -> Result<(), PlatformError> {
        self.key_calls.lock().expect("key calls").push((key, true));
        Ok(())
    }

    fn key_up(&self, key: Key) -> Result<(), PlatformError> {
        self.key_calls.lock().expect("key calls").push((key, false));
        Ok(())
    }

    fn mouse_position(&self) -> Option<(i32, i32)> {
        *self.pointer.lock().expect("pointer")
    }

    fn poll_events(&self, out: &mut Vec<InputEvent>) -> Result<(), PlatformError> {
        let mut queue = self.queue.lock().expect("queue");
        out.append(&mut queue);
        Ok(())
    }
}

/// A window surface with one game window in front.
pub(crate) struct FakeWindows {
    foreground: Option<WindowInfo>,
    cursor: Option<bool>,
}

impl FakeWindows {
    pub(crate) fn game() -> Arc<Self> {
        Arc::new(Self {
            foreground: Some(game_window()),
            cursor: Some(false),
        })
    }

    pub(crate) fn unfocused() -> Arc<Self> {
        Arc::new(Self {
            foreground: None,
            cursor: None,
        })
    }

    /// The same window with the pointer drawn, which is the menu guard's precondition
    /// (`clicker/tick.rs:91`): a GUI flag next to a hidden cursor is a ghosted GUI, and the
    /// clicker deliberately does not park for one.
    pub(crate) fn game_with_cursor() -> Arc<Self> {
        Arc::new(Self {
            foreground: Some(game_window()),
            cursor: Some(true),
        })
    }
}

/// The game window `game_is_foreground` demands: a Java process with a game title.
pub(crate) fn game_window() -> WindowInfo {
    WindowInfo {
        handle: WindowHandle(0x51),
        title: "Minecraft 1.8.9".to_owned(),
        class_name: Some("LWJGL".to_owned()),
        pid: Some(4242),
        process_name: Some("javaw.exe".to_owned()),
        bounds: Rect::default(),
    }
}

impl WindowInspector for FakeWindows {
    fn enumerate(&self) -> Result<Vec<WindowInfo>, PlatformError> {
        Ok(self.foreground.iter().cloned().collect())
    }

    fn foreground(&self) -> Result<Option<WindowInfo>, PlatformError> {
        Ok(self.foreground.clone())
    }

    fn client_bounds(&self, _handle: WindowHandle) -> Result<Rect, PlatformError> {
        // A real client area, not `Rect::default()`: the container bodies map a slot through
        // it (`WindowDetection.GetMinecraftClientRectOnScreen`), and an empty rect reads as
        // "the window reports nothing", which parks them. 1600x900 at the origin is the
        // `screenWidth`/`screenHeight` the state frames below publish, so a slot's own
        // coordinates are its screen coordinates.
        Ok(Rect {
            x: 0,
            y: 0,
            width: 1600,
            height: 900,
        })
    }

    fn cursor_visible(&self) -> Option<bool> {
        self.cursor
    }
}

/// A runtime dialled into `bridge`, with the fake surfaces installed and supervision on.
pub(crate) fn mounted(bridge: &FakeBridge, windows: Arc<FakeWindows>) -> (Runtime, Arc<FakeInput>) {
    let mut runtime = Runtime::headless();
    let input = FakeInput::new();
    runtime.install_platform(Arc::clone(&input) as Arc<dyn InputBackend>, Some(windows));
    runtime.connect_bridge_at(bridge.address());
    runtime.start_supervision();
    (runtime, input)
}

/// Waits until `check` is true.
pub(crate) fn wait_until(what: &str, mut check: impl FnMut() -> bool) {
    let deadline = Instant::now() + DEADLINE;
    while !check() {
        assert!(Instant::now() < deadline, "gave up waiting for {what}");
        std::thread::sleep(Duration::from_millis(5));
    }
}

// ---------------------------------------------------------------------------
// The two paths the phase-3 review found unwired: a profile reaching the loop supervisor, and
// the `moduleAction` request id sequence the two sending binds share.
// ---------------------------------------------------------------------------

/// Every `requestId` the host has written, in order.
fn request_ids(bridge: &FakeBridge) -> Vec<u32> {
    bridge
        .written("\"requestId\":")
        .into_iter()
        .filter_map(|line| {
            line.split("\"requestId\":")
                .nth(1)?
                .split([',', '}'])
                .next()?
                .parse()
                .ok()
        })
        .collect()
}

/// A profile reaches the supervisor: the switch set it seeds is what starts and stops the loop
/// bundle.
///
/// `Runtime::apply_profile` is the one path a profile takes (`update_profile` and `load_config`
/// both call it), and the controller's apply step writes the switches *behind* the supervisor's
/// back. Without the reconcile that follows it, a config enabling a loop module left every body
/// parked: the module read on and nothing clicked until some unrelated press reconciled again.
#[test]
fn a_loaded_profile_starts_and_stops_the_loop_bundle() {
    let mut runtime = Runtime::headless();
    runtime.install_platform(FakeInput::new(), None);
    runtime.start_supervision();
    assert_eq!(runtime.loops_owned(), 0, "a default profile runs nothing");

    let mut profile = Profile::default();
    profile.refill_enabled = true;
    runtime.apply_profile(profile);
    assert!(
        runtime.module_enabled("refill"),
        "the apply seeded the switch"
    );
    assert_eq!(
        runtime.loops_owned(),
        7,
        "the loaded switch started all seven bodies: {:?}",
        runtime.loop_names()
    );

    runtime.apply_profile(Profile::default());
    assert!(
        !runtime.module_enabled("refill"),
        "the all-off profile cleared the switch"
    );
    assert_eq!(runtime.loops_owned(), 0, "and the bundle stopped");
    assert!(runtime.loop_names().is_empty());
}

/// Both sending binds draw from **one** `moduleAction` request id sequence
/// (`Interlocked.Increment(ref _nextActionRequestId)`, `GameStateClient.cs:111-139`,
/// `docs/rust/WIRE_CONTRACT.md:266-271`): alternating AutoRod and Throwpot presses must produce
/// 1, 2, 3, 4, never a repeat.
///
/// A counter per bind is the defect this pins. The bridge acknowledges by the last id it saw and
/// ignores anything lower, so a repeated number makes the second acknowledgement look stale and
/// the frame it belonged to stays pending.
#[test]
fn the_action_binds_draw_strictly_increasing_request_ids() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["autorod", "throwpot"]);
    bridge.state(20.0, true, false);
    wait_until("the bridge to advertise both action modules", || {
        runtime.module_supported("autorod") && runtime.module_supported("throwpot")
    });
    wait_until("the state frame to reach the store", || {
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| snapshot.state.in_world)
    });
    runtime.controller().update_profile(|profile| {
        profile.auto_rod_action_key = 0x52;
        profile.throwpot_action_key = 0x54;
        true
    });
    // The card's toggles. Both action gates read the live switch set, so the profile's saved
    // booleans are irrelevant here — and stale by default.
    runtime.set_module_enabled("autorod", true);
    runtime.set_module_enabled("throwpot", true);

    // Rod, pot, rod, pot — two presses each, so a per-bind counter would emit 1, 1, 2, 2.
    for key in ['r', 't', 'r', 't'] {
        input.push(InputEvent::KeyDown(Key::Char(key)));
        runtime.poll_module_keys();
        input.push(InputEvent::KeyUp(Key::Char(key)));
        runtime.poll_module_keys();
    }

    wait_until("four request ids on the wire", || {
        request_ids(&bridge).len() >= 4
    });
    assert_eq!(
        request_ids(&bridge),
        vec![1, 2, 3, 4],
        "the two binds must share one sequence: {:?}",
        bridge.written("\"requestId\":")
    );
}

/// The chest stealer clicks the slot the bridge reported: the whole path, from the `state` line
/// through the production sense and the window inspector's client rect to the press and the
/// synthetic Shift.
#[test]
fn the_chest_stealer_clicks_a_slot_the_bridge_reported() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["cheststealer"]);
    bridge.send(
        "{\"health\":20.0,\"inWorld\":true,\"guiOpen\":true,\"chestStealerState\":\
{\"ready\":true,\"physical\":true,\"windowId\":7,\"screenWidth\":1600,\"screenHeight\":900,\
\"slots\":[{\"index\":0,\"slotNumber\":1,\"x\":400,\"y\":300}]}}",
    );
    wait_until("the container state to reach the store", || {
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| snapshot.state.chest_stealer_state.is_some())
    });

    // The pointer starts far from the slot, so the placement the body makes is the slot's own
    // coordinate rather than the rect centre it would fall back on without a cursor.
    input.place_pointer(0, 0);
    runtime.set_module_enabled("cheststealer", true);
    wait_until("a click on the reported slot", || input.press_count() > 0);
    // The switch off stops the bundle, which is also what releases the synthetic Shift
    // (`ChestStealerController.cs:203-206`). Doing it here freezes the run on the click under
    // test: one slot is one cooldown, so a second press would be a different assertion.
    runtime.set_module_enabled("cheststealer", false);

    assert_eq!(input.press_count(), 1, "one press per slot and cooldown");
    let moves = input.moves();
    let first = moves.first().copied().expect("the body placed the cursor");
    assert!(
        (first.0 - 400.0).abs() <= 2.0 && (first.1 - 300.0).abs() <= 2.0,
        "the click was not mapped onto the reported slot: {moves:?}"
    );
    assert_eq!(
        input.buttons().first(),
        Some(&(MouseButton::Left, true)),
        "the first button call is a left press: {:?}",
        input.buttons()
    );
    let keys = input.key_edges();
    assert!(
        keys.contains(&(Key::Shift, true)),
        "the click has to be a Shift-click: {keys:?}"
    );
    assert_eq!(
        keys.last(),
        Some(&(Key::Shift, false)),
        "the body gave the synthetic Shift back: {keys:?}"
    );
}

/// A Shift the user is already holding is never claimed: `EnsureShiftHeld` short-circuits on a
/// genuine press (`ChestStealerController.cs:300-316`), so the body neither sends a synthetic
/// press nor a release of a key it does not own.
#[test]
fn the_chest_stealer_leaves_a_genuine_shift_alone() {
    let bridge = FakeBridge::start();
    let (mut runtime, input) = mounted(&bridge, FakeWindows::game());
    bridge.handshake(&["cheststealer"]);
    bridge.send(
        "{\"health\":20.0,\"inWorld\":true,\"guiOpen\":true,\"chestStealerState\":\
{\"ready\":true,\"physical\":true,\"windowId\":7,\"screenWidth\":1600,\"screenHeight\":900,\
\"slots\":[{\"index\":0,\"slotNumber\":1,\"x\":400,\"y\":300}]}}",
    );
    wait_until("the container state to reach the store", || {
        runtime
            .controller()
            .store()
            .snapshot()
            .is_some_and(|snapshot| snapshot.state.chest_stealer_state.is_some())
    });
    // The user is holding Shift themselves.
    input.hold_key(Key::Shift, true);

    runtime.set_module_enabled("cheststealer", true);
    wait_until("a click on the reported slot", || input.press_count() > 0);
    runtime.set_module_enabled("cheststealer", false);

    assert!(
        input.key_edges().is_empty(),
        "the body sent a synthetic Shift over a genuine one: {:?}",
        input.key_edges()
    );
}
