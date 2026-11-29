//! The foreground gate's third fact: the injected target pid.
//!
//! Two Minecraft windows open is a normal desktop — one in the world, one in the lobby — and the
//! title and the JVM name are identical for both. The title-and-name rule alone therefore
//! accepted whichever one the user focused, which is the *wrong* window to act on: a Chest Stealer
//! or Refill holds a container it read out of the injected client, and a shift-click sent to the
//! other window moves whatever that window's pointer is over.
//!
//! The pid the press injected into is the fact that separates them, so these tests cover both
//! halves of the claim: pinned when the session knows its target, and unchanged when it does not.

use super::*;
use crate::loops::LoopSense;
use crate::runtime::foreground::game_is_foreground;
use crate::runtime::sense::ControllerSense;
use aoko_platform::PlatformError;
use aoko_platform::WindowInfo;

/// A Minecraft window owned by `pid`.
///
/// The title and the process name are the shared fixture's, because those are the two facts the
/// gate cannot use to tell the windows apart — only the pid differs, which is the point.
fn game_window(pid: u32) -> WindowInfo {
    WindowInfo {
        pid: Some(pid),
        ..window("Minecraft 1.8.9", "javaw.exe")
    }
}

/// The gate accepts the window it was injected into and refuses the other one.
///
/// Both windows pass every older fact: `Minecraft 1.8.9` is a game title, `javaw.exe` is a JVM
/// name, and the foreground is readable. Only the pid separates them.
#[test]
fn the_injected_target_pins_the_gate_to_its_own_window() {
    assert!(
        gated_for_target(Some(game_window(100)), Some(100)).confirmed(),
        "the window the bridge was injected into is the game"
    );

    // The acting call, not just the predicate: `require_game` is what every click, key press and
    // move goes through, so the refusal has to be the classified error rather than a click the
    // backend then performs in the other window.
    let gate = gated_for_target(Some(game_window(200)), Some(100));
    assert!(
        !gate.confirmed(),
        "a second Minecraft window is not the injected one, however focused it is"
    );
    let refusal = gate
        .require_game()
        .expect_err("the other window must be refused");
    assert!(
        matches!(refusal, PlatformError::Unsupported { .. }),
        "the refusal is the loop bodies' classified `unsupported`, got {refusal:?}"
    );
}

/// The same claim one level down, for the callers that hold a store rather than a gate.
#[test]
fn the_predicate_takes_the_pid_directly() {
    let injected = FakeWindows {
        foreground: Some(game_window(100)),
        cursor: None,
    };
    assert!(game_is_foreground(&injected, Some(100)));
    assert!(
        game_is_foreground(&injected, None),
        "an uninjected session keeps the older rule"
    );
    assert!(
        game_is_foreground(&injected, Some(0)),
        "the cell's `0` is \"unknown\", i.e. the same as no target at all"
    );

    let other = FakeWindows {
        foreground: Some(game_window(200)),
        cursor: None,
    };
    assert!(!game_is_foreground(&other, Some(100)));
    assert!(game_is_foreground(&other, None));
}

/// An uninjected session keeps the rule it had: any Minecraft window is the game.
///
/// This is the bridge that was already in the game when the port started — no press resolved a
/// target, so there is no pid to pin to, and refusing both windows would lock every module out.
#[test]
fn the_uninjected_session_still_matches_any_minecraft_window() {
    for pid in [100, 200] {
        assert!(
            gated_for_target(Some(game_window(pid)), None).confirmed(),
            "no target known, so a focused Minecraft window is the game"
        );
    }
}

/// A foreground window the backend could not attribute is refused while a target is known.
///
/// `pid: None` is the one case the gate cannot answer, and the other window is a real
/// possibility: the check fails closed, the same direction as an unreadable foreground.
#[test]
fn an_unattributed_foreground_is_refused_while_a_target_is_known() {
    let anonymous = WindowInfo {
        pid: None,
        ..window("Minecraft 1.8.9", "javaw.exe")
    };
    assert!(!gated_for_target(Some(anonymous.clone()), Some(100)).confirmed());
    assert!(
        gated_for_target(Some(anonymous), None).confirmed(),
        "with no target the pid is not part of the rule, so its absence cannot refuse"
    );
}

/// Ending the session clears the pin along with the flag it belongs to.
///
/// `is_injected` clears on the two non-transient endings — a redial that finds no listener, and
/// the panic reset — and a pid that outlived it would keep the gate pinned to a game that is gone,
/// refusing every window of the next session until the user injected again.
#[test]
fn ending_the_injected_session_clears_the_pinned_window() {
    let store = crate::app::StateStore::new();
    store.set_injected(true);
    store.set_injected_pid(Some(100));
    assert_eq!(store.injected_pid(), Some(100));

    store.set_injected(false);
    assert_eq!(
        store.injected_pid(),
        None,
        "the target ends with the session that injected it"
    );
    // The other direction: a pid recorded while the session is up is kept by a later `true`.
    store.set_injected(true);
    store.set_injected_pid(Some(100));
    store.set_injected(true);
    assert_eq!(store.injected_pid(), Some(100));
}

/// The press's two facts land together: `set_injected_target` seeds the pid and the version.
#[test]
fn set_injected_target_records_the_window_and_the_version() {
    let (runtime, _clock) = Runtime::stepped();
    runtime.set_injected_target(Some(4242), Some("26.3"));

    let store = runtime.controller().store();
    assert_eq!(store.injected_pid(), Some(4242));
    assert_eq!(store.version().as_deref(), Some("26.3"));

    // `None` is the uninjected answer, and it clears a pid an earlier press recorded.
    runtime.set_injected_target(None, None);
    assert_eq!(runtime.controller().store().injected_pid(), None);
}

/// The pid reaches the sense every loop body reads.
///
/// `minecraft_active` is `WindowDetection.IsMinecraftActive()`, the answer a body takes before it
/// acts, so reading the store's pid there is what makes the body's own gate agree with the
/// backend's — rather than believing the game is focused because *a* Minecraft window is.
#[test]
fn the_sense_refuses_the_other_window_too() {
    let controller = Arc::new(AppController::default());
    let windows: Arc<dyn WindowInspector> = Arc::new(FakeWindows {
        foreground: Some(game_window(200)),
        cursor: None,
    });
    let sense = ControllerSense::new(Arc::clone(&controller), Some(windows));

    assert!(
        sense.minecraft_active(),
        "no target known: the focused Minecraft window is the game"
    );

    controller.store().set_injected_pid(Some(100));
    assert!(
        !sense.minecraft_active(),
        "the injected target is elsewhere, so this window is not the game"
    );

    controller.store().set_injected_pid(Some(200));
    assert!(
        sense.minecraft_active(),
        "the injected target is this window"
    );
}
