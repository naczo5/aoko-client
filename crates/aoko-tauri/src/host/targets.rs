//! Process discovery, injection and the mapping-reload nonce.
//!
//! The three calls the Loader screen makes. Discovery and injection are the platform's: this
//! module chooses the implementation for the OS and converts the report, nothing more.

use aoko_platform::{
    host_executable_dir, inject_bridge, sort_targets, DiscoveryTarget, ProcessInspector,
};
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

impl Core {
    /// The processes the picker can offer, best first.
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when this session cannot enumerate processes; a session
    /// without `CAP_SYS_PTRACE` or a protected target reports it rather than an empty list.
    pub fn list_targets(&self) -> Result<Vec<TargetDto>, CommandError> {
        let inspector = inspector();
        let mut targets = inspector.discover_targets().map_err(|error| {
            CommandError::unavailable(format!("could not list game processes: {error}"))
        })?;
        sort_targets(&mut targets);
        Ok(targets.iter().map(target_dto).collect())
    }

    /// Injects the bridge into `pid` and dials the link.
    ///
    /// The version comes from the target the UI picked, because
    /// `resolve_bridge_library` chooses `bridge.dll` against `bridge_261.dll` from it — the
    /// same choice the managed host made from `InjectionTarget.DetectedVersion`.
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when injection cannot work in this build or session, or
    /// the library is not beside the executable.
    pub fn inject_target(
        &mut self,
        pid: u32,
        version: Option<&str>,
    ) -> Result<InjectionDto, CommandError> {
        let injector = injector();
        let exe_dir = host_executable_dir().map_err(|error| {
            CommandError::unavailable(format!("cannot locate the bridge library: {error}"))
        })?;
        let report = inject_bridge(injector.as_ref(), pid, version, &exe_dir).map_err(|error| {
            CommandError::unavailable(format!("injection into pid {pid} failed: {error}"))
        })?;
        // The bridge binds its socket as it loads, so the dial belongs here rather than to the
        // next tick: the reader retries on its own, and a press that injected must not leave
        // the panel saying "not connected" until something else happens.
        self.runtime_mut().connect_bridge();
        Ok(InjectionDto {
            pid: report.pid,
            library: report.library.clone(),
            remote_base: report.remote_base.map(|base| base as u64),
            report: report.to_string(),
        })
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
}
