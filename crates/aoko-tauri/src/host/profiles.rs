//! The named-config store the host writes through, and the coalesced auto-save writer.
//!
//! Every filesystem call goes to [`aoko_platform::ProfileStore`], which owns the atomic swap,
//! the legacy migration and the classified errors. Nothing here opens a file itself: a second
//! writer of the same directory is how a profile gets truncated.
//!
//! The auto-save slot is the profile's `config.json` (`AUTO_SAVE_CONFIG_NAME`), written by
//! [`AutoSaver`] on its own thread so a slider drag does not block the IPC call that caused it.
//! The writer is latest-wins: a drag that queues forty documents writes the fortieth, which is
//! what `ConfigChangeCoalesceMs` bought in the managed host.

use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Condvar, Mutex};

use aoko_platform::{PlatformError, ProfileStore};
use aoko_protocol::profile::AUTO_SAVE_CONFIG_NAME;

use crate::ipc::errors::CommandError;
use crate::ipc::ConfigsDto;

/// The named configs, as the host sees them.
pub struct Configs {
    store: Option<ProfileStore>,
    error: Option<String>,
}

impl Configs {
    /// Opens the real store: create the directory, copy any legacy profiles in, keep going.
    ///
    /// A store that cannot be opened is not fatal and is not replaced by a silent default:
    /// [`ConfigsDto::error`] carries the reason and every command answers with it, which is
    /// what `Shell::from_system` does with `Profiles::store_error` in the GPUI build.
    #[must_use]
    pub fn from_system() -> Self {
        match ProfileStore::from_system() {
            Ok(store) => {
                if let Err(error) = store.initialize() {
                    tracing::warn!(%error, "the profile directory could not be created");
                }
                match store.migrate_legacy_profiles() {
                    Ok(0) => {}
                    Ok(migrated) => tracing::info!(migrated, "legacy configs migrated"),
                    Err(error) => tracing::warn!(%error, "legacy config migration failed"),
                }
                Self {
                    store: Some(store),
                    error: None,
                }
            }
            Err(error) => {
                tracing::warn!(%error, "the profile store could not be opened");
                Self {
                    store: None,
                    error: Some(error.to_string()),
                }
            }
        }
    }

    /// A store over an explicit directory, for a test or a host built over a temporary root.
    #[must_use]
    pub fn at(store: ProfileStore) -> Self {
        Self {
            store: Some(store),
            error: None,
        }
    }

    /// A store that is not there, for a test or a machine without an app-data directory.
    #[must_use]
    pub fn unavailable(reason: impl Into<String>) -> Self {
        Self {
            store: None,
            error: Some(reason.into()),
        }
    }

    /// The bootstrap row.
    #[must_use]
    pub fn status(&self) -> ConfigsDto {
        let names = self.list().unwrap_or_default();
        ConfigsDto {
            supported: self.store.is_some(),
            names,
            directory: self.directory().map(|path| path.display().to_string()),
            error: self.error.clone(),
        }
    }

    /// The directory the configs live in, for the "open folder" row.
    #[must_use]
    pub fn directory(&self) -> Option<PathBuf> {
        self.store
            .as_ref()
            .map(|store| store.profiles_dir().to_path_buf())
    }

    /// Starts the auto-save writer, or `None` when there is no store to write through.
    #[must_use]
    pub fn open_saver(&self) -> Option<AutoSaver> {
        self.store.clone().map(AutoSaver::start)
    }

    /// The named configs, as the store lists them (auto-save slot excluded).
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when there is no store, else the store's own refusal.
    pub fn list(&self) -> Result<Vec<String>, CommandError> {
        let store = self.require()?;
        store.list_profiles().map_err(CommandError::from)
    }

    /// Reads one config's document.
    ///
    /// # Errors
    /// As [`Self::list`], plus a miss for a name that is not on disk.
    pub fn read(&self, name: &str) -> Result<String, CommandError> {
        let store = self.require()?;
        store
            .read_profile(name)
            .map_err(|error| missing_config(name, error))
    }

    /// Writes one config's document, atomically.
    ///
    /// # Errors
    /// As [`Self::list`], plus a refusal for an unsanitised name.
    pub fn write(&self, name: &str, json: &str) -> Result<(), CommandError> {
        let store = self.require()?;
        store.write_profile(name, json).map_err(CommandError::from)
    }

    /// Removes one config.
    ///
    /// # Errors
    /// As [`Self::list`], plus a miss for a name that is not on disk.
    pub fn delete(&self, name: &str) -> Result<(), CommandError> {
        let store = self.require()?;
        store
            .delete_profile(name)
            .map_err(|error| missing_config(name, error))
    }

    /// The open store, or the reason there is none.
    fn require(&self) -> Result<&ProfileStore, CommandError> {
        self.store.as_ref().ok_or_else(|| {
            CommandError::unavailable(format!(
                "no config directory is available: {}",
                self.error.as_deref().unwrap_or("its location is unknown")
            ))
        })
    }
}

/// Turns a store miss into the card's sentence, keeping every other error classified.
fn missing_config(name: &str, error: PlatformError) -> CommandError {
    match error {
        PlatformError::NotFound { .. } => {
            CommandError::invalid(format!("there is no config named '{name}'"))
        }
        other => CommandError::from(other),
    }
}

/// The latest-wins writer for the auto-save slot.
///
/// One thread for the life of the process. [`Self::queue`] stores the document and wakes it;
/// the writer takes whatever is newest and writes it, so a burst of slider moves costs one
/// pass per write rather than one thread per move.
///
/// [`Self::progress`] counts completed write attempts. It exists so a test can wait on a
/// signal the writer produces instead of sleeping a guessed interval — the repository forbids
/// timing assertions, and a sleep would be exactly that.
#[derive(Clone)]
pub struct AutoSaver {
    slot: Arc<(Mutex<Option<String>>, Condvar)>,
    written: Arc<(Mutex<u64>, Condvar)>,
    stop: Arc<AtomicBool>,
}

impl AutoSaver {
    /// Starts the writer against an open store.
    #[must_use]
    pub fn start(store: ProfileStore) -> Self {
        let state = Self::new_state();
        let writer = state.clone();
        let spawned = std::thread::Builder::new()
            .name("aoko-auto-save".to_owned())
            .spawn(move || {
                while let Some(document) = take_pending(&writer.slot, &writer.stop) {
                    if let Err(error) = store.write_profile(AUTO_SAVE_CONFIG_NAME, &document) {
                        tracing::warn!(%error, "the auto-save slot could not be written");
                    }
                    writer.finish_one();
                }
            });
        if let Err(error) = spawned {
            tracing::warn!(%error, "the auto-save writer could not be started");
        }
        state
    }

    /// The state half, shared with the writer thread.
    fn new_state() -> Self {
        Self {
            slot: Arc::new((Mutex::new(None), Condvar::new())),
            written: Arc::new((Mutex::new(0), Condvar::new())),
            stop: Arc::new(AtomicBool::new(false)),
        }
    }

    /// Queues a document, replacing anything not yet written.
    pub fn queue(&self, document: String) {
        let (lock, condvar) = &*self.slot;
        if let Ok(mut pending) = lock.lock() {
            *pending = Some(document);
            condvar.notify_one();
        }
    }

    /// How many write attempts have finished.
    #[must_use]
    pub fn progress(&self) -> u64 {
        let (lock, _) = &*self.written;
        lock.lock().map(|count| *count).unwrap_or(0)
    }

    /// Waits until at least `at_least` write attempts have finished.
    ///
    /// Returns whether the count was reached before `timeout`. Reports a stall rather than
    /// hanging, so a broken writer fails a test instead of wedging the suite.
    #[must_use]
    pub fn wait_for_progress(&self, at_least: u64, timeout: std::time::Duration) -> bool {
        let (lock, condvar) = &*self.written;
        let Ok(mut count) = lock.lock() else {
            return false;
        };
        let deadline = std::time::Instant::now() + timeout;
        while *count < at_least {
            let remaining = deadline.saturating_duration_since(std::time::Instant::now());
            if remaining.is_zero() {
                return false;
            }
            match condvar.wait_timeout(count, remaining) {
                Ok((next, _)) => count = next,
                Err(_) => return false,
            }
        }
        true
    }

    fn finish_one(&self) {
        let (lock, condvar) = &*self.written;
        if let Ok(mut count) = lock.lock() {
            *count += 1;
            condvar.notify_all();
        }
    }
}

impl Drop for AutoSaver {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        let (lock, condvar) = &*self.slot;
        if let Ok(mut pending) = lock.lock() {
            // Drop the unwritten document rather than blocking the drop on a disk write.
            *pending = None;
            condvar.notify_all();
        }
    }
}

/// Blocks until there is a document to write, or the writer is told to stop.
fn take_pending(slot: &Arc<(Mutex<Option<String>>, Condvar)>, stop: &AtomicBool) -> Option<String> {
    let (lock, condvar) = &**slot;
    let mut pending = lock.lock().ok()?;
    loop {
        if stop.load(Ordering::Acquire) {
            return None;
        }
        if let Some(document) = pending.take() {
            return Some(document);
        }
        pending = condvar.wait(pending).ok()?;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use aoko_protocol::profile::{load_profile, to_profile_json, Profile};

    fn store() -> (tempfile::TempDir, Configs) {
        let root = tempfile::tempdir().expect("a scratch root");
        let store = ProfileStore::new(root.path());
        store.initialize().expect("the directory");
        (
            root,
            Configs {
                store: Some(store),
                error: None,
            },
        )
    }

    #[test]
    fn a_config_round_trips_through_the_store_and_the_listing_follows() {
        let (_root, configs) = store();
        let document = to_profile_json(&Profile::default());

        configs.write("Daily", &document).expect("write");
        assert_eq!(configs.list().expect("list"), vec!["Daily".to_owned()]);
        let back = configs.read("Daily").expect("read");
        assert_eq!(
            load_profile(&back).profile.map(|profile| profile.name),
            Some(Profile::default().name),
            "the document loads back"
        );

        configs.delete("Daily").expect("delete");
        assert!(configs.list().expect("list").is_empty());
        assert_eq!(
            configs.delete("Daily").expect_err("already gone").code,
            CommandError::INVALID,
            "the miss is reported, not swallowed"
        );
    }

    #[test]
    fn a_missing_store_refuses_every_call_with_the_reason() {
        let configs = Configs::unavailable("no app-data directory");
        let status = configs.status();
        assert!(!status.supported);
        assert!(status
            .error
            .as_deref()
            .is_some_and(|error| error.contains("app-data")));
        for error in [
            configs.list().expect_err("list"),
            configs.read("Daily").expect_err("read"),
            configs.write("Daily", "{}").expect_err("write"),
            configs.delete("Daily").expect_err("delete"),
        ] {
            assert_eq!(error.code, CommandError::UNAVAILABLE);
            assert!(error.message.contains("no app-data directory"));
        }
    }

    #[test]
    fn queueing_replaces_a_document_that_has_not_been_written_yet() {
        // No writer thread: this is the queue's own contract, so there is nothing to race.
        let saver = AutoSaver::new_state();
        saver.queue("{\"name\":\"first\"}".to_owned());
        saver.queue("{\"name\":\"last\"}".to_owned());
        let (lock, _) = &*saver.slot;
        assert_eq!(
            lock.lock()
                .map(|pending| pending.clone())
                .unwrap_or_default(),
            Some("{\"name\":\"last\"}".to_owned()),
            "a drag writes once, with the value it ended on"
        );
    }

    #[test]
    fn the_auto_saver_writes_the_document_it_was_handed() {
        let (_root, configs) = store();
        let store = configs.store.clone().expect("a store");
        let saver = AutoSaver::start(store.clone());
        let document = "{\"name\":\"queued\"}".to_owned();

        saver.queue(document.clone());
        assert!(
            saver.wait_for_progress(1, std::time::Duration::from_secs(5)),
            "the writer never reported a write"
        );
        // Read back through the store, so the assertion follows the same directory the host
        // and the app agree on rather than a path this test guessed.
        assert_eq!(
            store.read_profile(AUTO_SAVE_CONFIG_NAME).expect("the slot"),
            document
        );
    }
}
