//! The counters and the on-demand snapshot.

use tauri::State;

use crate::host::Host;
use crate::ipc::state::{StateEventDto, StatsDto};

/// Clears the click and playtime counters.
#[tauri::command]
pub fn stats_reset(host: State<'_, Host>) -> StatsDto {
    host.update(|core| Ok(core.reset_stats()))
        .unwrap_or_else(|_| unreachable_counter())
}

/// The current snapshot, for a repaint that did not wait for the next event.
#[tauri::command]
pub fn state_snapshot(host: State<'_, Host>) -> StateEventDto {
    host.update(|core| Ok(core.snapshot_now()))
        .unwrap_or_else(|_| unreachable_state())
}

/// A counter with every field zeroed.
///
/// `stats_reset` cannot fail — it has no refusal path — so this is the signature's floor rather
/// than a state the UI can reach. It is a function so the empty histogram and the formatted
/// zeros stay in one place.
fn unreachable_counter() -> StatsDto {
    StatsDto {
        total_clicks: 0,
        left_clicks: 0,
        right_clicks: 0,
        average_cps: "0.0".to_owned(),
        peak_cps: "0.0".to_owned(),
        playtime: "00:00:00".to_owned(),
        buckets: Vec::new(),
    }
}

fn unreachable_state() -> StateEventDto {
    StateEventDto {
        seq: 0,
        at_ms: 0,
        connected: false,
        injected: false,
        version: None,
        capabilities_revision: 0,
        state_age_ms: None,
        gui_open: false,
        screen_name: None,
        modules_on: 0,
        can_click: false,
        pointer_state_sampling: false,
        bridge_usable: false,
        notes: Vec::new(),
        armed: false,
        clicking: false,
        aim_samples: Some(0),
        enabled: Vec::new(),
        gtb: crate::ipc::GtbDto {
            hint: "-".to_owned(),
            count: 0,
            preview: "-".to_owned(),
        },
        stats: unreachable_counter(),
        link_failure: None,
        capture: None,
        capture_target: None,
    }
}
