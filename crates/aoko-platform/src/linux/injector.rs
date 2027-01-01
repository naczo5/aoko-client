//! Runtime native bridge injection for Linux x86_64 via `ptrace` + `dlopen`.
//!
//! No `-javaagent` or launcher arguments are required. Clicking Inject loads
//! `bridge.so` (1.8.9) or `bridge_261.so` (1.21 / 26.x) directly into the
//! selected JVM and waits for its loopback listener on port 25590.

use std::fs;
use std::path::Path;
use std::time::{Duration, Instant};

use crate::{BridgeSupport, InjectionReport, NativeBridgeInjector, PlatformError};

const LISTENER_WAIT: Duration = Duration::from_secs(30);
const LISTENER_POLL: Duration = Duration::from_millis(100);

/// Injects the Linux bridge shared library into a running Minecraft JVM.
#[derive(Debug, Default, Clone, Copy)]
pub struct LinuxBridgeInjector;

impl LinuxBridgeInjector {
    /// Creates a stateless runtime injector.
    #[must_use]
    pub fn new() -> Self {
        Self
    }

    /// Returns the PID owning a live IPv4 loopback TCP listener on `port`, if readable.
    #[must_use]
    pub fn tcp_listener_pid(port: u16) -> Option<u32> {
        let inode = listener_inode(port)?;
        let socket = format!("socket:[{inode}]");
        let socket_path = Path::new(&socket);
        let entries = fs::read_dir("/proc").ok()?;
        for entry in entries.flatten() {
            let pid = entry.file_name().to_str()?.parse::<u32>().ok();
            let Some(pid) = pid else { continue };
            if pid_owns_socket(pid, socket_path) {
                return Some(pid);
            }
        }
        None
    }

    /// Returns whether `pid` owns the loopback listener on `port`.
    #[must_use]
    pub fn owns_listener(pid: u32, port: u16) -> bool {
        let Some(inode) = listener_inode(port) else {
            return false;
        };
        let socket = format!("socket:[{inode}]");
        pid_owns_socket(pid, Path::new(&socket))
    }

    /// Checks whether a bridge is already loaded and listening inside `pid`.
    pub fn connect(&self, pid: u32) -> Result<InjectionReport, PlatformError> {
        if !Self::owns_listener(pid, aoko_protocol::BRIDGE_PORT) {
            return Err(PlatformError::not_found(format!(
                "No Aoko bridge listening for PID {pid}"
            )));
        }
        let library = loaded_bridge_path(pid).unwrap_or_default();
        Ok(InjectionReport {
            pid,
            library,
            remote_base: None,
        })
    }
}

fn listener_inode(port: u16) -> Option<String> {
    let table = fs::read_to_string("/proc/net/tcp").ok()?;
    let address = format!("0100007F:{port:04X}");
    table.lines().find_map(|line| {
        let mut fields = line.split_ascii_whitespace();
        if fields.nth(1)? != address || fields.nth(1)? != "0A" {
            return None;
        }
        fields.nth(5).map(str::to_owned)
    })
}

fn pid_owns_socket(pid: u32, socket: &Path) -> bool {
    let Ok(mut descriptors) = fs::read_dir(format!("/proc/{pid}/fd")) else {
        return false;
    };
    descriptors.any(|fd| {
        fd.is_ok_and(|entry| fs::read_link(entry.path()).is_ok_and(|link| link == socket))
    })
}

fn loaded_bridge_path(pid: u32) -> Option<String> {
    let maps = fs::read_to_string(format!("/proc/{pid}/maps")).ok()?;
    maps.lines()
        .filter_map(|line| line.split_once('/'))
        .find_map(|(_, path)| {
            let clean = path.strip_suffix(" (deleted)").unwrap_or(path);
            matches!(
                Path::new(clean).file_name()?.to_str()?,
                "bridge.so" | "bridge_261.so"
            )
            .then(|| format!("/{clean}"))
        })
}

impl NativeBridgeInjector for LinuxBridgeInjector {
    #[cfg(target_arch = "x86_64")]
    fn inject(&self, pid: u32, library: &Path) -> Result<InjectionReport, PlatformError> {
        let java = super::process::process_name(pid)
            .is_some_and(|name| crate::process::is_java_process_name(&name));
        if !java {
            return Err(PlatformError::unsupported(format!(
                "PID {pid} is not a Java/Minecraft process"
            )));
        }

        let handle = super::ptrace::inject_shared_library(pid, library)?;
        let deadline = Instant::now() + LISTENER_WAIT;
        let mut listening = false;
        while Instant::now() < deadline {
            if Self::owns_listener(pid, aoko_protocol::BRIDGE_PORT) {
                listening = true;
                break;
            }
            std::thread::sleep(LISTENER_POLL);
        }
        if !listening {
            return Err(PlatformError::os(
                "wait for bridge listener",
                format!(
                    "bridge loaded into PID {pid} but did not bind 127.0.0.1:{} within {}s; check logs/ beside the bridge .so",
                    aoko_protocol::BRIDGE_PORT,
                    LISTENER_WAIT.as_secs()
                ),
            ));
        }
        let loaded = loaded_bridge_path(pid).unwrap_or_else(|| library.display().to_string());
        Ok(InjectionReport {
            pid,
            library: loaded,
            remote_base: (handle != 0).then_some(handle as usize),
        })
    }

    #[cfg(not(target_arch = "x86_64"))]
    fn inject(&self, _pid: u32, _library: &Path) -> Result<InjectionReport, PlatformError> {
        Err(PlatformError::unsupported(
            "runtime Linux bridge injection currently supports x86_64 only",
        ))
    }

    fn support(&self) -> BridgeSupport {
        #[cfg(target_arch = "x86_64")]
        {
            BridgeSupport::Supported
        }
        #[cfg(not(target_arch = "x86_64"))]
        {
            BridgeSupport::Unsupported {
                reason: "runtime Linux bridge injection currently supports x86_64 only",
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_a_live_loopback_listener_owned_by_the_target_matches() {
        let listener = std::net::TcpListener::bind(("127.0.0.1", 0)).expect("bind");
        let port = listener.local_addr().expect("address").port();
        assert!(LinuxBridgeInjector::owns_listener(std::process::id(), port));
        assert_eq!(
            LinuxBridgeInjector::tcp_listener_pid(port),
            Some(std::process::id())
        );
        assert!(!LinuxBridgeInjector::owns_listener(u32::MAX, port));
        drop(listener);
        assert!(!LinuxBridgeInjector::owns_listener(
            std::process::id(),
            port
        ));
    }
}
