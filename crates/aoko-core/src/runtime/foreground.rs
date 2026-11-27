use std::sync::Arc;
use aoko_platform::InputBackend;
use aoko_platform::InputEvent;
use aoko_platform::Key;
use aoko_platform::MouseButton;
use aoko_platform::MouseState;
use aoko_platform::PlatformError;
use aoko_platform::WindowInspector;

/// Why a synthetic action is refused by the foreground gate.
const GAME_NOT_FOREGROUND: &str = "the game is not the confirmed foreground window";

/// Whether the game is the foreground window, by the managed rule.
///
/// `WindowDetection.IsMinecraftActive` (`WindowDetection.cs:184-204`) is **title-only**: the
/// foreground window is the game when its title contains one of `GameTitles` (`Minecraft`,
/// `Lunar Client`, `Badlion`, ordinal substring). [`aoko_platform::is_game_window`] is that
/// rule, and it is the whole test here.
///
/// **The process-name half was this port's addition and is deliberately gone.** The guard used
/// to require `foreground.is_jvm()` as well. The managed host never required it on the acting
/// path — the click loop, the four assist loops and both container controllers gate on
/// `IsMinecraftActive`/`IsMinecraftForeground`, both title-based — so a client whose process
/// name the platform cannot resolve (a permission-restricted `/proc`, a Wine/Proton wrapper, a
/// renamed launcher) passed the managed check and failed this one: every loop parked, every
/// synthetic click was refused, and the only symptom was a module that did nothing. Parity wins
/// over the extra strictness here because the strictness was never in the reference.
///
/// The case the pair used to catch is still caught by the title test, which is why it is kept:
/// a focused IDE on a mod workspace (`fabric-mod-template - IntelliJ IDEA`) names no game and is
/// refused. What a title test cannot catch — an editor whose *project* is called `minecraft-…`
/// — is a residual of the managed rule too, so this port inherits it rather than inventing an
/// IDE blocklist; closing it needs the managed cached-handle comparison against a full window
/// enumeration, which is `select_loop_surfaces`' window surface and not this function.
///
/// A missing window surface, a foreground the backend cannot read, and a window with no title
/// all answer `false`: this is still a guard, so it fails closed.
#[must_use]
pub fn game_is_foreground(windows: &dyn WindowInspector) -> bool {
    let Ok(Some(foreground)) = windows.foreground() else {
        return false;
    };
    if !aoko_platform::is_game_window(&foreground) {
        return false;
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
        Some(name) if !name.is_empty() => aoko_platform::is_java_process_name(name),
        _ => true,
    }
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
}

impl ForegroundGated {
    /// The confirmation, evaluated fresh for every acting call rather than cached.
    pub(crate) fn confirmed(&self) -> bool {
        game_is_foreground(self.windows.as_ref())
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
