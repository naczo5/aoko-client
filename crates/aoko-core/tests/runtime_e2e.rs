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
#[derive(Default)]
pub(crate) struct FakeInput {
    queue: Mutex<Vec<InputEvent>>,
    left: AtomicBool,
    right: AtomicBool,
    pub(crate) clicks: AtomicUsize,
    pub(crate) moved: AtomicI32,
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
}

impl InputBackend for FakeInput {
    fn probe_mouse_state(&self) -> Option<MouseState> {
        Some(self.mouse_state())
    }

    fn mouse_state(&self) -> MouseState {
        MouseState {
            left_down: self.left.load(Ordering::SeqCst),
            right_down: self.right.load(Ordering::SeqCst),
            ..MouseState::default()
        }
    }

    fn key_state(&self, _key: Key) -> bool {
        false
    }

    fn click(&self, _button: MouseButton) -> Result<(), PlatformError> {
        self.clicks.fetch_add(1, Ordering::SeqCst);
        Ok(())
    }

    fn move_relative(&self, dx: i32, _dy: i32) -> Result<(), PlatformError> {
        self.moved.fetch_add(dx, Ordering::SeqCst);
        Ok(())
    }

    fn key_press(&self, _key: Key) -> Result<(), PlatformError> {
        Ok(())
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
        Ok(Rect::default())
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
