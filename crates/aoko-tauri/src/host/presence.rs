//! The Discord Rich Presence publisher: the host's half of `DiscordRichPresenceService`.
//!
//! `aoko_core::discord` is the state half — the details and state lines, the publish policy and
//! the `SET_ACTIVITY` frame — and `aoko_platform` owns the pipe (Windows) or unix socket (Linux)
//! that frame travels over. This is the loop that joins them, and it is the piece the port was
//! missing: the Utility switch patched `discordRpcEnabled` into the profile and every frame that
//! carried it, and nothing ever published presence, so the switch moved a boolean Discord never
//! saw.
//!
//! The topology is the managed one: one thread for the life of the window, started with the host
//! and stopped with it (`RunAsync`, `DiscordRichPresenceService.cs:132-215`), a 5 s tick with a
//! 250 ms slice so a stop is honoured quickly (`WaitForRefreshAsync`, `:233-250`), a 45 s
//! heartbeat, and the 5 s signature cooldown in [`PublishPolicy`].
//!
//! Two rules make this safe to run beside the tick:
//!
//! * **Nothing here holds the host mutex except to read.** The presence sample is one short lock
//!   per tick; every socket call — connect, handshake, write, the waits — happens with the lock
//!   released, so a Discord that is not running costs the app nothing.
//! * **The switch is the profile's, read every tick.** `discordRpcEnabled` is off by default on
//!   the first run and the panic reset clears it
//!   (`aoko_core::clicker::toggles::panic_profile_reset`), so the publisher disconnects on its
//!   own the moment the flag goes off rather than needing a wake-up call.
//!
//! After the handshake the loop only writes: the managed `TrySetActivityAsync` only wrote too,
//! and the one frame Discord sends back (`READY`) is consumed by `connect`. Replies to
//! `SET_ACTIVITY` are small and rare enough that the managed client spent years leaving them
//! unread; a `read_frame` here would need a read timeout the transport trait does not have, and a
//! blocking read on this thread would be worse than an unread reply.

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};
use std::time::{Duration, Instant};

use aoko_core::discord::{
    activity_payload, PresenceSnapshot, PublishPolicy, RefreshReason, DEFAULT_APPLICATION_ID,
    REFRESH_SLICE_MS,
};
use aoko_platform::op;

use crate::host::core::Core;

/// The catalog id of the GTB Helper switch: `Clicker.GtbHelperEnabled` is a presence input.
const GTB_HELPER_MODULE: &str = "gtbhelper";

/// Starts the publisher on its own thread.
///
/// A thread that will not start is logged and not fatal: presence is decoration, and an app that
/// refused to open because Discord could not be published to would be worse than one whose status
/// line stays empty.
pub fn spawn(core: Arc<Mutex<Core>>, stop: Arc<AtomicBool>) {
    let spawned = std::thread::Builder::new()
        .name("aoko-discord-rpc".to_owned())
        .spawn(move || run(&core, &stop));
    if let Err(error) = spawned {
        tracing::warn!(%error, "the Discord presence publisher could not be started");
    }
}

/// The publisher's loop, until `stop` is raised.
fn run(core: &Mutex<Core>, stop: &AtomicBool) {
    let mut transport = aoko_platform::discord_transport();
    let mut policy = PublishPolicy::new();
    let mut connected = false;
    // The nonce counter: unique per publish, which is all `SET_ACTIVITY`'s nonce is for.
    let mut publishes = 0u64;

    while !stop.load(Ordering::Acquire) {
        let presence = lock(core).discord_presence();
        let Some(snapshot) = presence else {
            // Switched off (or panicked out of): drop the connection so Discord stops showing a
            // session that is not running, and forget the last publish so switching it back on
            // re-publishes immediately instead of waiting out the heartbeat.
            if connected {
                transport = aoko_platform::discord_transport();
                connected = false;
                tracing::debug!("Discord presence switched off");
            }
            policy.forget();
            wait(stop, RefreshReason::Disabled);
            continue;
        };

        if !connected {
            match transport.connect(DEFAULT_APPLICATION_ID) {
                Ok(()) => {
                    connected = true;
                    policy.forget();
                    tracing::info!("Discord presence connected");
                }
                Err(error) => {
                    // The ordinary case: Discord is not running, or no pipe answered the
                    // handshake. Debug, because the app is fine without it and this repeats
                    // every ten seconds.
                    tracing::debug!(%error, "no Discord IPC to publish presence to");
                    wait(stop, RefreshReason::Unavailable);
                    continue;
                }
            }
        }

        if policy.should_publish(&snapshot.signature, Instant::now()) {
            publishes += 1;
            let payload =
                activity_payload(&snapshot, std::process::id(), &format!("{publishes:032x}"));
            match transport.write_frame(op::FRAME, payload.as_bytes()) {
                Ok(()) => policy.note_published(&snapshot.signature, Instant::now()),
                Err(error) => {
                    // Discord went away between two ticks. Start over with a fresh transport:
                    // the stream underneath is gone, and `connect` on it would refuse.
                    tracing::warn!(%error, "the Discord activity frame could not be written");
                    transport = aoko_platform::discord_transport();
                    connected = false;
                    policy.forget();
                    wait(stop, RefreshReason::Disconnected);
                    continue;
                }
            }
        }

        wait(stop, RefreshReason::Active);
    }
}

/// Waits `reason`'s managed interval in [`REFRESH_SLICE_MS`] slices, so a stop is not delayed.
///
/// `WaitForRefreshAsync` (`:233-250`) does exactly this: the wait is cut into quarter-second
/// sleeps so a closing window never waits out five seconds.
fn wait(stop: &AtomicBool, reason: RefreshReason) {
    let total = reason.wait_ms();
    let mut waited = 0;
    while waited < total && !stop.load(Ordering::Acquire) {
        let slice = REFRESH_SLICE_MS.min(total - waited);
        std::thread::sleep(Duration::from_millis(slice));
        waited += slice;
    }
}

/// Locks the host core, recovering a poisoned lock instead of panicking a second time.
fn lock(core: &Mutex<Core>) -> MutexGuard<'_, Core> {
    core.lock().unwrap_or_else(PoisonError::into_inner)
}

impl Core {
    /// The presence Discord should be showing, or `None` while the profile has RPC off.
    ///
    /// The three inputs the presence lines take are the live ones, the way the managed
    /// `BuildPresence(clicker, gameStateClient)` read them off the running objects: the click
    /// stream's activity, the merged arm flag, and the GTB helper's switch.
    pub(super) fn discord_presence(&self) -> Option<PresenceSnapshot> {
        if !self.profile().discord_rpc_enabled {
            return None;
        }
        let controller = self.runtime().controller();
        Some(controller.presence(
            controller.is_clicking(),
            self.runtime().armed(),
            self.runtime().module_enabled(GTB_HELPER_MODULE),
        ))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The publisher's input is the profile's switch and the live runtime state.
    ///
    /// Two ways the switch goes off matter: the Utility control writes it, and the panic reset
    /// clears it (`aoko_core::clicker::toggles::panic_profile_reset`). Both have to stop the
    /// publisher, or Discord keeps advertising a session that ended.
    #[test]
    fn the_presence_follows_the_profile_switch_and_the_panic_reset() {
        let mut core = Core::headless();
        let snapshot = core.discord_presence().expect("RPC is on by default");
        assert!(
            snapshot.details.starts_with("aoko client • "),
            "{}",
            snapshot.details
        );
        assert!(
            snapshot.state.contains("Waiting for Minecraft client"),
            "{}",
            snapshot.state
        );

        core.update_profile(&serde_json::json!({ "discordRpcEnabled": false }))
            .expect("the switch is a profile key");
        assert!(core.discord_presence().is_none(), "the switch is off");

        core.update_profile(&serde_json::json!({ "discordRpcEnabled": true }))
            .expect("back on");
        assert!(core.discord_presence().is_some(), "the switch is on again");

        // The panic is the other writer of the same field.
        let _ = core.panic();
        assert!(
            !core.profile().discord_rpc_enabled,
            "the panic clears `DiscordRpcEnabled`"
        );
        assert!(core.discord_presence().is_none());
    }

    /// The presence reads the live switch set for the GTB helper, not the profile's copy.
    ///
    /// Same rule as the action binds: a card toggle moves the switch and leaves the profile's
    /// boolean stale until a save, so the action-bar line in the presence would never appear.
    #[test]
    fn the_gtb_helper_gate_is_the_live_switch() {
        use aoko_protocol::state::GameState;

        let mut core = Core::headless();
        // A live link and a world with no health reading, an action bar: the one input the GTB
        // switch gates, on the only branch of `build_presence` that reads the game state.
        core.runtime().controller().store().set_connected(true);
        core.runtime().controller().store().publish(
            GameState {
                in_world: true,
                action_bar: String::from("Party: 3 players"),
                ..GameState::default()
            },
            Instant::now(),
        );

        let off = core.discord_presence().expect("RPC is on").state;
        assert!(
            !off.contains("Party"),
            "the action bar reached the presence with the switch off: {off}"
        );

        core.runtime_mut()
            .set_module_enabled(GTB_HELPER_MODULE, true);
        let on = core.discord_presence().expect("RPC is on").state;
        assert!(
            on.contains("In game • Party: 3 players"),
            "the live switch did not open the gate: {on}"
        );
    }
}
