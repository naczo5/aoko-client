use crate::runtime::StepClock;
use std::sync::Arc;
use std::time::Duration;
use aoko_protocol::module_catalog::EnabledFlag;
use crate::app::AppController;
use crate::Clock;
use crate::Sleeper;
use crate::runtime::Runtime;

    /// The suite must not depend on the machine: a headless runtime reports that it
    /// probed nothing, and its module state still works.
    #[test]
    fn a_headless_runtime_probes_nothing_and_still_holds_state() {
        let mut runtime = Runtime::headless();

        // `AppController::default` is `transport_only(SessionKind::None)`. A probed
        // report on this machine would name X11 or Wayland instead.
        assert_eq!(
            runtime.controller().capabilities().session,
            aoko_platform::SessionKind::None
        );

        assert!(!runtime.module_enabled("autototem"));
        runtime.set_module_enabled("autototem", true);
        assert!(runtime.module_enabled("autototem"));
        assert!(runtime
            .controller()
            .is_module_enabled(EnabledFlag::AutoTotem));
        assert_eq!(runtime.enabled_count(), 1);

        runtime.set_module_enabled("AutoTotem", false);
        assert!(!runtime.module_enabled("autototem"));
        assert_eq!(runtime.enabled_count(), 0);
    }

    /// The AutoClicker row is the armed bit, not an ordinary module, and flipping it
    /// reaches the controller's `LeftClick` flag.
    #[test]
    fn the_autoclicker_switch_is_the_armed_flag() {
        let mut runtime = Runtime::headless();

        assert!(!runtime.armed());
        assert!(runtime.flip_module("autoclicker"));
        assert!(runtime.armed());
        assert!(runtime.module_enabled("autoclicker"));
        assert!(runtime
            .controller()
            .is_module_enabled(EnabledFlag::LeftClick));

        assert!(runtime.flip_module("AUTOCLICKER"));
        assert!(!runtime.armed());
        assert!(!runtime
            .controller()
            .is_module_enabled(EnabledFlag::LeftClick));
    }

    /// `panic` is an action, not a switch: it takes the reset path instead of a stored
    /// boolean, and it is the one id with no [`EnabledFlag`]. An unknown id still names
    /// nothing and reports no change.
    ///
    /// Phase 0 recorded the opposite — `flip_module("panic")` refused, so the `panic` keybind
    /// could never fire (`docs/rust/CORE_AUDIT.md` §2). This test moves with the fix.
    #[test]
    fn ids_without_a_boolean_are_ignored() {
        let mut runtime = Runtime::headless();

        // The switch path knows no boolean for panic, so nothing is stored and nothing is on.
        runtime.set_module_enabled("panic", true);
        assert!(!runtime.module_enabled("panic"));
        assert_eq!(runtime.enabled_count(), 0);

        // The action path is the one the keybind takes: it runs the reset and reports the move.
        assert!(runtime.flip_module("panic"));
        assert!(runtime.take_panic_request());

        assert!(!runtime.flip_module("no-such-module"));
        // `PANIC_ON` turns the left clicker on (`Clicker.cs:544` `LeftClickEnabled = true`),
        // so the count after a panic is that one flag and the unknown id changes nothing.
        assert_eq!(runtime.enabled_count(), 1);
    }

    /// Ids are matched case-insensitively, as `canonical_id` is, and a key that is not
    /// a catalog module is refused.
    ///
    /// The second half is a narrowing worth stating: `ModuleToggles::set_enabled`
    /// accepted non-catalog keys so the panic reset could clear the AutoClicker
    /// sub-settings, but both of the shell's write paths canonicalised their id first, so
    /// no switch ever wrote one. The controller stores catalog flags only, and this view
    /// refuses what it cannot represent rather than pretending the write landed.
    #[test]
    fn ids_are_case_insensitive_and_only_catalog_modules_are_written() {
        let mut runtime = Runtime::headless();

        runtime.set_module_enabled("ClickInChests", true);
        assert!(runtime.module_enabled("clickinchests"));

        runtime.set_module_enabled("pixelpartyautolook", true);
        assert!(!runtime.module_enabled("pixelpartyautolook"));
        assert_eq!(runtime.enabled_count(), 1);
    }

    /// The search overlay's clock: `i64` milliseconds on the injected clock.
    ///
    /// `CardPulse` counts in milliseconds and the clock hands back an `Instant`, so the accessor
    /// is the conversion. A step clock proves it is the injected clock and not the wall: the
    /// accessor moves by exactly the steps the test injects.
    #[test]
    fn now_ms_counts_the_injected_clock() {
        let controller = Arc::new(AppController::default());
        let source = Arc::new(StepClock::new());
        let clock: Arc<dyn Clock> = source.clone();
        let sleeper: Arc<dyn Sleeper> = source.clone();

        let runtime = Runtime::with_time(controller, clock, sleeper);
        let start = runtime.now_ms();
        assert_eq!(
            start, 0,
            "the epoch is the construction, so it starts at zero"
        );

        source.advance(Duration::from_millis(250));
        assert_eq!(
            runtime.now_ms(),
            250,
            "and it moves with the clock, not the wall"
        );

        source.advance(Duration::from_secs(2));
        assert_eq!(runtime.now_ms(), 2_250);
    }
