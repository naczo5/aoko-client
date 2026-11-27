use super::*;
use std::sync::Arc;
use aoko_platform::CapabilityReport;
use aoko_platform::WindowInspector;
use crate::app::AppController;
use crate::loops::LoopSense;
use crate::runtime::Runtime;
use crate::runtime::sense::ControllerSense;
use crate::runtime::surfaces::Surface;
use crate::runtime::surfaces::select_loop_surfaces;

    /// A report with every OS service off names one refusal per capability, and the text says
    /// which flag refused it — that string is what the log and the report carry.
    ///
    /// Three, not two: injection is gated on the game being confirmed foreground, and that
    /// confirmation reads the foreground window, so `window_inspection` refuses injection as
    /// well as window sense.
    #[test]
    fn every_missing_capability_names_its_own_refusal() {
        let surfaces = select_loop_surfaces(&CapabilityReport::transport_only(
            aoko_platform::SessionKind::None,
        ));

        assert!(!surfaces.injection.is_platform());
        assert!(!surfaces.windows.is_platform());
        assert_eq!(
            surfaces.injection.refusals().len(),
            3,
            "{:?}",
            surfaces.injection.refusals()
        );
        assert!(surfaces
            .injection
            .refusals()
            .iter()
            .any(|reason| reason.contains("input_synthesis")));
        assert!(surfaces
            .injection
            .refusals()
            .iter()
            .any(|reason| reason.contains("pointer_state_sampling")));
        assert!(surfaces
            .injection
            .refusals()
            .iter()
            .any(|reason| reason.contains("window_inspection")));
        assert_eq!(surfaces.windows.refusals().len(), 1);
        assert!(surfaces.windows.refusals()[0].contains("window_inspection"));
    }

    /// A session that can inject and inspect gets both platform surfaces.
    #[test]
    fn a_capable_session_gets_both_platform_surfaces() {
        let mut report = CapabilityReport::transport_only(aoko_platform::SessionKind::X11);
        report.input_synthesis = true;
        report.pointer_state_sampling = true;
        report.window_inspection = true;

        let surfaces = select_loop_surfaces(&report);

        assert_eq!(surfaces.injection, Surface::Platform);
        assert_eq!(surfaces.windows, Surface::Platform);
        assert!(surfaces.injection.refusals().is_empty());
        assert!(surfaces.windows.refusals().is_empty());
    }

    /// Window sense stands alone; injection does not.
    ///
    /// The first half is the Wayland shape the platform reports: readable input devices, no
    /// pointer sampling, so injection is refused for exactly that one capability. The second is
    /// a session that can synthesise and sample but cannot inspect windows: injection is refused
    /// because the foreground gate would have nothing to read, which is the dependency the strict
    /// check adds. The third is the direction that still holds freely — windows without injection.
    #[test]
    fn window_sense_stands_alone_and_injection_depends_on_it() {
        let mut report = CapabilityReport::transport_only(aoko_platform::SessionKind::Wayland);
        report.input_synthesis = true;
        report.window_inspection = true;

        let surfaces = select_loop_surfaces(&report);

        assert!(
            !surfaces.injection.is_platform(),
            "sampling is still missing"
        );
        assert_eq!(
            surfaces.injection.refusals().len(),
            1,
            "only the sampling capability refuses injection here"
        );
        assert!(surfaces.injection.refusals()[0].contains("pointer_state_sampling"));
        assert!(surfaces.windows.is_platform(), "window inspection is on");

        let mut report = CapabilityReport::transport_only(aoko_platform::SessionKind::X11);
        report.input_synthesis = true;
        report.pointer_state_sampling = true;

        let surfaces = select_loop_surfaces(&report);

        assert!(
            !surfaces.injection.is_platform(),
            "the foreground gate needs the window surface"
        );
        assert_eq!(
            surfaces.injection.refusals().len(),
            1,
            "the missing capability is the window one"
        );
        assert!(surfaces.injection.refusals()[0].contains("window_inspection"));
        assert!(!surfaces.windows.is_platform());

        let mut report = CapabilityReport::transport_only(aoko_platform::SessionKind::X11);
        report.window_inspection = true;

        let surfaces = select_loop_surfaces(&report);

        assert!(
            surfaces.windows.is_platform(),
            "window sense needs no injection capability"
        );
        assert!(!surfaces.injection.is_platform());
        assert_eq!(
            surfaces.injection.refusals().len(),
            2,
            "synthesis and sampling are both off"
        );
    }

    /// A headless runtime would take no platform surface, so it can never reach
    /// `aoko_platform::default_services` and never touches the OS.
    ///
    /// This is the suite's guarantee rather than a preference: `AppController::default` is
    /// `transport_only(SessionKind::None)`, so every test-built runtime and the capture path
    /// refuse both surfaces before a service is built.
    #[test]
    fn a_headless_runtime_selects_no_platform_surface() {
        let runtime = Runtime::headless();
        let surfaces = select_loop_surfaces(runtime.controller().capabilities());

        assert!(!surfaces.injection.is_platform());
        assert!(!surfaces.windows.is_platform());
        assert!(!surfaces.injection.refusals().is_empty());
        assert!(!surfaces.windows.refusals().is_empty());
    }

    /// The window sense asks the platform surface, and fails closed when it has none.
    ///
    /// Nothing here clicks, moves the cursor or opens a window: the answer comes from
    /// `FakeWindows`, so the assertions hold on a headless CI runner as well as a desktop.
    #[test]
    fn window_sense_reads_the_platform_surface_and_never_the_os() {
        let controller = Arc::new(AppController::default());

        // The game is focused: a Java launcher whose title names the game.
        let game: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground: Some(window("Minecraft 1.8.9", "java")),
            cursor: Some(false),
        });
        let sense = ControllerSense::new(Arc::clone(&controller), Some(game));

        assert!(sense.minecraft_active(), "a focused game window is active");
        assert!(!sense.cursor_visible(), "the platform answered: no cursor");

        // A Java process with a window, and not the game: the title half of the strict check
        // fails, which is what keeps a focused IDE from reading as the game.
        let editor: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground: Some(window("MainActivity.java - IntelliJ IDEA", "java")),
            cursor: None,
        });
        let sense = ControllerSense::new(Arc::clone(&controller), Some(editor));

        assert!(
            !sense.minecraft_active(),
            "a focused Java IDE is not the game"
        );
        assert!(
            sense.cursor_visible(),
            "an unanswered cursor means assume drawn, not hidden"
        );

        // A session with no window surface: nothing can confirm the game, and the cursor
        // answers the conservative value.
        let sense = ControllerSense::new(Arc::clone(&controller), None);

        assert!(!sense.minecraft_active());
        assert!(
            sense.cursor_visible(),
            "no surface at all is still \"cannot tell\", so still drawn"
        );

        // And a platform that saw the pointer drawn is believed.
        let drawn: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
            foreground: None,
            cursor: Some(true),
        });
        let sense = ControllerSense::new(controller, Some(drawn));

        assert!(!sense.minecraft_active(), "no foreground window, no game");
        assert!(
            sense.cursor_visible(),
            "the platform answered: cursor drawn"
        );
    }
