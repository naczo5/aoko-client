use crate::runtime::foreground::any_game_screen_open;
use crate::runtime::foreground::game_is_foreground;
use crate::runtime::Runtime;
use aoko_platform::InputEvent;
use aoko_platform::MouseButton;
use aoko_protocol::module_catalog::{self as module_catalog};
use std::sync::Arc;

/// How many keys and mouse buttons [`Runtime::poll_module_keys`] will believe are held at once.
///
/// One entry per press whose release has not been seen yet. A human holds a few keys; the cap
/// exists for the case where a release never arrives — the hook's queue is fixed-capacity
/// (`windows/input.rs::EVENT_CAPACITY`), so a stall long enough to overflow it drops events,
/// and a dropped `KeyUp` or `ButtonUp` would otherwise cost that control's bind for the rest of
/// the session. Past the cap the oldest press is forgotten, which is the recoverable direction:
/// the key dispatches again on its next press instead of never.
const MAX_HELD_KEYS: usize = 16;

/// The managed virtual key of one mouse button, `VK_LBUTTON`..`VK_XBUTTON2`.
///
/// `Aoko/Core/InputHooks.cs:40-44` and `:429-448` are the reference: the mouse hook reported the
/// button as one of these five codes, the capture stores the same number
/// (`components/keybind_capture.rs::mouse_virtual_key`), and `views::keybind_text` names them one
/// by one because they are not contiguous — `0x03` is `VK_CANCEL` and names no button. A mouse bind
/// is therefore written into `Profile::module_keys` in the same table, and as the same code, as a
/// keystroke.
///
/// The arm is the whole enumeration on purpose: a button the platform starts reporting has to be
/// given a code here rather than falling into a wildcard that no bind could ever match.
#[must_use]
pub(crate) fn mouse_virtual_key(button: MouseButton) -> i32 {
    match button {
        MouseButton::Left => 0x01,
        MouseButton::Right => 0x02,
        MouseButton::Middle => 0x04,
        MouseButton::X1 => 0x05,
        MouseButton::X2 => 0x06,
    }
}

/// What a pending keybind capture is for.
///
/// The host stores the code it receives in the matching profile field, which is why the target
/// is named here rather than in the UI: a capture that did not say where its answer goes would
/// hand back a number the caller has to guess about.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum KeyCapture {
    /// A module's `keybind` button: `Profile.ModuleKeys[id]`.
    Module(String),
    /// An action bind: `Profile.AutoRodActionKey`, `Profile.ThrowpotActionKey` or
    /// `Profile.BlockInActionKey`.
    Action(String),
}

impl KeyCapture {
    /// The target as the IPC surface spells it: a module id, or `action:<name>`.
    #[must_use]
    pub fn target(&self) -> String {
        match self {
            Self::Module(module) => module.clone(),
            Self::Action(action) => format!("action:{action}"),
        }
    }
}

impl Runtime {
    /// One frame's worth of module keybind edges, dispatched to the controller.
    ///
    /// This is the managed `KeyboardProc`'s module loop (`InputHooks.cs:406-420`) with the
    /// hook's thread replaced by the frame: drain the queue, and for each press find the
    /// module whose saved virtual key it is and toggle it. Nothing else in the app drains
    /// `InputBackend::poll_events`, so without this every key the user bound to a module
    /// (`Profile::module_keys`, the managed `InputHooks.ModuleKeys` table) does nothing.
    ///
    /// A press is a keystroke *or* a mouse button. The managed mouse hook reported
    /// `VK_LBUTTON`..`VK_XBUTTON2` and the capture stores those same five codes, so a mouse bind
    /// lives in `Profile::module_keys` beside every keystroke bind and takes the same two steps
    /// here — `mouse_virtual_key` gives the code, and the latch and the lookup do not care which
    /// family it came from. Dropping the button events left those binds storable and dead.
    ///
    /// Five properties are load-bearing, and each one is a way this can be wrong:
    ///
    /// * **One dispatch per physical press.** A held key repeats (`WM_KEYDOWN` auto-repeat on
    ///   Windows, evdev `value == 2` on Linux) and a module is a toggle, so repeats are dropped
    ///   through `keys_held` rather than flipping the switch dozens of times a
    ///   second. The managed host repeated, because it had no latch either; a module that
    ///   flickers is the bug a user reports, not the behaviour to match.
    /// * **The comparison is a virtual key**, through `Key::virtual_key` for a keystroke and
    ///   `mouse_virtual_key` for a button, because a `Key` is a spelling: the Windows hook
    ///   says `Key::Other(0x41)`, evdev says `Key::Char('a')` and a capture stores `0x41`.
    ///   Comparing the values made a letter bind fire on neither observer.
    /// * **The managed guard comes first.** `ShouldBlockModuleKeybinds` (`:340-352`) blocks
    ///   module keybinds unless the game is the foreground window, and when the bridge is
    ///   connected, unless no game screen is open. That is what stops a bound letter toggling a
    ///   module while the user types it into this window's own search box, and it is why a bind
    ///   does nothing while a chest is open — as in the host.
    /// * **Nothing is consumed.** The port reads the hook and leaves the keystroke alone:
    ///   `keyboard_proc` passes every event to `CallNextHookEx`, so a bind never eats the game's
    ///   own key. There is nothing here to undo, and this note is what keeps it that way.
    /// * **No allocation per frame.** The queue and the held set are reused buffers, and the
    ///   binds are read from the live profile by scanning it — a clone per frame would be a
    ///   `String` per module at the frame rate, for a table whose keys are `i32`.
    ///
    /// Returns how many switches were flipped, which is what tells the caller whether a
    /// repaint is needed. A refusal is silent, as in the managed host: an unbound code, a
    /// module the bridge does not advertise, and a dev-only module with dev mode off are all
    /// keys that do nothing.
    pub fn poll_module_keys(&mut self) -> usize {
        // The reader masks before bumping this revision. Reconcile before the input-backend
        // early return so a narrowed table also stops loops in a headless runtime.
        let revision = self.controller.store().capabilities_revision();
        if revision != self.last_capabilities_revision {
            self.last_capabilities_revision = revision;
            self.reconcile_loops();
        }

        let Some(input) = self
            .platform
            .as_ref()
            .map(|platform| Arc::clone(&platform.input))
        else {
            return 0;
        };

        let mut events = std::mem::take(&mut self.key_events);
        events.clear();
        if let Err(error) = input.poll_events(&mut events) {
            tracing::debug!(%error, "global input hook could not be drained");
            self.key_events = events;
            return 0;
        }
        if events.is_empty() {
            self.key_events = events;
            return 0;
        }

        let mut flipped = 0;
        for event in &events {
            match event {
                InputEvent::KeyDown(key) => {
                    if let Some(code) = key.virtual_key() {
                        // A capture owns the next press and nothing else: the keystroke that
                        // records a bind must not also toggle the module it is being bound to.
                        if self.capture_press(code) {
                            continue;
                        }
                        if self.press_virtual_key(code) {
                            flipped += 1;
                        }
                    }
                }
                InputEvent::KeyUp(key) => {
                    if let Some(code) = key.virtual_key() {
                        self.release_virtual_key(code);
                    }
                }
                // A mouse bind is one of the managed pseudo-keys: the capture stores
                // `VK_LBUTTON`..`VK_XBUTTON2` for these buttons and the profile holds that code,
                // so a button is the same two steps a key takes — one latch, one bind lookup.
                // The arm is the whole enumeration rather than a wildcard, so a button the
                // platform starts reporting cannot be dropped here in silence.
                InputEvent::ButtonDown(button) => {
                    // Left and Right are gameplay buttons: they dispatch, they are
                    // never captured. Only the side and middle buttons are.
                    let capturable = !matches!(button, MouseButton::Left | MouseButton::Right);
                    if capturable && self.capture_press(mouse_virtual_key(*button)) {
                        continue;
                    }
                    if self.press_virtual_key(mouse_virtual_key(*button)) {
                        flipped += 1;
                    }
                }
                InputEvent::ButtonUp(button) => {
                    self.release_virtual_key(mouse_virtual_key(*button));
                }
                // The pointer position rides the same queue and names no bind.
                InputEvent::MouseMove { .. } => {}
            }
        }

        self.key_events = events;
        // An action frame is a repaint too: the card shows the pending request.
        flipped + self.take_action_frames()
    }

    /// Arms the next press for a bind capture instead of dispatching it.
    ///
    /// The managed host captured a key by letting the next `KeyDown` in its own hook handler
    /// become the bind (`InputHooks.CaptureKey`), which is why the capture lives on this path
    /// and not in the UI: a mouse side button only exists as the pseudo-key `0x05`/`0x06`
    /// here, and a WebView has no such code. [`Runtime::poll_module_keys`] hands the press to
    /// this and returns before any dispatch, so binding a module never toggles it.
    pub fn begin_key_capture(&mut self, target: KeyCapture) {
        self.capture = Some(target);
    }

    /// Drops a pending capture, leaving the next press to dispatch as usual.
    pub fn cancel_key_capture(&mut self) {
        self.capture = None;
    }

    /// What the pending capture is for, so a UI can label its prompt.
    #[must_use]
    pub fn capture_target(&self) -> Option<&KeyCapture> {
        self.capture.as_ref()
    }

    /// Takes the captured press, if the hook has delivered one since the request.
    ///
    /// One-shot: the capture is disarmed when the press arrives, so a caller that misses the
    /// value cannot keep re-recording on every key. The code is the virtual-key code the
    /// profile stores, mouse buttons included; `Escape` is `0x1B` and the caller decides that
    /// it means "unbind" rather than storing it as a bind.
    pub fn take_captured_key(&mut self) -> Option<(KeyCapture, i32)> {
        self.captured.take()
    }

    /// Receives a non-repeating keydown from the focused control panel. Only the
    /// panel knows which keys belong to a text field, overlay or search. The
    /// global hook stays game-only for dispatch and still captures mouse buttons.
    pub fn window_key(&mut self, code: i32, target: Option<&str>) {
        if !(8..=255).contains(&code) {
            return;
        }
        if let Some(target) = target {
            // A late copy of a hook capture must never become a toggle.
            if self.capture.as_ref().is_some_and(|c| c.target() == target) {
                self.capture_press(code);
            }
            return;
        }
        if self.capture.is_some() || self.captured.is_some() {
            return;
        }
        let store = self.controller.store();
        if store.is_connected()
            && store
                .snapshot()
                .is_none_or(|snapshot| any_game_screen_open(&snapshot.state))
        {
            return;
        }
        // Panic is managed locally and has no bridge capability. Action binds
        // remain game-only. The WebView filters repeats before forwarding.
        if self.is_panic_key(code) {
            self.panic();
        } else {
            self.dispatch_module_key(code, true);
        }
    }

    /// The hook and the WebView share one claim. Latch even a captured key so
    /// its delayed hook down and repeats stay silent until the physical up.
    fn capture_press(&mut self, code: i32) -> bool {
        let Some(target) = self.capture.take() else {
            return false;
        };
        self.latch_key(code);
        self.captured = Some((target, code));
        true
    }

    fn latch_key(&mut self, code: i32) -> bool {
        if self.keys_held.contains(&code) {
            return false;
        }
        if self.keys_held.len() >= MAX_HELD_KEYS {
            self.keys_held.remove(0);
        }
        self.keys_held.push(code);
        true
    }

    /// Feed actions and toggles only on the first down, including after capture.
    fn press_virtual_key(&mut self, code: i32) -> bool {
        if !self.latch_key(code) {
            return false;
        }
        if self.is_panic_key(code) && self.module_keybinds_allowed() {
            return self.dispatch_panic_key();
        }
        let _ = self.dispatch_action_key(code, true);
        self.dispatch_module_key(code, false)
    }

    /// The release of a virtual key or a mouse button, which re-arms its next press.
    fn release_virtual_key(&mut self, code: i32) {
        if let Some(index) = self.keys_held.iter().position(|held| *held == code) {
            self.keys_held.swap_remove(index);
        }
        // The release edge belongs to the action binds too: the AutoRod frame is what un-holds
        // the rod, and the panic latch has to re-arm for the next press.
        self.dispatch_action_key(code, false);
        if self.is_panic_key(code) {
            self.release_panic_key();
        }
    }

    /// Whether `code` is the panic bind.
    ///
    /// Panic has no [`aoko_protocol::module_catalog::EnabledFlag`] — `flag_for_id("panic")` is
    /// `None` — so it is read out of the live module-key table by name, which is where
    /// `Profile.ModuleKeys["panic"]` puts it, rather than through `flip_module`.
    fn is_panic_key(&self, code: i32) -> bool {
        self.controller
            .with_profile(|profile| {
                profile
                    .module_keys
                    .get(crate::runtime::actions::PANIC_MODULE)
                    .copied()
            })
            .is_some_and(|bound| bound == code && code > 0)
    }

    /// Toggles every module bound to the virtual key or mouse button `code`, and
    /// reports whether at least one moved.
    ///
    /// Multiple modules may share one key. Each entry is checked independently
    /// against the live capability set and dev-mode gate; `"panic"` is skipped
    /// here because its press is handled by `dispatch_panic_key`.
    fn dispatch_module_key(&mut self, code: i32, from_window: bool) -> bool {
        if code <= 0 {
            return false;
        }
        let bound: Vec<String> = self.controller.with_profile(|profile| {
            profile
                .module_keys
                .iter()
                .filter(|(module, saved)| {
                    **saved == code && module.as_str() != crate::runtime::actions::PANIC_MODULE
                })
                .map(|(module, _)| module.clone())
                .collect()
        });
        if bound.is_empty() {
            return false;
        }

        // The managed guard is checked after the match, so a key no module claims costs one
        // profile scan and no window query at all.
        if !from_window && !self.module_keybinds_allowed() {
            return false;
        }

        let dev_mode = self.controller.with_profile(|p| p.dev_mode);
        let mut flipped = false;
        let mut toggled = Vec::new();
        for module in bound {
            if !self.module_supported(&module) {
                continue;
            }
            if module_catalog::is_dev_only(&module) && !dev_mode {
                continue;
            }
            if self.flip_module(&module) {
                flipped = true;
                toggled.push(module);
            }
        }
        if toggled.len() > 1 {
            self.notify(
                "info",
                "keybinds",
                "Shared keybind",
                &format!(
                    "Toggled {} modules on one key: {}",
                    toggled.len(),
                    toggled.join(", ")
                ),
            );
        } else if let Some(module) = toggled.first() {
            let state = if self.module_enabled(module) {
                "on"
            } else {
                "off"
            };
            self.notify("info", module, module, &format!("Toggled {state}"));
        }
        flipped
    }

    /// `!InputHooks.ShouldBlockModuleKeybinds` (`InputHooks.cs:312-321`).
    ///
    /// Hook dispatch only. The game must be the confirmed foreground window,
    /// which is the same strict [`game_is_foreground`] the injection gate reads — so a key
    /// observed globally over another window cannot toggle anything, and typing a bound letter
    /// into a search box is just typing. Then, when the bridge is connected, the game must not
    /// be showing a screen: a menu, an inventory or a chest is not gameplay, and the managed
    /// host blocked there too. Without a connection the cursor is the only signal, and a
    /// backend that cannot report it reads as "not drawn" — the managed `GetCursorInfo`
    /// failure answer — rather than as a refusal that would leave every bind dead.
    fn module_keybinds_allowed(&self) -> bool {
        let Some(windows) = self
            .platform
            .as_ref()
            .and_then(|platform| platform.windows.as_deref())
        else {
            // No window surface, no confirmation: the same fail-closed answer the injection
            // gate gives a session that cannot see windows.
            return false;
        };
        // The same confirmation the acting calls use, injected-target pid included: with two
        // Minecraft windows open, a bound key pressed over the *other* one is not this session's
        // game, and toggling a module there would arm it for the wrong window.
        let store = self.controller.store();
        if !game_is_foreground(windows, store.injected_pid()) {
            return false;
        }

        if store.is_connected() {
            let snapshot = store.snapshot();
            let fallback = aoko_protocol::state::GameState::default();
            let state = snapshot
                .as_deref()
                .map_or(&fallback, |snapshot| snapshot.state.as_ref());
            return !any_game_screen_open(state);
        }

        // `WindowDetection.IsCursorVisible()` is a `false` on failure, so "cannot tell" here
        // must not block: only a backend that says the pointer *is* drawn does.
        windows.cursor_visible() != Some(true)
    }
}
