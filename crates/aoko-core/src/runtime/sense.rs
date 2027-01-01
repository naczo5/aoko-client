use crate::app::AppController;
use crate::app::StateSnapshot;
use crate::chest_stealer::ScreenRect;
use crate::loops::ClickerLoopConfigs;
use crate::loops::LoopSense;
use crate::runtime::foreground::game_is_foreground;
use crate::runtime::link::advertised_read;
use crate::runtime::surfaces::NO_INJECTION;
use aoko_platform::InputBackend;
use aoko_platform::InputEvent;
use aoko_platform::Key;
use aoko_platform::MouseButton;
use aoko_platform::MouseState;
use aoko_platform::PlatformError;
use aoko_platform::WindowInspector;
use aoko_protocol::capabilities::BridgeCapabilities;
use aoko_protocol::module_catalog::{self as module_catalog};
use std::sync::Arc;
use std::sync::RwLock;

/// The read side of a loop body, over the controller's store, its switches and profile, and,
/// when the capability report allows it, the platform's window surface.
///
/// This is the only implementation the shipped path builds, and it exists because the loops are
/// also handed the things a bare [`StateStore`](crate::app::StateStore) does not carry: the
/// module switch that owns each body
/// ([`LoopSense::module_enabled`] → [`AppController::is_module_enabled`]), the clicker settings
/// ([`LoopSense::loop_configs`] → [`AppController::with_profile`]), and the bridge's advertised
/// module and state-field lists ([`Runtime::advertised_handle`]).
///
/// The window half is [`crate::runtime::select_loop_surfaces`]'s decision: `windows` is `None`
/// exactly when that function refused the surface. Without it the game can never be confirmed
/// foreground, so `minecraft_active` answers `false`, and the cursor answers the conservative
/// "drawn" that parks every consumer rather than the permissive "hidden".
pub(crate) struct ControllerSense {
    controller: Arc<AppController>,
    windows: Option<Arc<dyn WindowInspector>>,
    /// The bridge's advertised lists, shared with the reader thread that fills them.
    ///
    /// `None` for a sense a test builds, which answers `false` to every support question — the
    /// same answer the shared cell gives before a handshake, and the reason `supports_module`
    /// used to answer `false` in production too: the loops therefore never ran aim assist,
    /// Pixel Party assist or the triggerbot, all three of which gate on it
    /// (`Clicker.cs:2665`, `:2727-2729`, `:2853`).
    advertised: Option<Arc<RwLock<BridgeCapabilities>>>,
    /// The activity cell of the session's click bundle, when there is one.
    ///
    /// `Clicker._activity`: `None` for a sense built outside a session (the playtime timer's,
    /// a test's), where no stream can be running.
    click_stream: Option<Arc<crate::clicker::ClickStream>>,
    /// The platform input backend, shared with the loops.
    ///
    /// The click engines need it for one question: is the button held? In the managed client the
    /// low-level mouse hook answered that by *starting* the click stream (`InputHooks.cs:565-585`),
    /// so the port's loops have to ask the backend that owns the same observation. `None` for a
    /// sense a test builds, which then models no hold at all.
    input: Option<Arc<dyn InputBackend>>,
    /// Bridge write channel used for in-process container slot clicks when the
    /// session has no global client coordinates (native Wayland).
    commands: Option<crate::runtime::commands::CommandSender>,
    slot_request_ids: std::sync::atomic::AtomicI32,
}

/// Refuse every synthetic action. An optional read-only source keeps physical
/// keybind events working when a Wayland user has no uinput permission.
pub(crate) struct NoInjection(pub(crate) Option<Box<dyn InputBackend>>);

impl InputBackend for NoInjection {
    fn mouse_state(&self) -> MouseState {
        MouseState::default()
    }

    fn key_state(&self, _key: Key) -> bool {
        false
    }

    fn click(&self, _button: MouseButton) -> Result<(), PlatformError> {
        Err(PlatformError::unsupported(NO_INJECTION))
    }

    fn move_relative(&self, _dx: i32, _dy: i32) -> Result<(), PlatformError> {
        Err(PlatformError::unsupported(NO_INJECTION))
    }

    fn key_press(&self, _key: Key) -> Result<(), PlatformError> {
        Err(PlatformError::unsupported(NO_INJECTION))
    }

    fn poll_events(&self, out: &mut Vec<InputEvent>) -> Result<(), PlatformError> {
        self.0
            .as_ref()
            .map_or(Ok(()), |source| source.poll_events(out))
    }
}

impl ControllerSense {
    pub(crate) fn new(
        controller: Arc<AppController>,
        windows: Option<Arc<dyn WindowInspector>>,
    ) -> Self {
        Self {
            controller,
            windows,
            advertised: None,
            click_stream: None,
            input: None,
            commands: None,
            slot_request_ids: std::sync::atomic::AtomicI32::new(100_000),
        }
    }

    /// Hands the sense the bridge write channel so slot controllers can dispatch
    /// container clicks directly inside the game when Wayland provides no global
    /// client coordinates.
    pub(crate) fn with_commands(
        mut self,
        commands: crate::runtime::commands::CommandSender,
    ) -> Self {
        self.commands = Some(commands);
        self
    }

    /// Hands the sense the bridge's advertised lists, as [`Runtime::connect_bridge`] fills them.
    ///
    /// The cell is the one [`Runtime::module_supported`] reads, so the loops and the UI cannot
    /// disagree about what the attached bridge implements.
    pub(crate) fn with_advertised(mut self, advertised: Arc<RwLock<BridgeCapabilities>>) -> Self {
        self.advertised = Some(advertised);
        self
    }

    /// Hands the sense the input backend, so the click engines can see their button held.
    pub(crate) fn with_input(mut self, input: Option<Arc<dyn InputBackend>>) -> Self {
        self.input = input;
        self
    }

    /// Hands the sense the session's activity cell, so `auto_left_clicking` is the live stream.
    pub(crate) fn with_click_stream(mut self, stream: Arc<crate::clicker::ClickStream>) -> Self {
        self.click_stream = Some(stream);
        self
    }

    /// `Clicker.IsUsingLeftButton` (`Clicker.cs:249`): a left click stream is running.
    ///
    /// Not the AutoClicker card's switch. Managed kept the two apart on purpose:
    /// `IsUsingLeftButton` is `Activity == Left`, the stream `StartClicking` raised on the mouse
    /// press, and it is what licenses the aim assist to aim with no button held
    /// (`Clicker.cs:2704-2709`). Reading the switch instead made this port aim while the
    /// AutoClicker was merely armed and the mouse was idle — the divergence audit row 6 records.
    ///
    /// `None` is a sense with no bundle behind it (the playtime timer's, a test's), and it means
    /// no stream, which is the refusing direction.
    pub(crate) fn left_clicking(&self) -> bool {
        self.click_stream
            .as_ref()
            .is_some_and(|stream| stream.activity() == crate::clicker::ClickActivity::Left)
    }
}

impl LoopSense for ControllerSense {
    fn aim_memory(&self) -> (u64, aoko_protocol::profile::AimMemory) {
        self.controller.aim_memory()
    }

    fn remember_aim(&self, generation: u64, memory: aoko_protocol::profile::AimMemory) {
        self.controller.remember_aim(generation, memory);
    }

    fn report_aim_samples(&self, samples: Option<u32>) {
        self.controller.store().set_aim_samples(samples);
    }

    fn snapshot(&self) -> Option<Arc<StateSnapshot>> {
        self.controller.store().snapshot()
    }

    /// Audit gap A7 + review F1: the store binds each snapshot to the
    /// connection generation it was published under inside one `ArcSwap`
    /// load, so a frame left over from a dropped connection reads as stale
    /// even when a reconnect inside the freshness window would otherwise
    /// make it look current, and a concurrent publish cannot pair a stale
    /// frame with a newer stamp.
    fn snapshot_with_generation(&self) -> Option<(Arc<StateSnapshot>, u64)> {
        self.controller.store().snapshot_with_generation()
    }

    fn connection_generation(&self) -> u64 {
        self.controller.store().connection_generation()
    }

    /// Audit gap A7: the store tracks which connection generation the current
    /// snapshot was published under, so a frame left over from a dropped
    /// connection reads as stale even when a reconnect inside the freshness
    /// window would otherwise make it look current.
    fn snapshot_matches_connection_generation(&self) -> bool {
        self.controller
            .store()
            .snapshot_matches_connection_generation()
    }

    fn is_connected(&self) -> bool {
        self.controller.store().is_connected()
    }

    fn is_injected(&self) -> bool {
        self.controller.store().is_injected()
    }

    /// `InputHooks.IsPhysicalLeftButtonDown` and its right twin, straight from the backend.
    ///
    /// Probed per tick rather than cached: the click engines sample this between clicks and
    /// while they wait for one, and a cached flag would keep a stream alive after a release.
    /// The backend's own probe already filters *injected* presses on both platforms — the
    /// Windows hook skips `LLKHF_INJECTED`/`LLMHF_INJECTED` and the Linux observer skips the
    /// client's own uinput device — which is the property that makes this safe to gate on: the
    /// engine's own clicks never read back as a held button.
    ///
    /// A backend that cannot answer is treated as "nothing held". That is fail-closed on
    /// purpose: the managed client had no way to click without its hook, and a clicker that
    /// cannot see the mouse must not spray clicks into whatever window has focus.
    ///
    /// No session and no backend is the same answer, for the same reason: the previous
    /// `Option` returned `None` here, which the click engines read as "no hold model" and
    /// clicked anyway — the one shape of this method that could not be tested for.
    fn physical_mouse(&self) -> MouseState {
        let Some(input) = self.input.as_deref() else {
            return MouseState::default();
        };
        match input.probe_mouse_state() {
            Some(state) => state,
            None => {
                static WARNED: std::sync::Once = std::sync::Once::new();
                WARNED.call_once(|| {
                    tracing::warn!(
                        "the input backend cannot sample the mouse: the click engines will not \
                         click until it can, because a click stream needs a held button"
                    );
                });
                MouseState::default()
            }
        }
    }

    /// `WindowDetection.IsMinecraftActive()`.
    ///
    /// The same strict confirmation the injection gate uses — [`game_is_foreground`], which is
    /// the foreground window with a Java launcher name *and* a game title — so the click bodies'
    /// own gate and the backend's gate cannot disagree about whether the game is in front.
    ///
    /// `false` when the session refused the window surface: a loop must not believe the game is
    /// focused because nothing can check.
    fn minecraft_active(&self) -> bool {
        // Pinned to the injected target when the session knows it, so the answer for the *other*
        // of two open Minecraft windows is `false` — the same refusal every acting call gets.
        let injected_pid = self.controller.store().injected_pid();
        self.windows
            .as_deref()
            .is_some_and(|windows| game_is_foreground(windows, injected_pid))
    }

    /// `WindowDetection.IsCursorVisible()`.
    ///
    /// Wayland uses cursor capture reported by the focused game. A stale frame
    /// or missing game connection gives no answer. The X11 inspector also
    /// returns `None` because pointer position does not establish visibility.
    ///
    /// `None` therefore maps to `true`: assume the cursor is drawn. Every consumer reads `false`
    /// as permission — `loops/triggerbot.rs` fires on `!cursor_visible`;
    /// `clicker/tick.rs` reads a GUI flag with a hidden cursor as a ghosted GUI and skips the
    /// menu block; `loops/aim.rs` and `loops/pixel_party.rs` only take their GUI branch when the
    /// cursor is visible — so `true` parks the triggerbot, blocks menus and takes the GUI path.
    /// `false` would do the opposite on all four. The managed host returns `false` for a failing
    /// `GetCursorInfo` because that is a rare Windows failure; a backend that can *never* answer
    /// must not copy the permissive value.
    ///
    /// `an_unanswered_cursor_parks_the_consumers` pins those consequences, not the mapping.
    /// [`ForegroundGated`] still refuses every acting call unless the game is the confirmed
    /// foreground window, so neither direction of this guess can aim a loop at another
    /// application.
    fn cursor_visible(&self) -> bool {
        self.windows
            .as_deref()
            .and_then(|windows| windows.cursor_visible())
            // "Cannot tell" is `true` on purpose: see the doc above.
            .unwrap_or(true)
    }

    /// `GameStateClient.SupportsModule(id)`, from the bridge's own advertised list.
    ///
    /// The three assist loops gate on this exactly as managed did, and a hardcoded `false` is
    /// why aim assist, Pixel Party assist and the triggerbot did nothing in the packaged build:
    /// their bodies parked on the very first condition, forever.
    fn supports_module(&self, module: &str) -> bool {
        self.advertised
            .as_ref()
            .is_some_and(|cell| advertised_read(cell).supports_module(module))
    }

    fn supports_state_field(&self, field: &str) -> bool {
        self.advertised
            .as_ref()
            .is_some_and(|cell| advertised_read(cell).supports_state_field(field))
    }

    /// The catalog switch behind one loop-driving module, read live.
    ///
    /// This is the gate each body checks every tick. An id the catalog does not carry, or one
    /// with no boolean behind it, answers `false` — off — because a body this sense cannot
    /// govern must not run ungoverned.
    fn module_enabled(&self, module: &str) -> bool {
        module_catalog::flag_for_id(module)
            .is_some_and(|flag| self.controller.is_module_enabled(flag))
    }

    /// `Clicker`'s clicker settings, mapped from the controller's live profile on every read.
    ///
    /// The managed loops read those properties inside their `while`, so a slider or a guard
    /// took effect on the next click; a settings set captured when the bundle started ignored
    /// every edit until a restart.
    fn loop_configs(&self) -> Option<ClickerLoopConfigs> {
        let left_clicking = self.left_clicking();
        Some(
            self.controller
                .with_profile(|profile| ClickerLoopConfigs::from_profile(profile, left_clicking)),
        )
    }

    /// `WindowDetection.GetMinecraftWindowRect()` (`WindowDetection.cs:245-254`).
    ///
    /// Only the foreground window is considered. The managed helper searched every top-level
    /// window for the game; each caller here (aim assist's viewport fallback, the triggerbot's)
    /// only runs while the game *is* the foreground window, so the focused window is the same
    /// answer for a fraction of the cost — one `WindowInspector::foreground` per tick instead of
    /// an `enumerate`.
    ///
    /// `None` when the session refused the window surface, when nothing is focused, when the
    /// focused window is not the game, or when its bounds are empty. `None` is what makes the
    /// aim loop reset instead of moving with a guessed aspect ratio.
    fn framebuffer_size(&self) -> Option<(i32, i32)> {
        let windows = self.windows.as_deref()?;
        let Ok(Some(foreground)) = windows.foreground() else {
            return None;
        };
        if !aoko_platform::is_game_window(&foreground) {
            return None;
        }
        let bounds = foreground.bounds;
        if !bounds.is_non_empty() {
            return None;
        }
        Some((bounds.width, bounds.height))
    }

    /// `WindowDetection.GetMinecraftClientRectOnScreen()` (`WindowDetection.cs:256-276`).
    ///
    /// The chest-stealer and refill bodies scale a slot's GUI-scaled coordinate into this rect
    /// before they click (`ChestStealerCoordinateMapper.cs:20-25`), so it has to be the
    /// **client** area — `WindowInspector::client_bounds` is `GetClientRect` mapped through
    /// `ClientToScreen` — and not [`Self::framebuffer_size`]'s outer rect, which includes the
    /// decorations and would move every click up by the height of the title bar.
    ///
    /// Only the focused game window is considered, for the reason [`Self::framebuffer_size`]
    /// gives: both container loops gate on the game being foreground, so the focused window is
    /// the one whose slots are on screen. `None` when the surface is refused, nothing is
    /// focused, the focused window is not the game, or the client area is empty — the bodies
    /// park on `None` rather than clicking a position they could not compute.
    fn client_rect(&self) -> Option<ScreenRect> {
        let windows = self.windows.as_deref()?;
        let Ok(Some(foreground)) = windows.foreground() else {
            return None;
        };
        if !aoko_platform::is_game_window(&foreground) {
            return None;
        }
        let Ok(bounds) = windows.client_bounds(foreground.handle) else {
            return None;
        };
        if !bounds.is_non_empty() {
            return None;
        }
        Some(ScreenRect {
            left: bounds.x,
            top: bounds.y,
            right: bounds.x.saturating_add(bounds.width),
            bottom: bounds.y.saturating_add(bounds.height),
        })
    }

    fn supports_bridge_slot_click(&self) -> bool {
        // Gate strictly on native Wayland so Windows and X11 never fall back to
        // raw bridge packets during a transient client_rect() == None.
        self.controller.capabilities().session == aoko_platform::SessionKind::Wayland
            && self.commands.is_some()
    }

    fn click_container_slot(
        &self,
        window_id: i32,
        slot: i32,
        button: i32,
        mode: i32,
        generation: u64,
    ) -> bool {
        let Some(commands) = self.commands.as_ref() else {
            return false;
        };
        if slot < 0
            || !matches!(mode, 0..=2)
            || !matches!(button, 0..=8)
            || !self.is_connected()
            || !self.minecraft_active()
            || generation != self.connection_generation()
        {
            return false;
        }
        let id = self
            .slot_request_ids
            .try_update(
                std::sync::atomic::Ordering::Relaxed,
                std::sync::atomic::Ordering::Relaxed,
                |cur| {
                    let next = cur
                        .checked_add(1)
                        .filter(|&n| n >= 100_000)
                        .unwrap_or(100_000);
                    Some(next)
                },
            )
            .unwrap_or(100_000);
        let line = format!(
            "{{\"type\":\"moduleAction\",\"action\":\"clickSlot\",\"windowId\":{window_id},\"slot\":{slot},\"button\":{button},\"mode\":{mode},\"requestId\":{id}}}\n"
        );
        commands.send(&line)
    }
}
