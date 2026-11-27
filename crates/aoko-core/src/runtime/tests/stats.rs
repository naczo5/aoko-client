use std::time::Instant;
use crate::runtime::Runtime;

    /// A click reaches the tracker through the sink the loop bodies use, the view's own text
    /// carries it, and a reset through the runtime clears it.
    ///
    /// The feed is `ClickSink::record_click`, which is what `click-left`/`click-right` call and
    /// what `Clicker.cs:3270` calls. The ingest path is asserted to *not* feed it, because no
    /// decoded message carries a click or a CPS value: a future attempt to wire one from there
    /// has to delete that assertion first.
    ///
    /// The numbers only: the Stats tab's own text model lives in the UI crate and is asserted
    /// there, so this side of the seam is the tracker the view reads.
    #[test]
    fn a_click_reaches_the_stats_tracker_and_a_reset_clears_it() {
        let runtime = Runtime::headless();

        // A decoded state frame moves the store, not the tracker.
        let now = Instant::now();
        runtime.controller().store().set_connected(true);
        runtime.controller().store().publish(
            aoko_protocol::state::GameState {
                in_world: true,
                ..aoko_protocol::state::GameState::default()
            },
            now,
        );
        assert_eq!(
            runtime.stats().total_clicks(),
            0,
            "a state frame carries no click count for a tracker to read"
        );

        let sink = runtime.click_sink();
        sink.record_click(8.5, true);
        sink.record_click(9.5, true);
        sink.record_click(11.0, false);

        assert_eq!(runtime.stats().total_clicks(), 3);
        assert_eq!(runtime.stats().left_clicks(), 2);
        assert_eq!(runtime.stats().right_clicks(), 1);

        assert!(runtime.reset_stats(), "three clicks were there to clear");
        assert_eq!(runtime.stats().total_clicks(), 0);
        assert_eq!(runtime.stats().left_clicks(), 0);
        assert_eq!(runtime.stats().right_clicks(), 0);
        assert!(
            !runtime.reset_stats(),
            "a second reset has nothing to clear"
        );
    }
