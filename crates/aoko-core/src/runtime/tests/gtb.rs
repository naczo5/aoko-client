use super::*;
use std::time::Duration;
use std::time::Instant;
use crate::chest_stealer::FRESH_STATE_MS;
use crate::runtime::Runtime;

    /// The helper solves the line once and exposes the word, and a repeated publish of the same
    /// line does no work.
    ///
    /// The evidence is `gtb_solves`, an integer: the bridge re-sends the same action bar every
    /// frame, and this number is what "the work happens once" means without a clock.
    #[test]
    fn the_gtb_helper_solves_a_new_line_once() {
        let mut runtime = Runtime::headless();
        runtime.set_module_enabled("gtbhelper", true);

        let now = Instant::now();
        runtime.controller().store().set_connected(true);
        runtime.controller().store().publish(gtb_state(), now);

        runtime.poll_gtb(now);

        let answer = runtime.gtb_answer().expect("a mask with candidates");
        assert_eq!(answer.mask, "a______", "the revealed letter survives");
        assert!(
            answer.matches.iter().any(|word| word == "airport"),
            "the shipped wordlist was searched: {:?}",
            answer.matches
        );
        assert_eq!(
            answer.line, GTB_LINE,
            "the answer names the line it came from"
        );
        assert_eq!(runtime.gtb_solves(), 1);

        // The same line, three more frames: no solve, same answer.
        for _ in 0..3 {
            runtime.poll_gtb(now);
        }

        assert_eq!(
            runtime.gtb_solves(),
            1,
            "an unchanged line must not run the solver again"
        );
        assert_eq!(
            runtime.gtb_answer().map(|answer| answer.mask),
            Some("a______".to_string())
        );

        // A different line is new work, so the counter is not simply stuck.
        runtime.controller().store().publish(
            aoko_protocol::state::GameState {
                action_bar: "The theme is A_____ (2)".to_string(),
                ..aoko_protocol::state::GameState::default()
            },
            now,
        );
        runtime.poll_gtb(now);

        assert_eq!(runtime.gtb_solves(), 2, "a new line is a new solve");
    }

    /// The four guards: a disabled module, a dead link, a stale frame and an open menu all
    /// report nothing and do no work.
    #[test]
    fn the_gtb_helper_does_no_work_when_the_round_is_not_live() {
        let mut runtime = Runtime::headless();
        let now = Instant::now();

        // Module off, line present: `Clicker.cs:2630` returns before the solver.
        runtime.controller().store().set_connected(true);
        runtime.controller().store().publish(gtb_state(), now);
        runtime.poll_gtb(now);

        assert!(
            runtime.gtb_answer().is_none(),
            "a disabled helper holds nothing"
        );
        assert_eq!(runtime.gtb_solves(), 0);

        // Module on, link down: the stored line is from a round nobody is playing.
        runtime.set_module_enabled("gtbhelper", true);
        runtime.controller().store().set_connected(false);
        runtime.poll_gtb(now);

        assert!(runtime.gtb_answer().is_none());
        assert_eq!(
            runtime.gtb_solves(),
            0,
            "an unconnected store solves nothing"
        );

        // Module on, link up, frame older than the fresh window: enabling the helper must not
        // retroactively solve the line that was already sitting there.
        runtime.controller().store().set_connected(true);
        let stale = now + Duration::from_millis(FRESH_STATE_MS + 1);
        runtime.poll_gtb(stale);

        assert!(
            runtime.gtb_answer().is_none(),
            "a stale line is the previous round"
        );
        assert_eq!(runtime.gtb_solves(), 0);

        // Module on, link up, fresh frame, menu open: the action bar is not the round.
        runtime.controller().store().publish(
            aoko_protocol::state::GameState {
                gui_open: true,
                ..gtb_state()
            },
            stale,
        );
        runtime.poll_gtb(stale);

        assert!(
            runtime.gtb_answer().is_none(),
            "a menu is not gameplay for any other consumer either"
        );
        assert_eq!(runtime.gtb_solves(), 0);
    }

    // ---- stats tracker --------------------------------------------------------------
