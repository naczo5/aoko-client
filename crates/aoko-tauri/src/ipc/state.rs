//! The payload of the one throttled event, `aoko://state`.
//!
//! Everything here is telemetry the UI reads at 15 to 20 Hz: link state, the switches that
//! are running, the GTB answer, the click counters and the key capture. Nothing in it is
//! something the UI must acknowledge, and nothing in it is authoritative for a decision Rust
//! makes — a module switch goes back through `setModuleEnabled`, never through this event.

use serde::{Deserialize, Serialize};

/// One coalesced snapshot.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct StateEventDto {
    /// Monotonic counter, so the UI can drop a stale event that arrives out of order.
    pub seq: u64,
    /// Host clock, milliseconds since the runtime epoch.
    pub at_ms: i64,
    /// `AppController::ui_snapshot`: bridge connected.
    pub connected: bool,
    /// A bridge is attached to a game.
    pub injected: bool,
    /// The injected client version the bridge reported.
    pub version: Option<String>,
    /// How many times the advertised capability set has changed.
    ///
    /// The bridge's `capabilities` handshake can land after the window's `bootstrap` payload was
    /// built, and that payload is the only thing that knows which modules the bridge supports: a
    /// captured `bootstrap.modules` therefore holds the legacy flags — `Triggerbot` and `AutoTotem`
    /// disabled — until something unrelated refetches it. This counter is the notice that it must:
    /// the window compares it with the one its payload carries and reloads when it moved.
    pub capabilities_revision: u64,
    /// Age of the newest state frame; `None` before the first.
    pub state_age_ms: Option<u64>,
    /// A GUI screen is open in the game.
    pub gui_open: bool,
    /// That screen's name.
    pub screen_name: Option<String>,
    /// How many catalog modules are on, which is what Discord counts.
    pub modules_on: usize,
    /// The platform can synthesize clicks.
    pub can_click: bool,
    /// The platform can sample a held pointer.
    pub pointer_state_sampling: bool,
    /// The bridge transport is usable.
    pub bridge_usable: bool,
    /// Why a control is disabled, for the tooltip.
    pub notes: Vec<String>,
    /// The left clicker is armed (`Clicker.IsArmed`).
    pub armed: bool,
    /// A click stream is running right now (`Clicker.IsClicking`).
    pub clicking: bool,
    /// Accepted aim corrections in this session. Null when raw input is unavailable.
    pub aim_samples: Option<u32>,
    /// The catalog ids that are on, in catalog order.
    pub enabled: Vec<String>,
    /// The GTB helper's answer.
    pub gtb: GtbDto,
    /// The click and playtime counters.
    pub stats: StatsDto,
    /// Why the link is down, or `None` while it is up.
    pub link_failure: Option<LinkFailureDto>,
    /// The key the hook captured for the pending capture request, once.
    pub capture: Option<CaptureDto>,
    /// What the pending capture request is for, so the UI can label its prompt.
    pub capture_target: Option<String>,
}

/// The GTB helper's current answer.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GtbDto {
    /// The mask, e.g. `c_t`.
    pub hint: String,
    /// How many words matched.
    pub count: usize,
    /// The matches, joined.
    pub preview: String,
}

/// The counters the Stats tab paints.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct StatsDto {
    /// Clicks recorded in total.
    pub total_clicks: i32,
    /// Left clicks.
    pub left_clicks: i32,
    /// Right clicks.
    pub right_clicks: i32,
    /// Mean clicks per second, formatted by the protocol tracker.
    pub average_cps: String,
    /// The peak, formatted.
    pub peak_cps: String,
    /// Total playtime, formatted.
    pub playtime: String,
    /// The per-bucket histogram, oldest first.
    pub buckets: Vec<StatsBucketDto>,
}

/// One bar of the click histogram.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct StatsBucketDto {
    /// The bucket's label.
    pub label: String,
    /// Its count.
    pub count: i32,
}

/// Why the bridge link is down.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LinkFailureDto {
    /// `connectFailed`, `disconnected` or `reconnecting`.
    pub kind: String,
    /// The endpoint that was dialled, for `connectFailed`.
    pub port: Option<u16>,
    /// One sentence to show.
    pub message: String,
}

/// A captured key press, ready to store as a bind.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CaptureDto {
    /// What the capture was for: a module id, or `action:autoRod`.
    pub target: String,
    /// The virtual-key code, `0x01`..`0x06` for a mouse button.
    pub vk: i32,
    /// Whether the key means "clear this bind" (`Escape`).
    pub unbind: bool,
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample() -> StateEventDto {
        StateEventDto {
            seq: 7,
            at_ms: 1_234,
            connected: true,
            injected: false,
            version: Some("1.8.9".to_owned()),
            capabilities_revision: 3,
            state_age_ms: Some(12),
            gui_open: false,
            screen_name: None,
            modules_on: 2,
            can_click: true,
            pointer_state_sampling: true,
            bridge_usable: true,
            notes: vec!["no xdg-open".to_owned()],
            armed: true,
            clicking: false,
            aim_samples: Some(0),
            enabled: vec!["autoclicker".to_owned(), "reach".to_owned()],
            gtb: GtbDto {
                hint: "c_t".to_owned(),
                count: 3,
                preview: "cat, cot, cut".to_owned(),
            },
            stats: StatsDto {
                total_clicks: 9,
                left_clicks: 8,
                right_clicks: 1,
                average_cps: "4.2".to_owned(),
                peak_cps: "9.0".to_owned(),
                playtime: "00:01:00".to_owned(),
                buckets: vec![StatsBucketDto {
                    label: "0".to_owned(),
                    count: 9,
                }],
            },
            link_failure: None,
            capture: Some(CaptureDto {
                target: "autoclicker".to_owned(),
                vk: 0x05,
                unbind: false,
            }),
            capture_target: Some("autoclicker".to_owned()),
        }
    }

    #[test]
    fn the_state_event_round_trips_through_json() {
        let event = sample();
        let json = serde_json::to_string(&event).expect("serializes");
        let back: StateEventDto = serde_json::from_str(&json).expect("deserializes");
        assert_eq!(back, event);
    }

    #[test]
    fn the_keys_are_camel_case_so_the_ts_interface_mirrors_them() {
        let json = serde_json::to_value(sample()).expect("serializes");
        let object = json.as_object().expect("an object");
        for key in [
            "atMs",
            "stateAgeMs",
            "capabilitiesRevision",
            "guiOpen",
            "screenName",
            "modulesOn",
            "canClick",
            "pointerStateSampling",
            "bridgeUsable",
            "linkFailure",
            "captureTarget",
        ] {
            assert!(object.contains_key(key), "{key} must be on the wire");
        }
        // No snake_case leaked in.
        assert!(!object.contains_key("at_ms"));
        assert!(!object.contains_key("state_age_ms"));
    }
}
