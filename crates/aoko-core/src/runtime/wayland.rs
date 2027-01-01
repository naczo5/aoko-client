//! A Wayland client cannot ask the compositor which other client has focus.
//! Use only the selected game's own live observations. Never fall back to
//! XWayland's last active window or invent a global screen position.
use crate::app::{StateSnapshot, StateStore};
use aoko_platform::{PlatformError, Rect, WindowHandle, WindowInfo, WindowInspector};
use std::sync::Arc;
use std::time::Duration;

pub(super) struct GameWindow(pub(super) Arc<StateStore>);

impl GameWindow {
    fn focused(&self) -> Option<Arc<StateSnapshot>> {
        let (snapshot, generation) = self.0.snapshot_with_generation()?;
        let state = &snapshot.state;
        (state.window_focused
            && self.0.injected_pid() == Some(state.window_pid)
            && snapshot.at.elapsed() < Duration::from_millis(125)
            && self.0.is_connected()
            && generation == self.0.connection_generation())
        .then_some(snapshot)
    }
}

impl WindowInspector for GameWindow {
    fn foreground(&self) -> Result<Option<WindowInfo>, PlatformError> {
        Ok(self.focused().map(|snapshot| {
            let state = &snapshot.state;
            WindowInfo {
                handle: WindowHandle(u64::from(state.window_pid)),
                pid: Some(state.window_pid),
                title: "Minecraft".into(),
                process_name: None,
                class_name: None,
                bounds: Rect {
                    width: state.viewport_width,
                    height: state.viewport_height,
                    ..Rect::default()
                },
            }
        }))
    }

    fn enumerate(&self) -> Result<Vec<WindowInfo>, PlatformError> {
        Ok(self.foreground()?.into_iter().collect())
    }

    fn client_bounds(&self, _: WindowHandle) -> Result<Rect, PlatformError> {
        Err(PlatformError::unsupported(
            "Wayland has no global game coordinates",
        ))
    }

    fn cursor_visible(&self) -> Option<bool> {
        self.focused()
            .map(|snapshot| !snapshot.state.cursor_captured)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use aoko_protocol::state::GameState;
    use std::time::Instant;

    #[test]
    fn wayland_supports_all_advertised_slot_controllers() {
        let capabilities =
            aoko_platform::CapabilityReport::transport_only(aoko_platform::SessionKind::Wayland);
        let runtime =
            crate::runtime::Runtime::new(Arc::new(crate::app::AppController::new(capabilities)));
        assert!(runtime.module_supported("cheststealer"));
        assert!(runtime.module_supported("Refill"));
        assert!(runtime.module_supported("autoclicker"));
    }

    #[test]
    fn only_a_fresh_focused_frame_from_this_game_and_connection_can_act() {
        let store = Arc::new(StateStore::new());
        let window = GameWindow(store.clone());
        store.set_connected(true);
        store.set_injected_pid(Some(71));
        let mut frame = GameState {
            window_pid: 71,
            window_focused: true,
            cursor_captured: true,
            viewport_width: 2560,
            viewport_height: 1440,
            ..GameState::default()
        };
        let active = || super::super::foreground::game_is_foreground(&window, Some(71));
        assert!(!active());
        store.publish(frame.clone(), Instant::now());
        assert!(active());
        assert_eq!(window.cursor_visible(), Some(false));
        assert!(window.client_bounds(WindowHandle(71)).is_err());
        store.set_injected_pid(Some(72));
        assert!(!active());
        store.set_injected_pid(Some(71));
        store.set_connected(false);
        store.set_connected(true);
        assert!(!active());
        store.publish(frame.clone(), Instant::now() - Duration::from_secs(1));
        assert!(!active());
        frame.cursor_captured = false;
        store.publish(frame.clone(), Instant::now());
        assert_eq!(window.cursor_visible(), Some(true));
        frame.window_focused = false;
        store.publish(frame, Instant::now());
        assert!(!active());
        assert_eq!(window.cursor_visible(), None);
    }
}
