use super::*;
use std::sync::Arc;
use std::sync::atomic::Ordering;
use std::thread;
use std::time::Duration;
use std::time::Instant;
use aoko_protocol::module_catalog::EnabledFlag;
use crate::app::AppController;

    /// On connect the client writes exactly one `config` frame, and it is the controller's:
    /// `fightStatus` is the module switch and `keybindAutoclicker` is the profile's key, so
    /// neither is the payload's default.
    #[test]
    fn connecting_writes_the_controllers_config_frame_once() {
        let controller = Arc::new(AppController::default());
        controller.set_module_enabled(EnabledFlag::FightStatus, true);
        controller.update_profile(|profile| {
            profile
                .module_keys
                .insert(String::from("autoclicker"), 0x70);
            true
        });

        let (peer, closed, ingest) = connect(&controller);

        let lines = wait_for_lines(&peer, 1);
        assert_eq!(lines.len(), 1, "one frame on connect: {lines:?}");

        let frame = json(&lines[0]);
        assert_eq!(frame["type"].as_str(), Some("config"));
        assert_eq!(
            frame["fightStatus"].as_bool(),
            Some(true),
            "`fightStatus` is the `FightStatus` switch; `false` would be a default payload"
        );
        assert_eq!(
            frame["keybindAutoclicker"].as_i64(),
            Some(0x70),
            "and every keybind comes from `Profile::module_keys`"
        );
        assert!(
            frame["hudLayout"].is_object(),
            "the layout field is always present in the managed frame"
        );

        closed.store(true, Ordering::SeqCst);
        ingest.join();
    }

    /// A profile change reaches the wire on the live link: no reconnect, no second reader.
    #[test]
    fn a_fight_status_change_is_written_on_the_live_link() {
        let controller = Arc::new(AppController::default());
        let (peer, closed, ingest) = connect(&controller);

        let lines = wait_for_lines(&peer, 1);
        assert_eq!(
            json(&lines[0])["fightStatus"].as_bool(),
            Some(false),
            "the default profile is off, and that is what connect sent"
        );

        // The flip is what a switch press does, and it happens off the reader's thread.
        controller.set_module_enabled(EnabledFlag::FightStatus, true);

        // One inbound frame is the tick the reader syncs on. The bridge streams these at tens
        // of hertz, so the change goes out within a frame rather than at the next connect.
        tick(&controller, &peer, 20.0);

        let lines = wait_for_lines(&peer, 2);
        assert_eq!(
            json(&lines[1])["fightStatus"].as_bool(),
            Some(true),
            "the new value, on the same link"
        );
        assert!(
            controller.store().is_connected(),
            "the link never dropped, so this is not a reconnect"
        );

        closed.store(true, Ordering::SeqCst);
        ingest.join();
    }

    /// An unchanged tick writes nothing: the compare is on the payload, so idle frames leave
    /// the wire at two lines rather than resending the same one.
    #[test]
    fn an_unchanged_tick_writes_no_third_frame() {
        let controller = Arc::new(AppController::default());
        let (peer, closed, ingest) = connect(&controller);
        wait_for_lines(&peer, 1);

        // One change a frame can see — a switch the payload carries — so there are two frames on
        // the wire.
        controller.set_module_enabled(EnabledFlag::FightStatus, true);
        tick(&controller, &peer, 20.0);
        tick(&controller, &peer, 19.0);
        wait_for_lines(&peer, 2);

        // Two more ticks. Each one syncs before its read and finds the frame it already
        // sent; by the time `tick` returns, that sync has run.
        tick(&controller, &peer, 18.0);
        tick(&controller, &peer, 17.0);

        assert_eq!(
            peer.sent_lines().len(),
            2,
            "the connect frame and the one change, and nothing on an idle tick"
        );

        closed.store(true, Ordering::SeqCst);
        ingest.join();
    }

    /// A HUD-only edit is written, which a payload-only compare cannot see.
    ///
    /// The layout is the frame's other half: `Profile::hud_layout` is in no field of
    /// `ConfigPayload`, so a sender comparing payloads sends nothing when a user moves one HUD
    /// element and the customised layout never reaches the bridge. The payload is asserted
    /// unchanged on the second frame, so the send can only be the layout's.
    #[test]
    fn a_hud_only_edit_is_written() {
        use aoko_protocol::hud::{element_id, HudLayout};
        use aoko_protocol::profile::Profile;

        let controller = Arc::new(AppController::default());
        let (peer, closed, ingest) = connect(&controller);
        wait_for_lines(&peer, 1);

        // One element moved, stored the way the profile stores it (`Profile::hud_layout`).
        let mut stored = Profile::hud_layout_map(&HudLayout::new());
        let moved = stored
            .get_mut(element_id::MODULE_LIST)
            .expect("the layout map carries every known element");
        moved.x = 0.42;
        controller.update_profile(|profile| {
            profile.hud_layout = Some(stored);
            true
        });

        tick(&controller, &peer, 20.0);
        let lines = wait_for_lines(&peer, 2);

        let frame = json(&lines[1]);
        assert_eq!(frame["type"].as_str(), Some("config"));
        assert_eq!(
            frame["fightStatus"].as_bool(),
            Some(false),
            "the payload half is what connect already sent, so the payload did not change"
        );
        assert_eq!(
            frame["hudLayout"][element_id::MODULE_LIST]["x"].as_f64(),
            Some(0.42),
            "the layout half carries the element the user moved"
        );

        closed.store(true, Ordering::SeqCst);
        ingest.join();
    }

    /// The advertised cell follows the bridge, and it is the reader that writes it.
    ///
    /// `Runtime::module_supported` is what the overlay's `supported` column reads, so once a
    /// `capabilities` frame arrives the cell has to be that frame. It names one module and
    /// leaves the other three sets empty, which this also pins: `from_payload` inherits an
    /// empty set from the fallback, so the settings, state fields and actions survive while the
    /// module list is replaced outright rather than merged into
    /// (`capabilities.rs:613-633`).
    ///
    /// The probe module is `probe-only-module` rather than a real one, and that is the whole
    /// point of this test. The legacy fallback already advertises 21 modules including
    /// `autoclicker` and `killaura` (`capabilities.rs:275-295`), so waiting on either of those
    /// returned the moment the reader published its *fallback* — the wait passed before the frame
    /// was even decoded, and the "replaced, not merged" assertion then failed against a cell the
    /// frame had never touched. A name in neither fallback is what makes the wait wait.
    #[test]
    fn a_capability_frame_replaces_the_advertised_cell() {
        let controller = Arc::new(AppController::default());
        let (peer, _closed, _ingest, advertised) = connect_with_cell(&controller);

        const PROBE: &str = "probe-only-module";
        peer.feed(b"{\"type\":\"capabilities\",\"modules\":[\"probe-only-module\"]}\n");

        wait_for_advertised(&advertised, |capabilities| {
            capabilities.supports_module(PROBE)
        });
        let capabilities = advertised.read().expect("cell").clone();
        assert!(
            capabilities.supports_module(PROBE),
            "the module the frame names is advertised"
        );
        assert!(
            !capabilities.supports_module("autoclicker"),
            "and the codec's fallback module list is replaced, not merged into"
        );
        assert!(
            capabilities.setting_count() > 0,
            "the sets the frame left empty came from the fallback"
        );
    }

    // ---- the dial window ---------------------------------------------------------------

    /// The echo guard is what keeps a repeated layout from rewriting the profile every frame.
    ///
    /// `GameStateClient.ApplyInboundHudLayout` returned early on `EqualsLayout`
    /// (`GameStateClient.cs:1629-1630`). Without the guard every state frame would write the
    /// profile, each write would invalidate the cached config frame, and one bridge echo would
    /// become one push per frame for the rest of the session.
    #[test]
    fn an_inbound_hud_layout_is_adopted_once_and_the_echo_is_ignored() {
        use aoko_protocol::hud::{element_id, HudElementLayout, HudLayout};

        let controller = AppController::default();

        // A default profile already *is* the default layout, so the first echo changes nothing.
        // The assertion is on the absence of a write, not on the value: a write would leave
        // `Some(...)` where the profile started with `None`.
        assert!(!adopt_inbound_hud_layout(&controller, &HudLayout::new()));
        assert!(
            controller.profile().hud_layout.is_none(),
            "an equal layout must not touch the profile"
        );

        // One element dragged in game: adopted, and stored through the map the editor and the
        // config frame both use.
        let mut dragged = HudLayout::new();
        dragged.set(
            element_id::MODULE_LIST,
            HudElementLayout::new(0.42, 0.11, 1.0),
        );
        assert!(adopt_inbound_hud_layout(&controller, &dragged));

        let stored = controller
            .profile()
            .hud_layout
            .expect("the drag is in the profile");
        let element = stored.get(element_id::MODULE_LIST).expect("every known id");
        assert_eq!((element.x, element.y, element.scale), (0.42, 0.11, 1.0));

        // The echo of that same layout now equals the profile, so it is ignored too: one drag,
        // one write, however many frames carry it.
        assert!(!adopt_inbound_hud_layout(&controller, &dragged));
    }

    /// A HUD drag reported by the bridge reaches the profile *and* the next `config` frame.
    ///
    /// This is the path that was dead: the codec decoded the frame's `hudLayout`, handed it out
    /// beside the state, and the reader dropped it. The profile kept the pre-drag layout, so the
    /// next push reverted the drag the user had just made in game.
    #[test]
    fn a_hud_drag_in_game_reaches_the_profile_and_the_next_config_frame() {
        use aoko_protocol::hud::element_id;

        let controller = Arc::new(AppController::default());
        let (peer, closed, ingest) = connect(&controller);
        wait_for_lines(&peer, 1);

        // A state frame carrying the layout the bridge says the user dragged to.
        peer.feed(
            format!(
                "{{\"inWorld\":true,\"hudLayout\":{{\"{}\":{{\"x\":0.42,\"y\":0.25,\"scale\":1.0}}}}}}\n",
                element_id::MODULE_LIST
            )
            .as_bytes(),
        );

        // The profile is the store the HUD editor and the save path read, so the drag has to land
        // there and not only in the decoder.
        let deadline = Instant::now() + Duration::from_secs(10);
        loop {
            let moved = controller.with_profile(|profile| {
                profile
                    .hud_layout
                    .as_ref()
                    .and_then(|layout| layout.get(element_id::MODULE_LIST).cloned())
                    .is_some_and(|element| (element.x - 0.42).abs() < 1e-12)
            });
            if moved {
                break;
            }
            assert!(
                Instant::now() < deadline,
                "the in-game drag never reached the profile"
            );
            thread::sleep(Duration::from_millis(2));
        }

        // The adopted layout is a change, so the sender puts it on the live link in the next
        // frame: the bridge and the profile end up agreeing instead of fighting.
        let lines = wait_for_lines(&peer, 2);
        assert_eq!(
            lines.len(),
            2,
            "the connect frame and the adopted layout: {lines:?}"
        );
        let frame = json(&lines[1]);
        assert_eq!(frame["type"].as_str(), Some("config"));
        assert_eq!(
            frame["hudLayout"][element_id::MODULE_LIST]["x"].as_f64(),
            Some(0.42),
            "the config frame carries the layout the user dragged to"
        );

        closed.store(true, Ordering::SeqCst);
        ingest.join();
    }

