use aoko_platform::InputBackend;
use aoko_platform::InputEvent;
use aoko_platform::Key;
use aoko_platform::MouseButton;
use aoko_platform::MouseState;
use aoko_platform::PlatformError;
use aoko_platform::WindowInspector;
use std::sync::Arc;

use crate::app::StateStore;

/// Why a synthetic action is refused by the foreground gate.
const GAME_NOT_FOREGROUND: &str = "the game is not the confirmed foreground window";

/// Whether the game is the foreground window.
///
/// Two facts, both required. The title test first: the foreground window's title
/// must contain one of the managed `GameTitles` (`Minecraft`, `Lunar Client`,
/// `Badlion`, ordinal substring), which is [`aoko_platform::is_game_window`] and
/// `WindowDetection.IsMinecraftActive`'s test (`WindowDetection.cs:184-204`).
///
/// Then the process name, when the backend could resolve one. The managed host
/// is title-only, but the port's window sources answer for every top-level
/// window, not just the game's own, so the name is the second factor that keeps
/// a browser tab or an editor titled `Minecraft 1.8.9` from passing. A name is
/// accepted when it is a JVM launcher (`java`, `javaw`, and their `.exe`
/// spellings, plus the `*-legacygl` copies OneLauncher (OneClient) patches for
/// legacy Intel GPUs) or a known game client's executable — Lunar Client, Badlion and
/// Feather run the game as their own executable, and requiring a JVM name there locked
/// every keybind, action bind and synthetic click out of those clients. OneClient's
/// game is always a JVM OneLauncher spawned (`oneclient_core/src/game/launch.rs`),
/// so its only new names are the JVM ones, and the launcher app itself
/// (`oneclient_app.exe`) is a Rust binary that keeps the JVM requirement
/// (`is_game_process_name` below). An unreadable name (`process_name: None`, a
/// permission-restricted `/proc`, a Wine/Proton wrapper) is not evidence against
/// the title, so it passes: exactly one unverifiable fact, and the title already
/// matched.
///
/// What the pair still catches: a focused IDE on a mod workspace
/// (`fabric-mod-template - IntelliJ IDEA`) names no game and is refused. What it
/// cannot catch — an editor whose *project* is called `minecraft-…` — is a
/// residual of the managed rule too, so this port inherits it rather than
/// inventing an IDE blocklist; closing it needs the managed cached-handle
/// comparison against a full window enumeration, which is
/// `select_loop_surfaces`' window surface and not this function.
///
/// A missing window surface, a foreground the backend cannot read, and a window with no title
/// all answer `false`: this is still a guard, so it fails closed.
///
/// `injected_pid` is the third fact, and the one that separates two games. The title and the
/// process name are *identical* for two Minecraft windows — same launcher, same title, same JVM
/// name — so on a machine with two open, the pair above passes for whichever one the user
/// focused. That is the wrong window to act on: a Chest Stealer or Refill holds a container it
/// read out of the *injected* client, and a shift-click sent to the other window moves whatever
/// that window's cursor is over. So when the session knows which process its bridge lives in
/// ([`crate::app::StateStore::injected_pid`], recorded by the press that injected), the
/// foreground window has to be that process. `None` — nothing injected, or the session ended —
/// keeps the title-and-name rule exactly as it was, which is the only rule available for a bridge
/// that was already in the game when this session started.
///
/// A foreground window that names no pid while a target is known is refused, not accepted: the
/// backend could not answer the one question this check is about, and the other window is a real
/// possibility.
#[must_use]
pub fn game_is_foreground(windows: &dyn WindowInspector, injected_pid: Option<u32>) -> bool {
    let Ok(Some(foreground)) = windows.foreground() else {
        return false;
    };
    if !aoko_platform::is_game_window(&foreground) {
        return false;
    }
    // The pid's own window, or nothing. `Some(0)` is the shared cell's "unknown" and is the
    // same as no target at all.
    if let Some(target) = injected_pid.filter(|pid| *pid != 0) {
        if foreground.pid != Some(target) {
            return false;
        }
    }
    // The title alone is not the managed rule, and it is not safe on its own: a browser tab or an
    // editor titled `Minecraft 1.8.9` passes it, and the only thing between that window and a
    // synthetic click would be this function. `WindowDetection.IsMinecraftActive` pairs the title
    // with a live `FindMinecraftWindow` target; the port pairs it with the JVM name test.
    //
    // The *unknown* case is the one that used to be wrong. Requiring `is_jvm` outright meant a
    // client whose process name the backend could not resolve (`process_name: None` — a protected
    // process, a handle without query rights) was treated as "not the game", and every module
    // silently stopped acting in a real session. An unreadable name is not evidence against the
    // title, so it passes: exactly one unverifiable fact, and the title already matched.
    match foreground.process_name.as_deref() {
        Some(name) if !name.is_empty() => is_game_process_name(name),
        _ => true,
    }
}

/// The process names of the known Minecraft clients beyond the JVM launchers.
///
/// Lunar Client, Badlion and Feather run the game as their own executable, so
/// a window owned by one of them passes the title test and would still fail a
/// JVM-only name test. Everything else keeps the JVM requirement.
const GAME_CLIENT_NAME_MARKERS: &[&str] = &["lunar", "badlion", "feather"];

/// Whether a resolved process name belongs to a client the gate accepts.
///
/// A JVM launcher name, or an executable whose name carries one of the known
/// client markers. Anything else — `explorer.exe`, `chrome.exe`, an editor —
/// is rejected even when the window title matched.
fn is_game_process_name(name: &str) -> bool {
    let lowered = name.to_ascii_lowercase();
    aoko_platform::is_java_process_name(&lowered)
        || GAME_CLIENT_NAME_MARKERS
            .iter()
            .any(|marker| lowered.contains(marker))
}

/// `InputHooks.IsAnyGameScreenOpen` (`InputHooks.cs:166-175`): whether the game is showing a
/// screen rather than gameplay.
///
/// Two facts, either of which is a screen: the `GuiOpen` flag, and a `screenName` that names
/// something. `none`, `unknown` and an empty name are the bridge's own words for "no screen" —
/// `unknown` is `GameState`'s default (`aoko-protocol/src/state.rs:26-28`), so a frame that
/// carries no screen name does not count as one.
#[must_use]
pub(crate) fn any_game_screen_open(state: &aoko_protocol::state::GameState) -> bool {
    if state.gui_open {
        return true;
    }
    let screen = state.screen_name.trim();
    !(screen.is_empty()
        || screen.eq_ignore_ascii_case("none")
        || screen.eq_ignore_ascii_case("unknown"))
}

/// The platform input backend, gated on the game being confirmed foreground.
///
/// Every acting call asks [`game_is_foreground`] first and is refused with a classified
/// `unsupported` when it answers no, so a window that took focus between two ticks cannot receive
/// a synthetic click. Observation calls pass through untouched — they cannot act, and a hold
/// guard must still see whether a button is down — and so do the two release calls
/// (`button_up`, `key_up`), because a focus change must never leave a button or a key held.
///
/// The check costs one `WindowInspector::foreground` per acting call — one X11 round trip plus a
/// `/proc` read on Linux — which is once per click or key press, never once per tick.
pub(crate) struct ForegroundGated {
    pub(crate) platform: Arc<dyn InputBackend>,
    pub(crate) windows: Arc<dyn WindowInspector>,
    /// The store the target pid is read from, per acting call.
    ///
    /// Held rather than copied: the press that injects and the gate that acts are on different
    /// threads, and a pid copied at construction would be the one from before any injection.
    pub(crate) store: Arc<StateStore>,
}

impl ForegroundGated {
    /// The confirmation, evaluated fresh for every acting call rather than cached.
    pub(crate) fn confirmed(&self) -> bool {
        game_is_foreground(self.windows.as_ref(), self.store.injected_pid())
    }

    /// `Ok` when the game is confirmed foreground, otherwise the classified refusal.
    pub(crate) fn require_game(&self) -> Result<(), PlatformError> {
        if self.confirmed() {
            Ok(())
        } else {
            Err(PlatformError::unsupported(GAME_NOT_FOREGROUND))
        }
    }
}

impl InputBackend for ForegroundGated {
    fn physical_motion_reader(&self) -> Option<Box<dyn FnMut() -> (i32, i32) + '_>> {
        self.platform.physical_motion_reader()
    }

    fn probe_mouse_state(&self) -> Option<MouseState> {
        self.platform.probe_mouse_state()
    }

    fn probe_key_state(&self, key: Key) -> Option<bool> {
        self.platform.probe_key_state(key)
    }

    fn mouse_state(&self) -> MouseState {
        self.platform.mouse_state()
    }

    fn key_state(&self, key: Key) -> bool {
        self.platform.key_state(key)
    }

    fn mouse_position(&self) -> Option<(i32, i32)> {
        self.platform.mouse_position()
    }

    fn poll_events(&self, out: &mut Vec<InputEvent>) -> Result<(), PlatformError> {
        self.platform.poll_events(out)
    }

    fn click(&self, button: MouseButton) -> Result<(), PlatformError> {
        self.require_game()?;
        self.platform.click(button)
    }

    fn move_relative(&self, dx: i32, dy: i32) -> Result<(), PlatformError> {
        self.require_game()?;
        self.platform.move_relative(dx, dy)
    }

    /// Gated like every other acting call, and it has to be spelled out here rather than
    /// inherited.
    ///
    /// `InputBackend::move_to`'s default refuses (a backend has to opt in to placing the
    /// cursor), so leaving this unoverridden would hand the chest stealer an `Unsupported`
    /// on a machine where the platform backend implements it: the module would park at the
    /// pre-move guard forever with no error a user could see. The gate is the same one
    /// `click` uses — an absolute move is a click's first half.
    fn move_to(&self, x: f32, y: f32) -> Result<(), PlatformError> {
        self.require_game()?;
        self.platform.move_to(x, y)
    }

    fn key_press(&self, key: Key) -> Result<(), PlatformError> {
        self.require_game()?;
        self.platform.key_press(key)
    }

    fn button_down(&self, button: MouseButton) -> Result<(), PlatformError> {
        self.require_game()?;
        self.platform.button_down(button)
    }

    fn key_down(&self, key: Key) -> Result<(), PlatformError> {
        self.require_game()?;
        self.platform.key_down(key)
    }

    /// Not gated: a release must always be attempted, or a focus change mid-hold would strand a
    /// button down in whatever application has it.
    fn button_up(&self, button: MouseButton) -> Result<(), PlatformError> {
        self.platform.button_up(button)
    }

    /// Not gated, for the same reason as [`ForegroundGated::button_up`]'s note: a held key must
    /// never be stranded.
    fn key_up(&self, key: Key) -> Result<(), PlatformError> {
        self.platform.key_up(key)
    }
}
