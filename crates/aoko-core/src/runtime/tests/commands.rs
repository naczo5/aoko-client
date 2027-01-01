//! The bridge's correlated replies, and the capability revision the window refetches on.
//!
//! Both halves are one seam: the reader thread is the only thing that can resolve a request id
//! (`Inbound::CommandResult`), and it is also the only writer of the advertised capability table.
//! These tests drive the real `crate::runtime::ingest::pump` over a memory duplex, so the
//! correlation is the shipped one rather than a map poked by hand.

use std::sync::Arc;
use std::sync::Mutex;
use std::time::Duration;
use std::time::Instant;

use aoko_protocol::command_result::failure_message;
use aoko_protocol::commands::AccountCommand;
use aoko_protocol::transport::memory;
use aoko_protocol::transport::memory::MemoryPeer;
use aoko_protocol::transport::TransportError;

use crate::runtime::commands::CommandChannel;
use crate::runtime::commands::CommandReplyError;
use crate::runtime::commands::CommandSender;
use crate::runtime::Runtime;

/// Attaches a reader over an open memory duplex and waits until it has claimed the link.
///
/// `duplex_open` rather than `duplex`: the link stays up with an empty queue, so "connected while
/// the peer is there" is a fact rather than the timing of a read.
fn attach(runtime: &mut Runtime) -> MemoryPeer {
    let (transport, peer) = memory::duplex_open();
    runtime.attach_ingest(transport);
    let deadline = Instant::now() + Duration::from_secs(5);
    while !runtime.ingest_status().connected {
        assert!(
            Instant::now() < deadline,
            "the reader never claimed the link"
        );
        std::thread::sleep(Duration::from_millis(2));
    }
    peer
}

/// Feeds one line the reader should decode.
fn feed(peer: &MemoryPeer, line: &str) {
    peer.feed(format!("{line}\n").as_bytes());
}

/// The `commandResult` frame the bridge sends for `request_id`.
///
/// `action` is the wire action inside the request it answers — `join`, `getSession` — which is
/// what the bridge echoes and what [`aoko_protocol::command_result`] maps to a sentence.
fn reply(request_id: i32, ok: bool, action: &str, error: &str) -> String {
    format!(
        "{{\"type\":\"commandResult\",\"requestId\":{request_id},\"ok\":{ok},\
         \"action\":\"{action}\",\"error\":\"{error}\"}}"
    )
}

/// An `ok: true` reply resolves the waiter its own request registered.
///
/// This is the half that used to be missing outright: the codec decoded the id and the read loop
/// dropped it, so a caller could only learn that the line went out — `Join sent.` for a join that
/// may never have started, let alone completed.
#[test]
fn an_ok_reply_is_correlated_to_the_request_that_asked_for_it() {
    let (mut runtime, _clock) = Runtime::stepped();
    let peer = attach(&mut runtime);

    let waiter = runtime
        .request_server_command("mc.example.net", 25565)
        .expect("a live link takes the command");
    feed(&peer, &reply(waiter.request_id(), true, "join", ""));

    let result = waiter
        .wait(Duration::from_secs(5))
        .expect("the reply is correlated");
    assert!(result.ok, "the bridge accepted the join");
    assert_eq!(result.action, "join");
    assert_eq!(
        result.message(),
        "Join started. The client is connecting to the server.",
        "the panel shows the bridge's own success sentence"
    );

    peer.close();
}

/// An `ok: false` reply is the refusal it is, not a silent success.
///
/// `no_session` is the helper's answer when Minecraft's session field is null, which is a state
/// the user can act on — so the sentence has to reach the panel rather than be flattened into
/// "sent".
#[test]
fn a_refused_reply_keeps_the_bridge_failure_instead_of_reading_as_sent() {
    let (mut runtime, _clock) = Runtime::stepped();
    let peer = attach(&mut runtime);

    let waiter = runtime
        .request_server_command("mc.example.net", 25565)
        .expect("a live link takes the command");
    feed(
        &peer,
        &reply(waiter.request_id(), false, "join", "no_session"),
    );

    let result = waiter
        .wait(Duration::from_secs(5))
        .expect("the refusal is correlated");
    assert!(!result.ok, "the bridge refused the join");
    assert_eq!(result.message(), failure_message("no_session"));
    assert!(
        result.message().contains("no active session"),
        "the mapped sentence, not the wire code: {}",
        result.message()
    );

    peer.close();
}

/// A reply for one request cannot answer another, and an unknown id is not a panic.
#[test]
fn a_reply_only_resolves_the_request_that_carries_its_id() {
    let (mut runtime, _clock) = Runtime::stepped();
    let peer = attach(&mut runtime);

    let first = runtime
        .request_account_command(&AccountCommand::get_session())
        .expect("a live link takes the command");
    let second = runtime
        .request_account_command(&AccountCommand::restore_session())
        .expect("and a second one does too");
    assert_ne!(first.request_id(), second.request_id(), "one sequence");

    // The second id, first: `first` must not see it.
    feed(
        &peer,
        &reply(second.request_id(), true, "restoreSession", ""),
    );
    assert!(second.wait(Duration::from_secs(5)).is_ok());
    assert_eq!(
        first.wait(Duration::from_millis(20)),
        Err(CommandReplyError::Timeout),
        "its own reply never came"
    );

    // A reply nobody registered for is dropped, not fatal.
    feed(&peer, &reply(9_999, true, "getSession", ""));

    peer.close();
}

/// A link that drops fails every waiter at once, instead of leaving them to time out.
///
/// The difference is what the user reads: a wait that ends because the socket went away says the
/// connection dropped, where a timeout would blame the game for not answering a request it never
/// received.
#[test]
fn a_dropped_link_fails_a_waiting_command_instead_of_timing_out() {
    let (mut runtime, _clock) = Runtime::stepped();
    let peer = attach(&mut runtime);

    let waiter = runtime
        .request_server_command("mc.example.net", 25565)
        .expect("a live link takes the command");
    // The reader publishes the drop on its way out, which is the write that clears the map.
    peer.close();

    assert_eq!(
        waiter.wait(Duration::from_secs(5)),
        Err(CommandReplyError::Disconnected),
        "the link, not the clock, is what answered"
    );
    assert_eq!(
        runtime.controller().store().pending_commands().waiting(),
        0,
        "nothing is left registered for a link that is gone"
    );
}

/// A request nobody answers leaves nothing behind: the waiter unregisters when it is dropped.
#[test]
fn a_timed_out_request_leaves_no_waiter_behind() {
    let (mut runtime, _clock) = Runtime::stepped();
    let peer = attach(&mut runtime);

    let waiter = runtime
        .request_account_command(&AccountCommand::get_session())
        .expect("a live link takes the command");
    let pending = runtime.controller().store().pending_commands();
    assert_eq!(pending.waiting(), 1, "the request is registered");

    assert_eq!(
        waiter.wait(Duration::from_millis(20)),
        Err(CommandReplyError::Timeout)
    );
    drop(waiter);
    assert_eq!(pending.waiting(), 0, "and unregistered when it gives up");

    peer.close();
}

/// An advertised capability table is a revision the window can act on.
///
/// The handshake can arrive after the UI's `bootstrap` payload was built, and the support flags
/// live only in that payload: `triggerbot` and `autototem` are the two ids the modern bridge adds,
/// so without this counter the window kept the legacy answer — both cards disabled — until it was
/// reopened.
#[test]
fn an_advertised_capability_table_advances_the_revision() {
    let (mut runtime, _clock) = Runtime::stepped();
    let peer = attach(&mut runtime);
    let before = runtime.controller().store().capabilities_revision();
    assert!(
        !runtime.module_supported("triggerbot"),
        "the legacy fallback does not advertise it"
    );

    feed(
        &peer,
        "{\"type\":\"capabilities\",\"modules\":[\"TRIGGERBOT\"]}",
    );

    let deadline = Instant::now() + Duration::from_secs(5);
    while !runtime.module_supported("triggerbot") {
        assert!(
            Instant::now() < deadline,
            "the reader never adopted the advertised table"
        );
        std::thread::sleep(Duration::from_millis(2));
    }
    assert!(
        runtime.controller().store().capabilities_revision() > before,
        "the change is what the window refetches on"
    );

    peer.close();
}

/// The host's resolved version seeds the advertised table, which is a revision too.
///
/// `Runtime::set_client_version` is the pre-injection answer for a 26.x client: the window may
/// already hold a payload built against the unknown-version fallback, and `Triggerbot`/`AutoTotem`
/// are the flags that differ.
#[test]
fn a_resolved_client_version_advances_the_revision() {
    let runtime = Runtime::headless();
    let store = runtime.controller().store();
    let before = store.capabilities_revision();

    runtime.set_client_version(Some("26.1"));

    assert_eq!(store.version().as_deref(), Some("26.1"));
    assert_eq!(store.capabilities_revision(), before + 1);
    assert!(
        runtime.module_supported("autototem"),
        "the modern table carries the two ids the legacy one does not"
    );
}

/// A writer that records what it was asked to send, and answers `Err` when told to fail.
struct RecordingChannel {
    lines: Mutex<Vec<String>>,
    fail: bool,
}

impl RecordingChannel {
    fn new(fail: bool) -> Arc<Self> {
        Arc::new(Self {
            lines: Mutex::new(Vec::new()),
            fail,
        })
    }

    /// The same recorder, as the trait object the slot holds.
    fn writer(recorder: &Arc<Self>) -> Arc<dyn CommandChannel> {
        let shared: Arc<Self> = Arc::clone(recorder);
        shared
    }

    fn lines(&self) -> Vec<String> {
        self.lines
            .lock()
            .expect("the recorder is not poisoned")
            .clone()
    }
}

impl CommandChannel for RecordingChannel {
    fn send_line(&self, line: &str) -> Result<(), TransportError> {
        if self.fail {
            return Err(TransportError::Closed);
        }
        self.lines
            .lock()
            .expect("the recorder is not poisoned")
            .push(line.to_owned());
        Ok(())
    }
}

/// A reader that was replaced cannot clear the writer of the reader that replaced it.
///
/// The replaced reader is not joined: a Connect press installs a new reader, and the one it
/// replaced exits whenever its own thread notices its raised stop flag. That exit path can
/// therefore run *after* the new reader installed its writer, and an unconditional detach there
/// cleared the *new* link's write half — which reads exactly like a bridge that stopped accepting
/// actions while the telemetry it keeps publishing says the link is fine. The token makes the
/// detach local to the link that asked for it.
#[test]
fn a_replaced_readers_detach_leaves_the_newer_writer_installed() {
    let sender = CommandSender::new();
    let replaced = RecordingChannel::new(false);
    let replacement = RecordingChannel::new(false);

    let replaced_token = sender.attach(RecordingChannel::writer(&replaced));
    // The press: a second reader installs over the first, which has not noticed yet.
    let replacement_token = sender.attach(RecordingChannel::writer(&replacement));
    sender.detach(replaced_token);

    assert!(
        sender.is_live(),
        "the newer link's writer survives the replaced reader's exit"
    );
    assert!(
        sender.send("{\"type\":\"moduleAction\"}"),
        "and it is the writer an action command reaches"
    );
    assert_eq!(replacement.lines().len(), 1, "one frame, one write");
    assert!(
        replaced.lines().is_empty(),
        "the replaced reader's writer is gone and wrote nothing"
    );

    sender.detach(replacement_token);
    assert!(!sender.is_live(), "its own detach still detaches it");
}

/// A write failure detaches the writer it wrote on, and nothing a later reader installs.
///
/// Same race, one step later: the reader that owned the failed writer reconnects, its replacement
/// installs a working writer, and only then does the old reader's detach arrive. Both detaches
/// carry the dead writer's token, so neither touches the link that is working.
#[test]
fn a_write_failure_detaches_only_the_writer_it_wrote_on() {
    let sender = CommandSender::new();
    let failing = RecordingChannel::new(true);
    let working = RecordingChannel::new(false);

    let failing_token = sender.attach(RecordingChannel::writer(&failing));
    assert!(
        !sender.send("{\"type\":\"moduleAction\"}"),
        "the write failed"
    );
    assert!(!sender.is_live(), "and the dead writer is gone");

    // The reader that owned it reconnects; its own detach follows the new install.
    let working_token = sender.attach(RecordingChannel::writer(&working));
    sender.detach(failing_token);

    assert!(
        sender.is_live(),
        "the stale detach is not the new writer's to make"
    );
    assert!(sender.send("{\"type\":\"moduleAction\"}"));
    assert_eq!(
        working.lines().len(),
        1,
        "the replacement is the writer in use"
    );

    sender.detach(working_token);
    assert!(!sender.is_live());
}

/// Injecting into 1.21 (which covers 1.21.11 as well) arms the unsupported-version warning and
/// sends it once the bridge accepts the loopback link.
#[test]
fn injecting_1_21_sends_an_unsupported_version_notice_once_the_link_is_up() {
    for version in ["1.21", "1.21.11"] {
        let (mut runtime, _clock) = Runtime::stepped();
        runtime.set_client_version(Some(version));
        assert!(
            !runtime.poll_unsupported_version_notice(),
            "no link yet, nothing written"
        );

        let peer = attach(&mut runtime);
        assert!(
            runtime.poll_unsupported_version_notice(),
            "the connected link takes the warning"
        );
        assert!(
            !runtime.poll_unsupported_version_notice(),
            "one warning per injection"
        );
        // The memory transport's queued writer is drained at the top of the reader loop, so
        // wake the blocked read once for it to reach the peer.
        feed(
            &peer,
            "{\"health\":20.0,\"inWorld\":true,\"guiOpen\":false}",
        );

        let deadline = Instant::now() + Duration::from_secs(5);
        let notice = loop {
            if let Some(line) = peer
                .sent_lines()
                .into_iter()
                .find(|line| line.contains("\"type\":\"notify\""))
            {
                break line;
            }
            assert!(
                Instant::now() < deadline,
                "the warning never reached the bridge for {version}"
            );
            std::thread::sleep(Duration::from_millis(2));
        };
        assert!(notice.contains("\"level\":\"warning\""), "{notice}");
        assert!(notice.contains("\"source\":\"version\""), "{notice}");
        assert!(
            notice.contains("\"title\":\"Unsupported Minecraft version\""),
            "{notice}"
        );
        assert!(
            notice.contains("Minecraft 1.21 is not supported. You may experience bugs."),
            "{notice}"
        );
        peer.close();
    }
}

/// A supported version must not arm the unsupported-version warning.
#[test]
fn supported_versions_do_not_send_the_unsupported_version_notice() {
    let (mut runtime, _clock) = Runtime::stepped();
    runtime.set_client_version(Some("26.3"));
    let peer = attach(&mut runtime);
    assert!(!runtime.poll_unsupported_version_notice());
    peer.close();
}
