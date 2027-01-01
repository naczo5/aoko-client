//! The desktop binary.
//!
//! Nothing but the entry point: `aoko_tauri::run` owns the window, because a binary that also
//! built a runtime would be a second place to wire one. Two things must happen before the
//! window exists, and this is the only place that runs first: the log file, because
//! `windows_subsystem = "windows"` detaches a release build from every console and its errors
//! would otherwise go nowhere, and the panic hook, so a crash reports its payload, location
//! and a backtrace into that same file instead of vanishing.

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::fs::{File, OpenOptions};
use std::io::Write;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};

use tracing_subscriber::fmt::MakeWriter;

fn main() -> Result<(), tauri::Error> {
    #[cfg(target_os = "linux")]
    if std::env::var_os("WEBKIT_DISABLE_DMABUF_RENDERER").is_none() {
        // WebKitGTK's DMA-BUF path can keep a stale backing height after resize on Wayland
        // tiling compositors (stretching the UI vertically and offsetting clicks).
        // Respect an explicit user override (e.g. `WEBKIT_DISABLE_DMABUF_RENDERER=0`).
        std::env::set_var("WEBKIT_DISABLE_DMABUF_RENDERER", "1");
    }
    #[cfg(windows)]
    let _timer_resolution = aoko_platform::TimerResolution::acquire();
    let log = LogFile::open();
    install_panic_hook(Arc::clone(&log));
    install_tracing(&log);
    aoko_tauri::run()
}

/// The one log file the subscriber and the panic hook write through.
///
/// `Option<File>` under a `Mutex` because a poisoned lock must cost a dropped line, never a
/// panic inside the logger; `None` when no file could be opened, which leaves stderr as the
/// only writer.
struct LogFile(Mutex<Option<File>>);

/// How many previous sessions stay in the logs folder beside `aoko.log`.
const PREVIOUS_LOGS_TO_KEEP: usize = 10;

impl LogFile {
    /// Opens the log inside `<exe dir>/logs/`, rotating the previous log to
    /// `aoko.1.log` ... `aoko.10.log`. Falls back to the app-data/temp path when
    /// the executable's folder cannot be written. The handle is shared so the
    /// panic hook can hold a clone.
    ///
    /// `AOKO_LOG_FILE` overrides the path (see [`Self::path`]); when that override
    /// cannot be opened, this falls back to the default path with a stderr warning
    /// rather than silently running with no host log - a release build has no
    /// console, so a silent failure would leave zero host log.
    fn open() -> Arc<Self> {
        let preferred = Self::path();
        let mut file = Self::open_at(&preferred);
        if file.is_none() {
            let fallback = Self::fallback_path();
            if preferred != fallback {
                eprintln!(
                    "aoko: cannot open the log at {}; falling back to {}",
                    preferred.display(),
                    fallback.display()
                );
                file = Self::open_at(&fallback);
            }
        }
        Arc::new(Self(Mutex::new(file)))
    }

    /// Opens one log path for appending, creating its parent directory when it
    /// has one and rotating the last ten previous logs first. `None` when the
    /// path cannot be opened.
    fn open_at(path: &Path) -> Option<File> {
        // A bare file name has an empty parent; creating it would fail and
        // silently disable the log, so only real directories are created.
        if let Some(parent) = path.parent() {
            if !parent.as_os_str().is_empty() {
                std::fs::create_dir_all(parent).ok()?;
                Self::rotate_previous(parent, path);
            }
        }
        OpenOptions::new().create(true).append(true).open(path).ok()
    }

    /// Shifts `aoko.9.log` to `aoko.10.log`, ... and the current log to
    /// `aoko.1.log`, discarding the oldest archive.
    fn rotate_previous(dir: &Path, path: &Path) {
        let Some(stem) = path.file_stem().and_then(|value| value.to_str()) else {
            return;
        };
        if !path.exists() {
            return;
        }
        let archive = |index: usize| dir.join(format!("{stem}.{index}.log"));
        let _ = std::fs::remove_file(archive(PREVIOUS_LOGS_TO_KEEP));
        for index in (1..PREVIOUS_LOGS_TO_KEEP).rev() {
            let from = archive(index);
            let to = archive(index + 1);
            if from.exists() {
                if to.exists() {
                    let _ = std::fs::remove_file(&to);
                }
                let _ = std::fs::rename(&from, &to);
            }
        }
        let first = archive(1);
        if first.exists() {
            let _ = std::fs::remove_file(&first);
        }
        let _ = std::fs::rename(path, &first);
    }

    /// The log's location: `AOKO_LOG_FILE` when the environment sets it (the opt-in
    /// that points the log somewhere a user can find and attach, e.g. the desktop),
    /// else the default path inside the executable's directory.
    fn path() -> PathBuf {
        if let Some(override_path) = std::env::var_os("AOKO_LOG_FILE") {
            if !override_path.is_empty() {
                return PathBuf::from(override_path);
            }
        }
        Self::default_path()
    }

    /// The default log location: `<exe dir>/logs/aoko.log` so the logs folder
    /// sits inside the client directory.
    fn default_path() -> PathBuf {
        let dir = std::env::current_exe()
            .ok()
            .and_then(|exe| exe.parent().map(|parent| parent.join("logs")))
            .filter(|dir| !dir.as_os_str().is_empty())
            .unwrap_or_else(|| std::env::temp_dir().join("aoko").join("logs"));
        dir.join("aoko.log")
    }

    /// Last-resort location when the executable's directory is not writable:
    /// `<app data>/Aoko/logs/aoko.log`, or `<temp>/aoko.log` when the app-data
    /// root cannot be resolved.
    fn fallback_path() -> PathBuf {
        let dir = match aoko_platform::app_data_directory() {
            Ok(root) => root.join("Aoko").join("logs"),
            Err(_) => std::env::temp_dir(),
        };
        dir.join("aoko.log")
    }

    /// Appends a ready-made report, for the panic hook.
    fn append(&self, report: &str) {
        let mut slot = self.0.lock().unwrap_or_else(PoisonError::into_inner);
        if let Some(file) = slot.as_mut() {
            let _ = file.write_all(report.as_bytes());
            let _ = file.flush();
        }
    }
}

/// Hands the subscriber the file for one formatted event.
///
/// A newtype over the shared handle because the orphan rule leaves no way to implement the
/// foreign `MakeWriter` for `Arc<LogFile>` itself.
struct LogFileWriter(Arc<LogFile>);

impl<'a> MakeWriter<'a> for LogFileWriter {
    type Writer = LogWriter<'a>;

    fn make_writer(&'a self) -> Self::Writer {
        LogWriter {
            file: (self.0).0.lock().unwrap_or_else(PoisonError::into_inner),
        }
    }
}

/// One formatted event: a copy for the terminal that launched a dev build, and the file. A
/// release build's stderr goes nowhere, where the failed write is ignored.
struct LogWriter<'a> {
    file: MutexGuard<'a, Option<File>>,
}

impl Write for LogWriter<'_> {
    fn write(&mut self, buf: &[u8]) -> std::io::Result<usize> {
        let _ = std::io::stderr().write_all(buf);
        match self.file.as_mut() {
            Some(file) => file.write(buf),
            // No file: report the whole line as written so the subscriber never retries it.
            None => Ok(buf.len()),
        }
    }

    fn flush(&mut self) -> std::io::Result<()> {
        let _ = std::io::stderr().flush();
        match self.file.as_mut() {
            Some(file) => file.flush(),
            None => Ok(()),
        }
    }
}

/// Panics append their payload, location and a backtrace to the log, then the default hook
/// still prints to stderr for whatever console can show it.
fn install_panic_hook(log: Arc<LogFile>) {
    let previous = std::panic::take_hook();
    std::panic::set_hook(Box::new(move |info| {
        let payload = if let Some(text) = info.payload().downcast_ref::<&str>() {
            (*text).to_owned()
        } else if let Some(text) = info.payload().downcast_ref::<String>() {
            text.clone()
        } else {
            "the panic payload was neither &str nor String".to_owned()
        };
        let thread = std::thread::current();
        let mut report = format!(
            "panic in thread '{}': {payload}\n",
            thread.name().unwrap_or("<unnamed>"),
        );
        if let Some(location) = info.location() {
            report.push_str(&format!(
                "  at {}:{}:{}\n",
                location.file(),
                location.line(),
                location.column()
            ));
        }
        report.push_str(&format!("{}\n", std::backtrace::Backtrace::force_capture()));
        log.append(&report);
        previous(info);
    }));
}

/// Installs the `tracing` subscriber once, honouring `RUST_LOG`, teeing every event to the
/// log file and stderr.
fn install_tracing(log: &Arc<LogFile>) {
    let filter = tracing_subscriber::EnvFilter::try_from_default_env()
        .unwrap_or_else(|_| tracing_subscriber::EnvFilter::new("info"));
    let _ = tracing_subscriber::fmt()
        .with_env_filter(filter)
        .with_target(false)
        .with_writer(LogFileWriter(Arc::clone(log)))
        .try_init();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn previous_logs_rotate_to_ten_archives() {
        let dir = std::env::temp_dir().join(format!(
            "aoko-log-rotate-test-{}-{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .map(|duration| duration.as_nanos())
                .unwrap_or(0)
        ));
        std::fs::create_dir_all(&dir).expect("temp logs directory");
        for index in 1..=PREVIOUS_LOGS_TO_KEEP {
            std::fs::write(dir.join(format!("aoko.{index}.log")), format!("old{index}"))
                .expect("seed previous log");
        }
        let current = dir.join("aoko.log");
        std::fs::write(&current, "current").expect("seed current log");

        LogFile::rotate_previous(&dir, &current);

        assert_eq!(
            std::fs::read_to_string(dir.join("aoko.1.log")).expect("newest archive"),
            "current"
        );
        assert_eq!(
            std::fs::read_to_string(dir.join("aoko.2.log")).expect("shifted archive"),
            "old1"
        );
        assert_eq!(
            std::fs::read_to_string(dir.join("aoko.10.log")).expect("oldest kept archive"),
            "old9"
        );
        assert!(!current.exists());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
