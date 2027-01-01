use super::dial::client;
use super::dial::dial_at;
use super::dial::dial_with_retries;
use super::dial::is_read_timeout;
use super::dial::log_transport_diagnostics;
use super::dial::sleep_unless_stopped;
use super::dial::ByteCount;
use super::dial::Counted;
use super::dial::LinkGuard;
use super::dial::DIAL_ATTEMPTS;
use super::dial::DIAL_RETRY;
use super::dial::RECONNECT_DELAY;
use super::Ingest;
use crate::app::AppController;
use crate::app::ConfigFrame;
use crate::runtime::commands::CommandSender;
use crate::runtime::ingest::channels::QueueChannel;
use crate::runtime::ingest::channels::SocketChannel;
use crate::runtime::ingest::LinkFailure;
use crate::runtime::ingest::LinkReport;
use crate::runtime::link::advertised_read;
use crate::runtime::link::advertised_write;
use aoko_protocol::capabilities::BridgeCapabilities;
use aoko_protocol::codec::Inbound;
use aoko_protocol::codec::Pump;
use aoko_protocol::codec::TransportClient;
use aoko_protocol::hud::HudLayout;
use aoko_protocol::profile::Profile;
use aoko_protocol::transport::Transport;
use aoko_protocol::transport::TransportError;
use std::sync::atomic::AtomicBool;
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::sync::RwLock;
use std::time::Instant;

impl Ingest {
    /// Whether this reader still has a dial worker that will answer for the attempt.
    ///
    /// `false` in the two cases where nobody is going to publish a reason: the thread the OS
    /// refused to start, which `Ingest::start` returns without, and a worker that has already
    /// returned — its first round exhausted, or it was replaced. Those are the only cases where
    /// the runtime's own [`crate::runtime::CONNECT_DEADLINE_MS`] has anything to say; while this
    /// answers `true` the reader is inside its retry window and owns the answer.
    ///
    /// The accessor lives in this file rather than beside the struct because it is *this* file
    /// that answers it: the worker is finished exactly when [`serve`]'s loop has stopped, and a
    /// reader that is between dial attempts, inside one, or reading a live link has not.
    #[must_use]
    pub(crate) fn dial_is_live(&self) -> bool {
        self.worker
            .as_ref()
            .is_some_and(|worker| !worker.is_finished())
    }
}

/// Dials the loopback bridge and reads it, and re-dials for as long as this reader is the live one.
///
/// The first round is the press's attach: `DIAL_ATTEMPTS` dials [`DIAL_RETRY`] apart, because the
/// bridge's listener only binds after `LoadLibrary` returns. A first round that never finds a
/// bridge publishes [`LinkFailure::ConnectFailed`] and ends the reader, which is the answer the
/// press is owed.
///
/// Every round after a link has been up is one dial [`RECONNECT_DELAY`] apart, which is
/// `ScheduleAutoReconnectAsync` (`GameStateClient.cs:626-660`): the game restarts, its bridge
/// rebinds, and the reader that was attached to the link it lost is what attaches again. Without
/// it a restart ended the session until the user pressed Inject a second time, and every panel
/// went on showing the session that was gone. The drop is published first by `pump`'s exit
/// ([`LinkFailure::Disconnected`]) and the redial replaces it straight away
/// ([`LinkFailure::Reconnecting`]), which is the managed order: `"Disconnected from agent."` was
/// painted by the read loop and `"Reconnecting to agent..."` by the loop that followed it.
///
/// Nothing here publishes `connected`: that is `pump`'s first line, so the store reads disconnected
/// for the whole time a round is dialling, and a reader that a new press replaced leaves without
/// touching the store, the report or the capability cell.
pub(super) fn serve(
    address: std::net::SocketAddr,
    controller: &AppController,
    advertised: &RwLock<BridgeCapabilities>,
    report: &LinkReport,
    stop: &AtomicBool,
    link: &LinkGuard,
    commands: &CommandSender,
) {
    let mut attempts = DIAL_ATTEMPTS;
    let mut ever_linked = false;

    loop {
        if stop.load(Ordering::SeqCst) {
            tracing::debug!("bridge reader stopped: its handle was dropped");
            return;
        }

        let dial = move || dial_at(address);
        match dial_with_retries(dial, stop, attempts, DIAL_RETRY) {
            Some((transport, socket)) => {
                // A dial that answers after the handle was dropped owns a link nobody reads. Both
                // halves drop here, which closes the connection instead of leaving a reader
                // attached to a bridge the reader that replaced this one also dialled.
                if stop.load(Ordering::SeqCst) {
                    tracing::debug!(
                        "bridge dial answered after the reader was replaced; the link is closed \
                         unread"
                    );
                    return;
                }
                // Armed before the first read, so a drop between here and the loop finds a socket
                // to shut down rather than an empty guard.
                link.arm(socket);
                // A reason from an earlier attempt must not outlive the link that makes it false:
                // `Runtime::link_failure` reads this cell first, so a stale `ConnectFailed` paints
                // over a session that is already connected.
                report.clear();
                tracing::info!("bridge connected on the loopback port");
                ever_linked = true;
                // The immediate writer: a `moduleAction` frame from the runtime's own thread
                // lands on the wire the moment the key is pressed, rather than waiting for this
                // reader's next read timeout. A transport that cannot be cloned keeps the
                // queue channel `attach` installed instead.
                //
                // The token is what the detach below needs: a press can replace this reader
                // without joining it, so the exit that follows may run *after* the reader that
                // replaced it installed its writer, and a bare detach would clear that one.
                let seated = match transport.try_clone_writer() {
                    Ok(writer) => Some(commands.attach(Arc::new(SocketChannel::new(writer)))),
                    Err(error) => {
                        tracing::warn!(%error, "bridge link cannot clone its writer; action \
                         frames fall back to the drained queue, which this path does not install");
                        None
                    }
                };
                let version = controller.store().version();
                let (reader, counts) = client(transport, version.as_deref());
                let (_, queued) = QueueChannel::pair();
                pump(
                    reader, counts, controller, advertised, report, stop, &queued,
                );
                if let Some(token) = seated {
                    commands.detach(token);
                }
                // The pump owns the transport, so its return is the end of this connection:
                // releasing the duplicate keeps one handle per link rather than one per reader.
                link.cut();
                tracing::info!("bridge link closed");
                // The link is gone and the next thing this reader does is dial it again, so the
                // panel's reason becomes the wait rather than the drop `pump` just published. A
                // reader whose handle was dropped publishes nothing here: it was replaced, and the
                // reader that replaced it owns the report cell - the check `pump`'s own exit makes.
                if !stop.load(Ordering::SeqCst) {
                    report.publish(LinkFailure::Reconnecting);
                }
            }
            None => {
                // A raised stop is this reader being replaced, not a failed dial. Publishing here
                // would overwrite the answer of the reader that replaced it.
                if stop.load(Ordering::SeqCst) {
                    tracing::debug!("bridge dial abandoned: the reader was replaced");
                    return;
                }
                if ever_linked {
                    // The link was up and the bridge is not answering yet, which is a game that is
                    // still starting. The report already says the reader is re-dialling, so a round
                    // that found nothing leaves it standing instead of repainting every second.
                    //
                    // The session, unlike the report, ends here: a live link that dropped and a
                    // round that found no listener is a game that went away, not a socket that
                    // hiccuped (`session_ended`). A redial that answers marks it injected again on
                    // its first line, so a restarted game is re-attached rather than left refused.
                    session_ended(controller);
                    tracing::debug!("bridge re-dial found no listener; keeping the last report");
                } else {
                    // Not fatal: the window is usable without a bridge. The reason is published as
                    // well as logged, because the loader panel is what a user can act on and
                    // `connected` alone cannot say why it is false.
                    tracing::warn!(
                        "no bridge on the loopback port after {DIAL_ATTEMPTS} dial attempts"
                    );
                    report.publish(LinkFailure::ConnectFailed {
                        port: aoko_protocol::BRIDGE_PORT,
                    });
                    // The reader is giving up, so nothing is going to answer for the session: an
                    // injection this press replaced may have left the flag set, and a flag with no
                    // reader behind it is the latch this rule exists to break.
                    session_ended(controller);
                    return;
                }
            }
        }

        // One attempt per round from here on, the managed reconnect's shape, and a pause that a
        // raised stop cuts short rather than a nap nothing can interrupt.
        attempts = 1;
        sleep_unless_stopped(stop, RECONNECT_DELAY);
    }
}

/// Ends the injected session: no bridge is left to answer for it.
///
/// The transition [`pump`] deliberately does *not* make. A read drop is transient — the reader
/// keeps its loop and the game is usually still there — so `is_injected` stays `true` and the right
/// clicker's guard keeps refusing (`crate::app::StateStore::set_injected`). These are the two cases
/// [`serve`] knows are not transient: a live link ended and the dial round after it found nothing
/// listening, which is the game process exiting or its bridge unloading, and a reader that spent its
/// whole retry window without a link at all. Nothing sets the flag again until a redial answers,
/// which is what makes a restart re-attach instead of leaving the session refused for ever.
pub(super) fn session_ended(controller: &AppController) {
    controller.store().set_injected(false);
}

/// The read loop: publish every state frame until the peer closes or the read fails, and
/// keep the link's `config` frame in step with the controller.
///
/// Connected is set on entry and cleared on every exit path, so a closed link, a read
/// error and a panicking frame handler all leave the store saying "disconnected" rather
/// than "connected, last seen a while ago".
///
/// The exit also publishes [`LinkFailure::Disconnected`], and it does so **before** the store flips:
/// a reader that was connected and is now going away is a drop, not a dial that never answered, and
/// the panel's next frame has to see the reason before it sees `connected == false`. Reversed, a
/// frame landing between the two writes would read an unanswered-looking attempt.
///
/// `advertised` is the cell [`crate::runtime::Runtime::module_supported`] reads. This thread
/// is its only writer, because it is the thread that receives the capability frame.
///
/// `stop` is the owning [`Ingest`]'s stop flag. It is read before the first frame, before every
/// read and after the loop: a reader whose handle was dropped leaves instead of decoding into a
/// store nobody watches any more, and a quiet link gives it the chance because the read timeout
/// (`READ_TICK`) returns the thread. Leaving that way writes nothing - not the reason, not
/// `connected`, not the capability cell - because the reader that replaced it owns all three.
/// Only a reader that stopped on its own publishes the disconnect.
///
/// A read that times out with the bridge silent is not a failure: the loop keeps the link, syncs
/// the config frame and reads again, so a frame on the wire is at most one tick after the change
/// that produced it and no diagnostics are recorded for a tick that carried nothing.
///
/// `counts` is the byte counter of `client`'s own transport. `TransportClient::pump` does not report
/// how many bytes the frame it decoded held, so the reader takes that number from the layer the
/// bytes passed through and feeds `ManagedTransportDiagnostics::record_inbound` - the counter that
/// previously recorded nothing and left `AOKO_PERF_DIAGNOSTICS` silent.
pub(super) fn pump<T: Transport>(
    mut client: TransportClient<Counted<T>>,
    counts: ByteCount,
    controller: &AppController,
    advertised: &RwLock<BridgeCapabilities>,
    report: &LinkReport,
    stop: &AtomicBool,
    queued: &crossbeam_channel::Receiver<String>,
) {
    // A reader replaced while it was dialling reaches this point with its flag already raised, and
    // it owns no link: claiming `connected` here would say a link is up that this thread is about
    // to leave, over the answer of the reader that replaced it.
    if stop.load(Ordering::SeqCst) {
        tracing::debug!("bridge reader stopped before its first read");
        return;
    }

    let store = controller.store();
    store.set_connected(true);
    // Bound to this connection for every frame it publishes. A reader that was
    // replaced can still wake with a frame after the next connection bumped the
    // live generation; stamping the value captured here makes that frame stale
    // instead of letting `publish_shared` stamp it with the new connection's
    // generation at publish time.
    let connection_generation = store.connection_generation();
    // A link that came up is the answer the managed injection waited for, so it is also what
    // marks the session injected (`GameStateClient.cs:294`, `:326`, `:402`). It is *not* cleared
    // on the way out, because that exit is the transient half: managed left it set across a
    // dropped socket and only `Disconnect`/`DisconnectAsync` cleared it (`:700`, `:727`), and the
    // right clicker's "only when holding block" guard refuses while `injected && !connected` —
    // clearing it here would hand that guard back to its fail-open path on every hiccup. The two
    // cases that do end the session clear it elsewhere: a redial that finds no listener
    // ([`session_ended`]) and the panic reset (`crate::runtime::Runtime::panic`). See
    // [`crate::app::StateStore::set_injected`]. Without this write nothing ever set it, so the
    // guard read `injected == false` on every session and failed open.
    store.set_injected(true);

    // The clock the diagnostics window is measured against: `MonitorTransportDiagnostics` was
    // constructed with `Stopwatch.GetTimestamp()`, and this is the Rust equivalent for a window
    // that only ever needs elapsed time.
    let diagnostics_epoch = Instant::now();

    // What the link has been told. It lives on this thread, which is the only writer: see the
    // module docs. The frame carries the HUD layout as well as the payload, because a layout
    // the controller hands back is the one the user moved.
    let mut sent: Option<ConfigFrame> = None;

    // The codec's own table, published once on entry: a window that opens before the handshake
    // asks the same question the decoder would answer, rather than reading an empty list. The
    // revision moves with every write to this cell, because the flags a `bootstrap` payload
    // carries are only as current as the moment it was built.
    //
    // Not negotiated: the codec built this from the version the link was opened with, so
    // `Runtime::set_client_version` may still replace it — the bridge's own `capabilities` frame
    // is what closes that window, and the arm below is what marks it.
    let capabilities = client.decoder().capabilities().clone();
    *advertised_write(advertised) = capabilities;
    store.set_capabilities_negotiated(false);
    // Mask the seed before the first config frame and before publishing the revision.
    // When the version is still unknown the seed is the legacy fallback guess, not
    // an answer: masking against it would permanently drop saved modern-only
    // switches before the version resolves or the bridge negotiates its capabilities.
    if store.version().is_some() {
        let seeded = advertised_read(advertised).clone();
        controller.mask_unsupported_modules(|id| seeded.supports_module(id));
    }
    store.bump_capabilities_revision();

    loop {
        // Commands the runtime queued on a transport that cannot be cloned. Drained before the
        // read so a press is not held behind this reader's read timeout.
        while let Ok(line) = queued.try_recv() {
            if let Err(error) = client.send_line(&line) {
                tracing::warn!(%error, "queued bridge command failed to send");
                break;
            }
        }

        if stop.load(Ordering::SeqCst) {
            // An abandoned reader owns nothing on the way out. Its handle was dropped because
            // another reader replaced it, so that reader owns the store and the report cell now:
            // publishing `Disconnected` or clearing `connected` here would mark a link that is up
            // as down. Returning early is the whole rule.
            tracing::debug!("bridge reader stopped: its handle was dropped");
            return;
        }

        // Before every read, so a config write can never land inside one. A profile edit made
        // on the UI thread is picked up here on the next iteration; while nothing changes
        // this is one guard on the controller's cached frame and a compare, not an encode.
        if let Err(error) = sync_config(&mut client, controller, &mut sent) {
            tracing::warn!("bridge config write failed: {error}");
            break;
        }

        // One read, timed and counted. The managed loop timed the same span
        // (`Stopwatch.GetTimestamp() - parseStarted`, `GameStateClient.cs:595-600`) and recorded it
        // for every line it consumed, including one it discarded: the `inbound=` and `parse=`
        // columns are the read loop's own cost, not the decoded subset of it.
        let started = Instant::now();
        let outcome = client.pump();
        let elapsed = i64::try_from(started.elapsed().as_millis()).unwrap_or(i64::MAX);
        let read = counts.take();

        // A reader replaced while its read was in flight owns nothing any more:
        // publishing or applying a frame here would overwrite the replacement's
        // state and capability answers.
        if stop.load(Ordering::SeqCst) {
            tracing::debug!("bridge reader stopped while its link was open; nothing published");
            return;
        }

        match outcome {
            Ok(Pump::Frame(Inbound::State { state, hud_layout })) => {
                // An in-game HUD drag arrives as the frame's own `hudLayout` echo, which the
                // managed read loop applied before it published the state
                // (`ApplyInboundHudLayout`, `GameStateClient.cs:573-589`, `:1624-1648`). The codec
                // hands the layout out beside the state precisely so this is one `Option`, and
                // dropping it - as this arm used to - made the HUD editor's work vanish on the
                // next config push, because the profile still held the pre-drag layout.
                if stop.load(Ordering::SeqCst) {
                    tracing::debug!("bridge reader stopped before publishing a state frame");
                    return;
                }
                if let Some(layout) = hud_layout {
                    adopt_inbound_hud_layout(controller, &layout);
                }
                // `publish_shared_with_generation`, not `publish`: the frame already arrives as
                // an `Arc` (`codec.rs:51-54`), and handing it over unchanged is the zero-copy path
                // `d8e23a4` added. `publish(*state, ..)` would be a move out of the `Arc`.
                if stop.load(Ordering::SeqCst) {
                    tracing::debug!("bridge reader stopped before publishing a state frame");
                    return;
                }
                store.publish_shared_with_generation(state, Instant::now(), connection_generation);
                // The `stateNotify=` column: one per published state, which is what the managed
                // `RecordStateNotification` counted.
                client.diagnostics().record_state_notification();
            }
            // The answer to one of the runtime's own commands. Correlated by `requestId` through
            // the store's waiter map, which is the only way a refusal (`in_world`, `no_session`,
            // `helper_not_ready`) reaches the caller: without it a command could only report that
            // the line went out, and the Servers tab said `Join sent.` for a refused join.
            Ok(Pump::Frame(Inbound::CommandResult { request_id, result })) => {
                let answered = store.pending_commands().resolve(request_id, result);
                if !answered {
                    tracing::debug!(
                        request_id,
                        "a command result arrived with no waiter; the caller is gone"
                    );
                }
            }
            // Command results are correlated above, and a capability frame is not dropped either:
            // the codec has already applied it to its own table, so the shared cell is one clone
            // away from being current, and the overlay's `supported` column reads it through
            // `Runtime::module_supported`. The revision moves with it so a window that built its
            // `bootstrap` before the handshake refetches instead of keeping the legacy flags.
            Ok(Pump::Frame(Inbound::Capabilities(_))) => {
                let capabilities = client.decoder().capabilities().clone();
                *advertised_write(advertised) = capabilities;
                // The bridge's own answer, which is now the authority on what this link supports:
                // it is sent once per connection, so a version seed written over it would not be
                // undone by anything short of a re-dial. `Runtime::set_client_version` reads this.
                store.set_capabilities_negotiated(true);
                // The negotiated table is authoritative; mask before the revision becomes
                // visible to the tick's loop reconcile.
                let negotiated = advertised_read(advertised).clone();
                controller.mask_unsupported_modules(|id| negotiated.supports_module(id));
                store.bump_capabilities_revision();
            }
            Ok(Pump::Frame(Inbound::HostRightClick)) => {
                if cfg!(target_os = "linux") {
                    store.queue_host_right_click();
                }
            }
            Ok(Pump::Frame(_)) => {}
            Ok(Pump::TooLong) => {
                tracing::warn!("bridge line exceeded the 1 MiB inbound cap; discarded");
            }
            Ok(Pump::Closed) => break,
            // Not a frame and not a failure: `READ_TICK` expired with the bridge quiet. The link
            // is still up, so the loop goes back to the stop flag and the config compare - which is
            // also what puts a profile change on the wire while the game is silent. Nothing is
            // recorded: no frame arrived, and a tick would skew the inbound columns.
            Err(error) if is_read_timeout(&error) => continue,
            Err(error) => {
                tracing::warn!("bridge read failed: {error}");
                break;
            }
        }

        // Recorded for every line the loop consumed, discarded ones included, which is what the
        // managed `finally` did - then the window is flushed if its five seconds are up.
        client
            .diagnostics()
            .record_inbound(i64::try_from(read).unwrap_or(i64::MAX), elapsed);
        log_transport_diagnostics(&client, diagnostics_epoch);
    }

    // A reader that was replaced while its link was open leaves the way it does inside the loop:
    // it owns nothing, and the reader that replaced it owns the store, the report and the
    // capability cell. This is the exit a cut socket takes, and publishing `Disconnected` here
    // would paint over the link the replacement is dialling.
    if stop.load(Ordering::SeqCst) {
        tracing::debug!("bridge reader stopped with its link open; nothing published");
        return;
    }

    // The reason first, then the flag: see this function's doc for why the order is a
    // correctness requirement rather than style.
    report.publish(LinkFailure::Disconnected);
    store.set_connected(false);

    // The capability half, which the managed read loop also reset on its way out:
    // `finally { Capabilities = BridgeCapabilities.ForVersionFallback(InjectedVersion); }`
    // (`GameStateClient.cs:609`). Without it a dead link keeps advertising the modules the bridge
    // that is gone claimed to support, which is worse than having no answer: every surface that
    // gates a control on `module_supported` keeps the control enabled for a bridge that cannot
    // answer. The fallback is the same table `Runtime::new` seeds the cell with, so "no link" reads
    // exactly like "not connected yet".
    // The *resolved* version, not `None`: a link that drops on a 26.x client must fall back to
    // the table that client's bridge would advertise, because `triggerbot` and `autototem`
    // exist only in the modern one and a reset to the legacy surface grayed both out for the
    // rest of the session (`Runtime::set_client_version`).
    //
    // Do not mask on disconnect: the drop is transient, and the next connection's seed or
    // negotiated table is the authority. Masking here would discard user intent on a hiccup.
    let version = store.version();
    *advertised_write(advertised) = BridgeCapabilities::for_version_fallback(version.as_deref());
    store.set_capabilities_negotiated(false);
    store.bump_capabilities_revision();
}

/// Stores an inbound `hudLayout` into the active profile, unless it is the echo of what is there.
///
/// `GameStateClient.ApplyInboundHudLayout` (`GameStateClient.cs:1624-1648`), in the three steps
/// that function takes and in the same order:
///
/// 1. **Compare.** `inbound.EqualsLayout(Clicker.Instance.HudLayout)` returned early, and
///    [`HudLayout::equals_layout`] is that comparison (per-axis float epsilon). The bridge repeats
///    the layout on frames it sends, so the equal case is the common one and has to cost a compare:
///    a profile write would invalidate the cached config frame and push the same bytes straight back
///    at the bridge.
/// 2. **Write.** `Clicker.Instance.HudLayout = inbound` is `Profile::hud_layout`, and
///    `Profile::hud_layout_map` is the same conversion the HUD editor and the config frame use, so
///    the drag survives a save and the next `config` frame carries the layout the user sees.
/// 3. **Persist.** The managed host called `ProfileManager.SaveProfile` here because it owned the
///    profile store. This reader does not: the shell is the only writer of the profile directory
///    (`Shell::save_profile`), so the change lands in the controller and the shell's next save puts
///    it on disk. That save is the half that only works if it takes `hud_layout` from the
///    controller - see this module's note on `profile_for_save`.
///
/// No echo suppression is needed on this side: the sender compares the frame it last wrote with the
/// controller's current frame, so a layout the bridge itself just pushed differs from `sent` once,
/// goes out once, and then compares equal. Managed suppressed its push because it re-sent on a 2 s
/// heartbeat rather than on change (`GameStateClient.cs:1632-1647`).
///
/// Returns whether the profile changed.
pub(super) fn adopt_inbound_hud_layout(controller: &AppController, inbound: &HudLayout) -> bool {
    // `with_profile` holds the profile read lock for exactly this conversion; `update_profile`
    // takes the frame cache first and then the profile, so the compare must not be made while that
    // guard is alive or the two locks would be taken in the opposite order to every writer.
    let unchanged = controller
        .with_profile(|profile| profile.to_hud_layout())
        .equals_layout(inbound);
    if unchanged {
        return false;
    }

    let changed = controller.update_profile(|profile| {
        profile.hud_layout = Some(Profile::hud_layout_map(inbound));
        true
    });
    tracing::debug!(
        changed = changed,
        "in-game HUD layout adopted from the bridge"
    );
    changed
}

/// Writes the `config` frame when the controller's frame differs from the one on the wire.
///
/// The frame is the controller's (`AppController::config_frame`), both halves of it: the
/// payload is the profile's `fightStatus` and every `keybind*`, and the layout is
/// `Profile::hud_layout` parsed into a `HudLayout`. Nothing here assembles either half, which
/// also closes the gap this function used to have — it encoded a customised HUD against
/// `HudLayout::default()` because nothing converted the profile's blob.
///
/// The compare is on the `ConfigFrame` value rather than the encoded line: `PartialEq` spans
/// both halves, so a HUD-only edit is a change and an idle tick costs one guard on the
/// controller's cached frame plus a compare, where encoding costs a ~4 KB `String`. The clone
/// happens only on the send path, so the compare path stays allocation-free.
///
/// The guard is dropped before `send_line`, deliberately. It is a read lock on the controller's
/// frame cache, and holding it across a stalled socket write would block every profile write on
/// the UI thread behind it: a UI freeze caused by a config send. The ordering is a correctness
/// requirement, not style.
pub(super) fn sync_config<T: Transport>(
    client: &mut TransportClient<T>,
    controller: &AppController,
    sent: &mut Option<ConfigFrame>,
) -> Result<(), TransportError> {
    let frame = controller.config_frame();
    if sent.as_ref().is_some_and(|sent| sent == &*frame) {
        return Ok(());
    }

    let encoded_at = Instant::now();
    let keep = (*frame).clone();
    drop(frame);
    let mut wire = keep.clone();
    wire.payload.perf_diagnostics = client.diagnostics().perf_diagnostics_flag();
    let line = wire.to_line();
    // The encode is timed on its own so a slow frame shows up separately from a slow socket: the
    // `configSerialize=` and `configSerializeCpu=` columns against `configSend=`.
    let encode_ticks = i64::try_from(encoded_at.elapsed().as_millis()).unwrap_or(i64::MAX);
    client
        .diagnostics()
        .record_config_serialization(i64::try_from(line.len()).unwrap_or(i64::MAX), encode_ticks);
    client.send_line(&line)?;
    client
        .diagnostics()
        .record_config_send(i64::try_from(line.len()).unwrap_or(i64::MAX));
    tracing::debug!(bytes = line.len(), "bridge config frame sent");
    *sent = Some(keep);
    Ok(())
}
