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
use std::path::PathBuf;
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};

use tracing_subscriber::fmt::MakeWriter;

fn main() -> Result<(), tauri::Error> {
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

impl LogFile {
    /// Opens the log, beside the app-data root when one can be resolved, else beside the
    /// system temp directory. The handle is shared so the panic hook can hold a clone.
    fn open() -> Arc<Self> {
        let file = Self::path().and_then(|path| {
            std::fs::create_dir_all(path.parent()?).ok()?;
            OpenOptions::new()
                .create(true)
                .append(true)
                .open(&path)
                .ok()
        });
        Arc::new(Self(Mutex::new(file)))
    }

    /// The log's location: `<app data>/Aoko/logs/aoko.log`, or `<temp>/aoko.log` when the
    /// app-data root cannot be resolved (a session with no answer to where user data lives).
    fn path() -> Option<PathBuf> {
        let dir = match aoko_platform::app_data_directory() {
            Ok(root) => root.join("Aoko").join("logs"),
            Err(_) => std::env::temp_dir(),
        };
        Some(dir.join("aoko.log"))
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
