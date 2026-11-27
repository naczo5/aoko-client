use super::*;
use std::sync::Arc;
use aoko_platform::WindowInspector;
use aoko_protocol::module_catalog::EnabledFlag;
use crate::app::AppController;
use crate::loops::LoopSense;
use crate::runtime::sense::ControllerSense;

    /// The two window numbers the container bodies need, from the two different rects.
    ///
    /// `framebuffer_size` is `WindowDetection.GetMinecraftWindowRect()` — the *outer* window,
    /// used as the aim/triggerbot viewport fallback. `client_rect` is
    /// `GetMinecraftClientRectOnScreen()` — the *client* area, which the slot mapper scales
    /// into. Answering the outer rect to the mapper would offset every click by the title bar,
    /// so the test hands the fixture two different rects and asserts both answers.
    #[test]
    fn the_client_rect_is_the_focused_game_windows_client_area_not_its_outer_rect() {
        let controller = Arc::new(AppController::default());

        let mut game = window("Minecraft 1.8.9", "java");
        game.bounds = aoko_platform::Rect {
            x: 100,
            y: 100,
            width: 1280,
            height: 800,
        };
        let client = aoko_platform::Rect {
            x: 108,
            y: 130,
            width: 1264,
            height: 735,
        };

        let sense = ControllerSense::new(
            Arc::clone(&controller),
            Some(Arc::new(ClientArea {
                game: game.clone(),
                client,
            })),
        );

        assert_eq!(
            sense.framebuffer_size(),
            Some((1280, 800)),
            "the viewport fallback is the outer window rect"
        );
        let rect = sense
            .client_rect()
            .expect("a focused game has a client area");
        assert_eq!(
            (rect.left, rect.top, rect.right, rect.bottom),
            (108, 130, 108 + 1264, 130 + 735),
            "the slot mapper scales into the client area, so a click does not drift by the \
             title bar's height"
        );

        // Nothing focused, or no window surface at all: no rect, and the bodies park.
        let unfocused = ControllerSense::new(
            Arc::clone(&controller),
            Some(Arc::new(ClientArea {
                game,
                client: aoko_platform::Rect::default(),
            })),
        );
        assert!(unfocused.client_rect().is_none(), "an empty client area");
        assert!(
            ControllerSense::new(Arc::clone(&controller), None)
                .client_rect()
                .is_none(),
            "no window surface, no mapping"
        );

        // A focused IDE is not the game, so it has no client area to map into.
        let mut editor = window("fabric-mod-template - IntelliJ IDEA", "java");
        editor.bounds = client;
        let sense = ControllerSense::new(
            controller,
            Some(Arc::new(ClientArea {
                game: editor,
                client,
            })),
        );
        assert!(sense.client_rect().is_none());
    }

    /// Every body sees the same switch the UI writes, and sees it change.
    ///
    /// This is the gate that the shipped build was missing: the bundle started on any driver and
    /// every body ran, so the left clicker kept clicking after its own card went off, and
    /// switching aim assist on started a click stream. A captured value cannot pass this test.
    #[test]
    fn the_loop_switch_is_read_live_from_the_controller() {
        let controller = Arc::new(AppController::default());
        let sense = ControllerSense::new(Arc::clone(&controller), None);

        assert_eq!(
            sense.module_enabled("autoclicker"),
            false,
            "off by default"
        );

        controller.set_module_enabled(EnabledFlag::LeftClick, true);
        assert_eq!(
            sense.module_enabled("autoclicker"),
            true,
            "the same call each body makes, on the same tick"
        );

        controller.set_module_enabled(EnabledFlag::LeftClick, false);
        assert_eq!(sense.module_enabled("autoclicker"), false);

        assert_eq!(
            sense.module_enabled("nonsense"),
            false,
            "an id the catalog does not carry is off, not ungoverned"
        );
        assert_eq!(
            sense.module_enabled("panic"),
            false,
            "panic has no stored boolean, so it can gate nothing on"
        );

        // The two container modules the bundle used to have no arms for.
        assert_eq!(sense.module_enabled("cheststealer"), false);
        controller.set_module_enabled(EnabledFlag::ChestStealer, true);
        assert_eq!(sense.module_enabled("cheststealer"), true);
        assert_eq!(sense.module_enabled("refill"), false);
    }

    /// `auto_left_clicking` is the running stream, not the AutoClicker card (audit row 6).
    ///
    /// `Clicker.IsUsingLeftButton` is `Activity == Left` (`Clicker.cs:249`), and
    /// `AimAssistLoop` acts on `leftHeld || autoLeftClicking` (`:2704-2709`). Reading the
    /// module switch instead aimed while the clicker was armed and the mouse was idle, which is
    /// a behaviour the managed host never had — so this pins the switch on, the stream off, and
    /// then the stream running.
    #[test]
    fn auto_left_clicking_is_the_running_stream_not_the_auto_clicker_switch() {
        let controller = Arc::new(AppController::default());
        let stream = Arc::new(crate::clicker::ClickStream::new());
        let sense = ControllerSense::new(Arc::clone(&controller), None)
            .with_click_stream(Arc::clone(&stream));

        controller.set_module_enabled(EnabledFlag::LeftClick, true);
        assert!(
            !sense.left_clicking(),
            "an armed module with no button held runs no stream"
        );
        assert!(!sense
            .loop_configs()
            .expect("the controller holds a profile")
            .aim
            .auto_left_clicking);

        assert!(stream.claim(true), "the press starts the left stream");
        assert!(sense.left_clicking(), "the running stream is the fact");
        assert!(
            sense
                .loop_configs()
                .expect("the controller holds a profile")
                .aim
                .auto_left_clicking
        );

        stream.release(true);
        assert!(!sense.left_clicking(), "the release ends it");
    }

    /// The settings a body reads are the profile's, and they are re-read every tick.
    ///
    /// `Clicker`'s properties were read inside each managed `while`, so an edit reached the
    /// engine on the next click. A settings set captured when the bundle started is exactly the
    /// defect this pins: the second read must differ from the first after one `update_profile`.
    #[test]
    fn the_loop_settings_follow_the_live_profile() {
        let controller = Arc::new(AppController::default());
        controller.set_module_enabled(EnabledFlag::LeftClick, true);
        let sense = ControllerSense::new(Arc::clone(&controller), None);

        let first = sense
            .loop_configs()
            .expect("the controller holds a profile");
        assert_eq!(first.left.min_cps, 8.0);
        assert_eq!(first.left.max_cps, 12.0);
        assert!(!first.left.guards.click_in_chests);
        assert!(
            first.chest_stealer.menu_check,
            "the profile default has the menu checks on"
        );
        assert!(
            !first.aim.auto_left_clicking,
            "no click stream is running, so `IsUsingLeftButton` is false however the card reads"
        );

        let changed = controller.update_profile(|profile| {
            profile.click_in_chests = true;
            profile.min_cps = 14.0;
            profile.max_cps = 14.0;
            profile.aim_assist_fov = 45.0;
            profile.chest_stealer_delay_ms = 200;
            profile.refill_delay_ms = 5_000;
            true
        });
        assert!(changed);

        let second = sense.loop_configs().expect("still a live profile");
        assert!(
            second.left.guards.click_in_chests,
            "a settings edit reaches the engine without restarting the bundle"
        );
        assert_eq!(second.left.min_cps, 14.0);
        assert_eq!(second.left.max_cps, 14.0);
        assert_eq!(second.aim.params.aim_assist_fov, 45.0);
        assert_eq!(second.chest_stealer.delay_ms, 200);
        assert_eq!(
            second.refill.delay_ms, 500,
            "an out-of-range delay is clamped the way the managed setter clamped it"
        );

        // The earlier read is a value, not a view: nothing about it moved.
        assert!(!first.left.guards.click_in_chests);
        assert_eq!(first.left.min_cps, 8.0);
    }

    /// An unanswered cursor must read as "drawn", and this pins the consumers' consequences.
    ///
    /// `None` is the normal Linux answer — `LinuxWindowInspector` overrides `cursor_visible` to
    /// return it and the capability notes say so — so the fallback is the common case there, not
    /// an emergency. Every consumer treats `false` as permission, which is why it cannot be the
    /// fallback: `clicker/tick.rs` skips the menu block for a GUI it thinks is ghosted, and
    /// `loops/triggerbot.rs` fires on `!cursor_visible`. The assertions below are the real
    /// decisions those bodies make, not the mapping.
    #[test]
    fn an_unanswered_cursor_parks_the_consumers() {
        use crate::clicker::tick::{
            decide, ClickConfig, TickContext, TickDecision, MENU_BLOCK_POLL,
        };
        use aoko_protocol::state::GameState;

        let controller = Arc::new(AppController::default());
        let unanswered: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground: Some(window("Minecraft 1.8.9", "java")),
            cursor: None,
        });
        let sense = ControllerSense::new(controller, Some(unanswered));

        assert!(sense.cursor_visible(), "cannot tell means assume drawn");

        // The clicker with a chest GUI open: a drawn cursor blocks the click, and the old `false`
        // would have read the GUI as ghosted and gone through it.
        let state = GameState {
            is_connected: true,
            gui_open: true,
            screen_name: "GuiChest".to_string(),
            ..GameState::default()
        };
        let config = ClickConfig::default();

        let decision = decide(
            &state,
            &config,
            TickContext {
                minecraft_active: sense.minecraft_active(),
                cursor_visible: sense.cursor_visible(),
            },
            true,
        );
        assert_eq!(
            decision,
            TickDecision::Wait(MENU_BLOCK_POLL),
            "a menu must block the click"
        );

        let inverted = decide(
            &state,
            &config,
            TickContext {
                minecraft_active: sense.minecraft_active(),
                cursor_visible: false,
            },
            true,
        );
        assert_ne!(
            inverted,
            TickDecision::Wait(MENU_BLOCK_POLL),
            "the old fallback skipped the menu block, which is why it was wrong"
        );

        // The triggerbot's own guard is `minecraft_active() && !cursor_visible()`.
        assert!(
            !(sense.minecraft_active() && !sense.cursor_visible()),
            "the triggerbot must park on a cursor nobody can see"
        );
    }
