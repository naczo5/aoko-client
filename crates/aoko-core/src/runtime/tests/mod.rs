
use std::sync::Arc;
use std::sync::Mutex;
use aoko_platform::InputBackend;
use aoko_platform::InputEvent;
use aoko_platform::Key;
use aoko_platform::MouseButton;
use aoko_platform::MouseState;
use aoko_platform::PlatformError;
use aoko_platform::WindowInspector;
use aoko_protocol::capabilities::BridgeCapabilities;
use crate::app::AppController;
use crate::runtime::Runtime;
use crate::runtime::foreground::ForegroundGated;
use crate::runtime::supervision::PlatformSurfaces;

mod actions;
mod state;

mod link;

mod supervision;

mod surfaces;

mod sense;

mod gtb;

mod stats;

mod keys;

    /// A window surface that answers from fixed fields and never touches the OS.
    ///
    /// Every window-sense assertion below runs against this, so the suite cannot depend on
    /// what happens to be focused on the machine running it.
    struct FakeWindows {
        foreground: Option<aoko_platform::WindowInfo>,
        cursor: Option<bool>,
    }

    impl WindowInspector for FakeWindows {
        fn enumerate(&self) -> Result<Vec<aoko_platform::WindowInfo>, PlatformError> {
            Ok(self.foreground.iter().cloned().collect())
        }

        fn foreground(&self) -> Result<Option<aoko_platform::WindowInfo>, PlatformError> {
            Ok(self.foreground.clone())
        }

        fn client_bounds(
            &self,
            _handle: aoko_platform::WindowHandle,
        ) -> Result<aoko_platform::Rect, PlatformError> {
            Ok(aoko_platform::Rect::default())
        }

        fn cursor_visible(&self) -> Option<bool> {
            self.cursor
        }
    }

    /// One top-level window, over `WindowInfo`'s public fields.
    fn window(title: &str, process: &str) -> aoko_platform::WindowInfo {
        aoko_platform::WindowInfo {
            handle: aoko_platform::WindowHandle(0x51),
            title: title.to_string(),
            class_name: Some("LWJGL".to_string()),
            pid: Some(4242),
            process_name: Some(process.to_string()),
            bounds: aoko_platform::Rect::default(),
        }
    }

    /// A window surface whose client area is a real rectangle.
    ///
    /// `FakeWindows` answers an empty `Rect`, which is enough for every test that only asks
    /// whether the rect exists; the chest-stealer and refill bodies *map through* it, so their
    /// input needs a non-empty one. A separate fixture keeps the shared one untouched.
    struct ClientArea {
        game: aoko_platform::WindowInfo,
        client: aoko_platform::Rect,
    }

    impl WindowInspector for ClientArea {
        fn enumerate(&self) -> Result<Vec<aoko_platform::WindowInfo>, PlatformError> {
            Ok(vec![self.game.clone()])
        }

        fn foreground(&self) -> Result<Option<aoko_platform::WindowInfo>, PlatformError> {
            Ok(Some(self.game.clone()))
        }

        fn client_bounds(
            &self,
            _handle: aoko_platform::WindowHandle,
        ) -> Result<aoko_platform::Rect, PlatformError> {
            Ok(self.client)
        }

        fn cursor_visible(&self) -> Option<bool> {
            None
        }
    }

    /// A GTB action bar for a seven-letter theme with only its first letter revealed.
    ///
    /// `Airport` is the first seven-letter `A` theme in the shipped wordlist, and it is what
    /// the solved answer must contain: the mask `a______` is the game's own shape, not one the
    /// test invented, and `(1)` is the round timer the pipeline strips.
    const GTB_LINE: &str = "The theme is A______ (1)";

    /// One frame carrying that line, as the bridge would publish it.
    fn gtb_state() -> aoko_protocol::state::GameState {
        aoko_protocol::state::GameState {
            action_bar: GTB_LINE.to_string(),
            ..aoko_protocol::state::GameState::default()
        }
    }

    /// A platform backend that accepts everything, so a refusal can only come from the gate.
    struct AcceptingInput;

    impl InputBackend for AcceptingInput {
        fn probe_mouse_state(&self) -> Option<MouseState> {
            Some(MouseState::default())
        }

        fn mouse_state(&self) -> MouseState {
            MouseState::default()
        }

        fn key_state(&self, _key: Key) -> bool {
            false
        }

        fn click(&self, _button: MouseButton) -> Result<(), PlatformError> {
            Ok(())
        }

        fn move_relative(&self, _dx: i32, _dy: i32) -> Result<(), PlatformError> {
            Ok(())
        }

        fn key_press(&self, _key: Key) -> Result<(), PlatformError> {
            Ok(())
        }

        fn poll_events(&self, _out: &mut Vec<InputEvent>) -> Result<(), PlatformError> {
            Ok(())
        }

        fn button_up(&self, _button: MouseButton) -> Result<(), PlatformError> {
            Ok(())
        }

        fn key_up(&self, _key: Key) -> Result<(), PlatformError> {
            Ok(())
        }
    }

    /// The gate over `AcceptingInput`, with the foreground the caller names.
    fn gated(foreground: Option<aoko_platform::WindowInfo>) -> ForegroundGated {
        let windows: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground,
            cursor: None,
        });
        ForegroundGated {
            platform: Arc::new(AcceptingInput),
            windows,
        }
    }

    // ---- module keybinds: the hook queue, the guard, and one dispatch per press ----------

    /// An input backend whose event queue is the test's to fill.
    ///
    /// The one thing a module keybind needs from the platform: `poll_events`. Everything else is
    /// accepted and unobservable, because a keybind must not synthesise anything.
    struct ScriptedInput {
        queue: Mutex<Vec<InputEvent>>,
    }

    impl ScriptedInput {
        fn push(&self, event: InputEvent) {
            self.queue.lock().expect("queue").push(event);
        }

        /// One physical press: down then up, the way the hook reports it.
        fn press(&self, key: Key) {
            self.push(InputEvent::KeyDown(key));
            self.push(InputEvent::KeyUp(key));
        }

        /// A held key's auto-repeat: another down with no up between them.
        fn repeat(&self, key: Key) {
            self.push(InputEvent::KeyDown(key));
        }

        fn release(&self, key: Key) {
            self.push(InputEvent::KeyUp(key));
        }

        /// One physical mouse press: down then up, the way the managed mouse hook reported it.
        fn press_button(&self, button: MouseButton) {
            self.push(InputEvent::ButtonDown(button));
            self.push(InputEvent::ButtonUp(button));
        }

        /// A held button's auto-repeat: another down with no up between them.
        fn repeat_button(&self, button: MouseButton) {
            self.push(InputEvent::ButtonDown(button));
        }

        fn release_button(&self, button: MouseButton) {
            self.push(InputEvent::ButtonUp(button));
        }
    }

    impl InputBackend for ScriptedInput {
        fn mouse_state(&self) -> MouseState {
            MouseState::default()
        }

        fn key_state(&self, _key: Key) -> bool {
            false
        }

        fn click(&self, _button: MouseButton) -> Result<(), PlatformError> {
            Ok(())
        }

        fn move_relative(&self, _dx: i32, _dy: i32) -> Result<(), PlatformError> {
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

    /// A runtime over a scripted hook queue, the 1.8.9 module list, and a foreground the caller
    /// names — the four facts [`Runtime::poll_module_keys`] reads.
    fn keybind_runtime(
        foreground: Option<aoko_platform::WindowInfo>,
    ) -> (Runtime, Arc<ScriptedInput>, Arc<AppController>) {
        let controller = Arc::new(AppController::default());
        let mut runtime = Runtime::new(Arc::clone(&controller));
        // What the handshake publishes: without it `module_supported` answers `false` and the
        // managed `ToggleModule` guard would refuse every bind.
        *runtime.advertised.write().expect("cell") =
            BridgeCapabilities::for_version_fallback(Some("1.8.9"));

        let scripted = Arc::new(ScriptedInput {
            queue: Mutex::new(Vec::new()),
        });
        let input: Arc<dyn InputBackend> = scripted.clone();
        let windows: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground,
            cursor: None,
        });
        runtime.platform = Some(PlatformSurfaces {
            input,
            windows: Some(windows),
        });
        (runtime, scripted, controller)
    }

    /// Writes one module bind the way `Shell::apply_captured_key` does.
    fn bind(controller: &AppController, module: &str, vk: i32) {
        let mut profile = controller.profile();
        profile.module_keys.insert(module.to_owned(), vk);
        controller.replace_profile(profile);
    }
