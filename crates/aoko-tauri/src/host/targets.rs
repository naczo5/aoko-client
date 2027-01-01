//! Process discovery, injection and the mapping-reload nonce.
//!
//! The three calls the Loader screen makes. Discovery and injection are the platform's: this
//! module chooses the implementation for the OS and converts the report, nothing more — plus the
//! bridge-port guard, which is the one decision the managed host made between discovery and
//! injection (`GameStateClient.InjectAsync`, `Aoko/Core/GameStateClient.cs:276-306`).
//!
//! Discovery and injection are free functions rather than `Core` methods because none of their
//! work touches the core: a scan walks every process and its PEB, the port guard shells out to
//! `netstat`, and an injection waits on a load that can take seconds. Holding the host's mutex
//! across that is what stalled the tick thread — and with it every hotkey and the panic key —
//! and froze the window behind the next synchronous command. `crate::commands::targets` runs
//! both on the blocking pool with the lock untouched, and takes it afterwards for the two calls
//! that do need a `Core`, [`Core::dial_injected_bridge`] alone.

#[cfg(windows)]
use aoko_platform::TcpPortProbe;
use aoko_platform::{bridge_library_path, host_executable_dir, inject_bridge};
use aoko_platform::{sort_targets, DiscoveryTarget, ProcessInspector};
use serde::{Deserialize, Serialize};

use crate::host::core::Core;
use crate::ipc::errors::CommandError;

/// One process the picker can offer.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TargetDto {
    /// Process id to inject into.
    pub pid: u32,
    /// Main window title, empty when the process owns none.
    pub title: String,
    /// Executable name.
    pub process_name: String,
    /// `vanilla`, `lunar`, `forge`, `badlion` or `unknown`.
    pub client: String,
    /// The version the detector read, when it read one.
    pub version: Option<String>,
    /// Confidence in the detection, `0` to `100`.
    pub confidence: u8,
    /// Why it was detected, for the second line of the row.
    pub reason: String,
    /// The managed two-line label (`InjectionTarget.DisplayLabel`).
    pub label: String,
    /// Whether the row is a likely Minecraft, which is what enables the Join button.
    pub likely: bool,
}

/// What an injection did.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InjectionDto {
    /// The process it was loaded into.
    pub pid: u32,
    /// The library that was loaded.
    pub library: String,
    /// Where it landed, when the platform knows.
    pub remote_base: Option<u64>,
    /// The one-line report (`InjectionReport`'s own `Display`).
    pub report: String,
}

/// The processes the picker can offer, best first.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when this session cannot enumerate processes; a session
/// without `CAP_SYS_PTRACE` or a protected target reports it rather than an empty list.
pub fn list_targets() -> Result<Vec<TargetDto>, CommandError> {
    let inspector = inspector();
    let mut targets = inspector.discover_targets().map_err(|error| {
        CommandError::unavailable(format!("could not list game processes: {error}"))
    })?;
    sort_targets(&mut targets);
    Ok(targets.iter().map(target_dto).collect())
}

/// Injects the bridge into `pid`, or answers for a bridge that is already listening.
///
/// The version comes from the target the UI picked, because
/// `resolve_bridge_library` chooses `bridge.dll` against `bridge_261.dll` from it — the
/// same choice the managed host made from `InjectionTarget.DetectedVersion`.
///
/// Before anything is loaded, the bridge port is asked who owns it, which is
/// `GameStateClient.InjectAsync`'s guard (`Aoko/Core/GameStateClient.cs:276-306`) over
/// `TcpPortHelper.TryGetListeningProcessId`: a port the *selected* pid already holds means its
/// bridge is loaded, so the press dials instead of loading a second copy; a port another pid
/// holds means injecting would leave two bridges fighting for one listener, so the press is
/// refused with the managed sentence.
///
/// Free-standing rather than a `Core` method because locating the bridge
/// library, probing port ownership, and loading into the target JVM can block
/// for seconds, and the host's mutex must not be held across them. The one
/// thing the press still owes the session is [`Core::dial_injected_bridge`],
/// which the caller runs once this returns.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] when injection cannot work in this build or session, the
/// library is not beside the executable, or another process holds the bridge port.
pub fn inject_target(pid: u32, version: Option<&str>) -> Result<InjectionDto, CommandError> {
    let exe_dir = host_executable_dir().map_err(|error| {
        CommandError::unavailable(format!("cannot locate the bridge library: {error}"))
    })?;

    // `TcpPortProbe::probe` answers `Ok(None)` when `netstat` is missing, and the managed
    // helper swallowed every other failure too: the guard is a shortcut that avoids a wrong
    // injection, never a gate that blocks a right one.
    #[cfg(windows)]
    let listener = TcpPortProbe::new()
        .probe(aoko_protocol::BRIDGE_PORT)
        .unwrap_or_else(|error| {
            tracing::debug!(
                %error,
                "the bridge port probe failed; injecting without the port-owner guard"
            );
            None
        });
    #[cfg(target_os = "linux")]
    let listener = aoko_platform::LinuxBridgeInjector::tcp_listener_pid(aoko_protocol::BRIDGE_PORT);

    match port_ownership(listener, pid) {
        // Refused with the core untouched: nothing was loaded, so nothing about the session
        // changed — not even the version a later press would seed. The guard sits above
        // `InjectedVersion` in the managed order too (`GameStateClient.cs:294`).
        PortOwnership::Other(owner) => {
            let message = port_conflict_message(aoko_protocol::BRIDGE_PORT, owner);
            tracing::warn!(%message, "refusing an injection the bridge port rules out");
            Err(CommandError::unavailable(message))
        }
        // The target's own bridge is listening, so the library is already in it. A second
        // `LoadLibrary` would only bump the reference count and start a second listener (see
        // `open_target`'s duplicate check), and the press wants a link, not a load.
        PortOwnership::AlreadyLoaded => {
            tracing::info!(
                pid,
                "the bridge is already listening; reconnecting instead of injecting"
            );
            Ok(InjectionDto {
                pid,
                library: bridge_library_path(version, &exe_dir).display().to_string(),
                remote_base: None,
                report: format!(
                    "the bridge for pid {pid} is already listening on port {}; reconnected \
                     without injecting",
                    aoko_protocol::BRIDGE_PORT
                ),
            })
        }
        PortOwnership::Free => {
            let injector = injector();
            let report =
                inject_bridge(injector.as_ref(), pid, version, &exe_dir).map_err(|error| {
                    CommandError::unavailable(format!("injection into pid {pid} failed: {error}"))
                })?;
            Ok(InjectionDto {
                pid: report.pid,
                library: report.library.clone(),
                remote_base: report.remote_base.map(|base| base as u64),
                report: report.to_string(),
            })
        }
    }
}

impl Core {
    /// Seeds the target the press carried — its version and its pid — and dials the bridge it
    /// reached.
    ///
    /// The whole of an injection that needs the core, which is why the rest of it is not a
    /// method: `set_client_version` seeds two shared cells and `reconnect_bridge` hands the dial
    /// to a reader thread and returns, while the port guard and the load wait on the OS for up to
    /// seconds. Both run with the host's mutex held, so neither may grow a wait.
    ///
    /// `GameStateClient.InjectAsync`'s two tail lines: `Capabilities =
    /// BridgeCapabilities.ForVersionFallback(resolvedVersion)` before anything is loaded
    /// (`GameStateClient.cs:275`) and `InjectedVersion = resolvedVersion` once it is (`:294`).
    /// **This port had neither**, so every gate between launch and the bridge's own
    /// `capabilities` frame read the codec's hardcoded `1.8.9` table, and `bootstrap` — refetched
    /// on a user action, not on that frame — cached the grayed-out answer for the session. On a
    /// 26.x client that table is missing exactly `triggerbot` and `autototem`, the two ids the
    /// modern bridge adds (`aoko_protocol::capabilities::{MODERN_MODULES, LEGACY_MODULES}`).
    ///
    /// Both arms of [`inject_target`] call this, and the seed precedes the dial either way: the
    /// already-listening branch reconnects to a bridge that is *already* in the game and never
    /// reaches the injector, so a seed that sat under the load left a 26.x window reconnected to
    /// still advertising the legacy surface.
    ///
    /// A link that is *already* up and has negotiated its own table keeps it, which is the press
    /// that re-selected the process it is connected to: `reconnect_bridge` does not re-dial a live
    /// link, so the bridge never re-sends the handshake the seed would have overwritten. The
    /// condition lives in `Runtime::set_client_version` (`aoko_core`).
    ///
    /// The dial is `Runtime::reconnect_bridge` rather than `connect_bridge`: the reader started
    /// at launch may still be inside its retry window, and the guarded call would leave the bridge
    /// that has just bound waiting on it. It belongs to the press rather than to the next tick
    /// because the bridge binds its socket as it loads: without it a successful injection leaves
    /// the panel saying "not connected" until something else happens.
    ///
    /// `pid` is the process the user picked, and it is what tells two Minecraft windows apart:
    /// the title and the JVM name are identical for both, so the foreground gate accepted whichever
    /// one was focused and a Chest Stealer holding a container read from *this* client could
    /// shift-click the other window's inventory. `Runtime::set_injected_target` records it beside
    /// the version, and `StateStore::set_injected` clears it when the session ends.
    pub fn dial_injected_bridge(&mut self, pid: u32, version: Option<&str>) {
        self.runtime().set_injected_target(Some(pid), version);
        self.runtime_mut().reconnect_bridge();
    }

    /// Bumps `reloadMappingsNonce`, which is how the bridge is told to re-read its mappings.
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when the attached bridge does not advertise the nonce.
    /// The gate is truthful: `reloadmappingsnonce` is the modern bridge's alone
    /// (`bridge_capabilities.h:21`).
    pub fn reload_mappings(&mut self) -> Result<i32, CommandError> {
        if !self.runtime().setting_supported("reloadMappingsNonce") {
            return Err(CommandError::unavailable(
                "the attached bridge does not support mapping reloads; update the bridge",
            ));
        }
        Ok(self.runtime().controller().request_mapping_reload())
    }
}

fn target_dto(target: &DiscoveryTarget) -> TargetDto {
    TargetDto {
        pid: target.pid,
        title: target.title.clone(),
        process_name: target.process_name.clone(),
        client: target.client_type.label().to_owned(),
        version: target.detected_version.clone(),
        confidence: target.confidence,
        reason: target.detection_reason.clone(),
        label: target.display_label(),
        likely: target.is_likely_minecraft(),
    }
}

/// What the bridge port says about a press that is about to inject.
///
/// The three answers `GameStateClient.InjectAsync` acted on, in the order it acted on them.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum PortOwnership {
    /// Nothing is listening: the press has to load the library.
    Free,
    /// The target pid owns the port, so its bridge is already loaded and wants a dial.
    AlreadyLoaded,
    /// Another pid owns the port. Injecting would leave two bridges on one listener.
    Other(u32),
}

/// `TcpPortHelper.TryGetListeningProcessId`'s decision, as three cases.
///
/// The probe's answer and the pid the user picked, nothing else: the managed host compared the
/// two and took one of three branches, and keeping the comparison free of the spawn is what lets
/// it be tested without a `netstat` on the machine.
fn port_ownership(listener: Option<u32>, pid: u32) -> PortOwnership {
    match listener {
        None => PortOwnership::Free,
        Some(owner) if owner == pid => PortOwnership::AlreadyLoaded,
        Some(owner) => PortOwnership::Other(owner),
    }
}

/// The refusal `GameStateClient.InjectAsync` printed when another process holds the port.
///
/// The managed sentence minus the `ERROR:` prefix it carried in `StatusMessage`
/// (`GameStateClient.cs:304`), with the port and the owning pid filled in. It names the remedy
/// because the cause is another Minecraft window, which the user closes — not a fault in this
/// press.
fn port_conflict_message(port: u16, owner: u32) -> String {
    format!(
        "Bridge port {port} is already in use by PID {owner}. Close the other Java/Minecraft \
         window first."
    )
}

/// The session's process inspector.
#[cfg(windows)]
fn inspector() -> Box<dyn ProcessInspector> {
    Box::new(aoko_platform::WindowsProcessInspector::new())
}

#[cfg(target_os = "linux")]
fn inspector() -> Box<dyn ProcessInspector> {
    Box::new(aoko_platform::LinuxProcessInspector::new())
}

/// The session's native injector.
#[cfg(windows)]
fn injector() -> Box<dyn aoko_platform::NativeBridgeInjector> {
    Box::new(aoko_platform::WindowsBridgeInjector::new())
}

#[cfg(target_os = "linux")]
fn injector() -> Box<dyn aoko_platform::NativeBridgeInjector> {
    Box::new(aoko_platform::LinuxBridgeInjector::new())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_target_row_carries_the_managed_label_and_the_join_gate() {
        let target = DiscoveryTarget {
            pid: 4242,
            window: None,
            title: "Minecraft 1.8.9".to_owned(),
            process_name: "java".to_owned(),
            client_type: aoko_platform::ClientType::MinecraftJava,
            detected_version: Some("1.8.9".to_owned()),
            detection_reason: "lunar launch".to_owned(),
            confidence: 80,
        };
        let row = target_dto(&target);
        assert!(row.likely, "80 is over the 60 threshold");
        assert_eq!(row.pid, 4242);
        assert!(row.label.contains("Minecraft 1.8.9"));
        assert!(row.label.contains("1.8.9"));
        assert_eq!(row.version.as_deref(), Some("1.8.9"));
    }

    #[test]
    fn reloading_mappings_refuses_when_the_bridge_does_not_advertise_it() {
        let mut core = Core::headless();
        let error = core.reload_mappings().expect_err("nothing advertised");
        assert_eq!(error.code, CommandError::UNAVAILABLE);
        assert!(error.message.contains("reload"));
    }

    /// `GameStateClient.InjectAsync`'s three branches, without a `netstat` on the machine.
    #[test]
    fn the_port_guard_separates_the_three_cases() {
        assert_eq!(
            port_ownership(None, 77),
            PortOwnership::Free,
            "nothing listening means the press loads the library"
        );
        assert_eq!(
            port_ownership(Some(77), 77),
            PortOwnership::AlreadyLoaded,
            "the selected pid's own bridge is already up"
        );
        assert_eq!(
            port_ownership(Some(88), 77),
            PortOwnership::Other(88),
            "another window owns the port, so the press is refused"
        );
    }

    /// The refusal is the managed sentence, port and owner included, because a user acts on it.
    #[test]
    fn another_process_on_the_bridge_port_is_refused_with_the_managed_sentence() {
        assert_eq!(
            port_conflict_message(25590, 4242),
            "Bridge port 25590 is already in use by PID 4242. Close the other Java/Minecraft \
             window first."
        );
        assert!(
            port_conflict_message(aoko_protocol::BRIDGE_PORT, 1).contains("25590"),
            "the guard names the port the bridge actually listens on"
        );
    }

    /// The one `version` a press carries picks both the library and the capability table, so the
    /// two predicates have to agree.
    ///
    /// `inject_target` resolves the library through `bridge_library_path` and then seeds the
    /// runtime through `set_client_version`, both from its own `version` argument. Reading them
    /// apart is what grayed `triggerbot` and `autototem` out on 26.3, because `bridge_261.dll` is
    /// the bridge that advertises them — so any spelling that selects it has to select the modern
    /// table too, and any spelling that selects `bridge.dll` the legacy one. The padded entries are
    /// here because both predicates trim; that agreement is the point, not an accident.
    #[test]
    fn the_version_that_selects_the_bridge_also_selects_its_capability_table() {
        for version in [
            "26.3", "26.2", "26.1", "1.21", "1.21.4", " 26.3 ", "1.8.9", "", "  ",
        ] {
            let library = bridge_library_path(Some(version), std::path::Path::new("/opt/aoko"));
            let modern = library
                .file_name()
                .and_then(|name| name.to_str())
                .is_some_and(|name| name.starts_with("bridge_261."));

            let core = Core::headless();
            core.runtime().set_client_version(Some(version));
            assert_eq!(
                core.runtime().module_supported("triggerbot"),
                modern,
                "{version:?} selects {}, so its capability table has to match",
                library.display()
            );
        }
    }
}
