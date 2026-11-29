//! The coalesced auto-save writer for the profile's `config.json`.
//!
//! Split out of [`crate::host::profiles`], which owns the *named* configs: this is the one file
//! the host writes without being asked to, so the rules are different. It is latest-wins (a drag
//! that queues forty documents writes the fortieth — the managed `ConfigChangeCoalesceMs`), it
//! runs on its own thread so a slider does not block the IPC call that caused it, and it has a
//! synchronous [`AutoSaver::flush`] because the process can go away before the thread runs.
//!
//! The store itself is [`aoko_platform::ProfileStore`]: nothing here opens a file, which is what
//! keeps the atomic swap and the legacy migration in one place.

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Condvar, Mutex, PoisonError};

use aoko_platform::{PlatformError, ProfileStore};
use aoko_protocol::profile::AUTO_SAVE_CONFIG_NAME;

/// The latest-wins writer for the auto-save slot.
///
/// One thread for the life of the process. [`Self::queue`] stores the document and wakes it;
/// the writer takes whatever is newest and writes it, so a burst of slider moves costs one
/// pass per write rather than one thread per move.
///
/// Two paths write, and the write lock is what keeps them in order: the thread writes
/// the document it took from the queue, and [`AutoSaver::flush`] (or the drop) replaces the
/// queue synchronously. Without that lock a close could flush the newest document and then have
/// the thread wake up holding the one it took a moment earlier, putting the older bytes back on
/// disk — the same lost edit the flush exists to prevent.
///
/// Every lock recovers a poison instead of propagating it. A poisoned mutex used to end the
/// writer's loop outright — `lock().ok()?` answered `None` — and the auto-save slot then
/// silently stopped for the rest of the session; the document is a plain `String`, so the
/// recovered data is as trustworthy as any other read of it.
///
/// [`AutoSaver::progress`] counts completed write attempts. It exists so a test can wait on a
/// signal the writer produces instead of sleeping a guessed interval — the repository forbids
/// timing assertions, and a sleep would be exactly that.
#[derive(Clone)]
pub struct AutoSaver {
    slot: Arc<(Mutex<Option<String>>, Condvar)>,
    written: Arc<(Mutex<u64>, Condvar)>,
    stop: Arc<AtomicBool>,
    /// The write lock. Held by whoever is writing the slot, so the thread and a flush cannot
    /// interleave and leave an older document behind.
    writing: Arc<Mutex<()>>,
    /// The store both writers go through.
    store: ProfileStore,
}

impl AutoSaver {
    /// Starts the writer against an open store.
    #[must_use]
    pub fn start(store: ProfileStore) -> Self {
        let state = Self::new_state(store);
        let writer = state.clone();
        let spawned = std::thread::Builder::new()
            .name("aoko-auto-save".to_owned())
            .spawn(move || {
                while wait_for_document(&writer.slot, &writer.stop) {
                    // The write lock is taken **before** the document, so a `flush` that got
                    // there first leaves nothing for this iteration to put back on disk.
                    let guard = writer
                        .writing
                        .lock()
                        .unwrap_or_else(PoisonError::into_inner);
                    let Some(document) = take_pending(&writer.slot) else {
                        continue;
                    };
                    if let Err(error) = writer.store.write_profile(AUTO_SAVE_CONFIG_NAME, &document)
                    {
                        tracing::warn!(%error, "the auto-save slot could not be written");
                    }
                    drop(guard);
                    writer.finish_one();
                }
            });
        if let Err(error) = spawned {
            tracing::warn!(%error, "the auto-save writer could not be started");
        }
        state
    }

    /// The state half, shared with the writer thread.
    fn new_state(store: ProfileStore) -> Self {
        Self {
            slot: Arc::new((Mutex::new(None), Condvar::new())),
            written: Arc::new((Mutex::new(0), Condvar::new())),
            stop: Arc::new(AtomicBool::new(false)),
            writing: Arc::new(Mutex::new(())),
            store,
        }
    }

    /// Queues a document, replacing anything not yet written.
    pub fn queue(&self, document: String) {
        let (lock, condvar) = &*self.slot;
        let mut pending = lock.lock().unwrap_or_else(PoisonError::into_inner);
        *pending = Some(document);
        condvar.notify_one();
    }

    /// Writes `document` to the slot before returning, dropping whatever was still queued.
    ///
    /// The close path's save. [`Self::queue`] only schedules a write, so a profile edit and a
    /// window close in quick succession used to lose the edit: the application shut down with
    /// the document still in the queue and the writer thread never got to it. Here the write
    /// has happened by the time the call answers.
    ///
    /// The queued document goes rather than being written first: it is older than `document`
    /// by construction, and writing both would put the stale one on disk if the thread ran
    /// between them.
    ///
    /// # Errors
    /// The store's refusal, which the caller reports instead of closing on a silent loss.
    pub fn flush(&self, document: String) -> Result<(), PlatformError> {
        let guard = self.writing.lock().unwrap_or_else(PoisonError::into_inner);
        if take_pending(&self.slot).is_some() {
            tracing::debug!("the auto-save queue held an older document; the flush replaces it");
        }
        let result = self.store.write_profile(AUTO_SAVE_CONFIG_NAME, &document);
        drop(guard);
        self.finish_one();
        result
    }

    /// How many write attempts have finished.
    #[must_use]
    pub fn progress(&self) -> u64 {
        let (lock, _) = &*self.written;
        lock.lock()
            .map(|count| *count)
            .unwrap_or_else(|poisoned| *poisoned.into_inner())
    }

    /// Waits until at least `at_least` write attempts have finished.
    ///
    /// Returns whether the count was reached before `timeout`. Reports a stall rather than
    /// hanging, so a broken writer fails a test instead of wedging the suite.
    #[must_use]
    pub fn wait_for_progress(&self, at_least: u64, timeout: std::time::Duration) -> bool {
        let (lock, condvar) = &*self.written;
        let mut count = lock.lock().unwrap_or_else(PoisonError::into_inner);
        let deadline = std::time::Instant::now() + timeout;
        while *count < at_least {
            let remaining = deadline.saturating_duration_since(std::time::Instant::now());
            if remaining.is_zero() {
                return false;
            }
            count = match condvar.wait_timeout(count, remaining) {
                Ok((next, _)) => next,
                // The poison wraps the whole `(guard, result)` pair; the guard is `.0`.
                Err(poisoned) => poisoned.into_inner().0,
            };
        }
        true
    }

    fn finish_one(&self) {
        let (lock, condvar) = &*self.written;
        let mut count = lock.lock().unwrap_or_else(PoisonError::into_inner);
        *count += 1;
        condvar.notify_all();
    }
}

impl Drop for AutoSaver {
    /// Writes what is still queued, then stops the writer.
    ///
    /// This used to drop the unwritten document, which made the queue a trap on the one path
    /// nobody can retry: a window closed while a document was pending left the last edit out of
    /// `config.json` for good. The write is synchronous because a drop is the last thing that
    /// happens — there is no later pass to defer to.
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        let guard = self.writing.lock().unwrap_or_else(PoisonError::into_inner);
        if let Some(document) = take_pending(&self.slot) {
            if let Err(error) = self.store.write_profile(AUTO_SAVE_CONFIG_NAME, &document) {
                tracing::warn!(%error, "the auto-save slot could not be written on the way out");
            }
            self.finish_one();
        }
        // Woken while the slot is held, so a writer that is deciding whether to wait cannot
        // miss the stop that this drop just raised.
        let (lock, condvar) = &*self.slot;
        let _held = lock.lock().unwrap_or_else(PoisonError::into_inner);
        condvar.notify_all();
        drop(guard);
    }
}

/// Blocks until there is a document to write, or the writer is told to stop.
///
/// The lock and the wait both recover a poison: this loop is what a panic used to end, which
/// is how the writer used to die for the rest of the session. The recovered guard comes back
/// inside the error, so the document queue survives it.
///
/// Only *waits*. The document is taken afterwards, under the write lock, so a flush that lands
/// in between wins.
fn wait_for_document(slot: &Arc<(Mutex<Option<String>>, Condvar)>, stop: &AtomicBool) -> bool {
    let (lock, condvar) = &**slot;
    let mut pending = lock.lock().unwrap_or_else(PoisonError::into_inner);
    loop {
        if stop.load(Ordering::Acquire) {
            return false;
        }
        if pending.is_some() {
            return true;
        }
        pending = match condvar.wait(pending) {
            Ok(next) => next,
            Err(poisoned) => poisoned.into_inner(),
        };
    }
}

/// Takes the queued document, if there is one.
///
/// Callers hold [`AutoSaver::writing`], which is what makes "take then write" one step.
fn take_pending(slot: &Arc<(Mutex<Option<String>>, Condvar)>) -> Option<String> {
    let (lock, _) = &**slot;
    lock.lock().unwrap_or_else(PoisonError::into_inner).take()
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A store over a scratch directory, plus the guard that keeps it alive.
    fn store() -> (tempfile::TempDir, ProfileStore) {
        let root = tempfile::tempdir().expect("a scratch root");
        let store = ProfileStore::new(root.path());
        store.initialize().expect("the directory");
        (root, store)
    }

    #[test]
    fn queueing_replaces_a_document_that_has_not_been_written_yet() {
        // No writer thread: this is the queue's own contract, so there is nothing to race.
        let root = tempfile::tempdir().expect("a scratch root");
        let saver = AutoSaver::new_state(ProfileStore::new(root.path()));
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

    /// `flush` writes before it answers, so a close that follows it cannot lose the document.
    ///
    /// The queued document goes with it: it is older than the flush's, and writing both would
    /// put the stale bytes on disk whenever the writer thread ran in between.
    #[test]
    fn a_flush_writes_the_document_it_was_handed_and_drops_the_older_one() {
        let root = tempfile::tempdir().expect("a scratch root");
        let store = ProfileStore::new(root.path());
        store.initialize().expect("the directory");
        // No writer thread: the flush is the only path, which is what makes this deterministic.
        let saver = AutoSaver::new_state(store.clone());
        saver.queue("{\"name\":\"queued\"}".to_owned());

        saver
            .flush("{\"name\":\"flushed\"}".to_owned())
            .expect("the flush writes");

        assert_eq!(
            store.read_profile(AUTO_SAVE_CONFIG_NAME).expect("the slot"),
            "{\"name\":\"flushed\"}"
        );
        let (lock, _) = &*saver.slot;
        assert!(
            lock.lock()
                .map(|pending| pending.is_none())
                .unwrap_or(false),
            "the superseded document stayed queued"
        );
        assert_eq!(saver.progress(), 1, "the flush reports a finished attempt");
    }

    /// A drop writes the document still in the queue instead of throwing it away.
    ///
    /// This is the close that beats the writer thread to the document: the queue is the last
    /// copy of the edit, and a drop is the last chance anything runs.
    #[test]
    fn a_dropped_auto_saver_writes_what_was_still_queued() {
        let root = tempfile::tempdir().expect("a scratch root");
        let store = ProfileStore::new(root.path());
        store.initialize().expect("the directory");
        {
            let saver = AutoSaver::new_state(store.clone());
            saver.queue("{\"name\":\"pending at close\"}".to_owned());
        }

        assert_eq!(
            store.read_profile(AUTO_SAVE_CONFIG_NAME).expect("the slot"),
            "{\"name\":\"pending at close\"}"
        );
    }

    #[test]
    fn the_auto_saver_writes_the_document_it_was_handed() {
        let (_root, store) = store();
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

    #[test]
    fn a_poisoned_slot_does_not_end_the_auto_saver() {
        let (_root, store) = store();
        let saver = AutoSaver::start(store.clone());

        // A panic while the slot lock is held: exactly the event that used to end the writer,
        // because its next `lock().ok()?` answered `None` and the loop returned for good.
        let slot = Arc::clone(&saver.slot);
        let _ = std::thread::spawn(move || {
            let (lock, _) = &*slot;
            let _guard = lock.lock().expect("held while the panic lands");
            panic!("the writer died holding the slot lock");
        })
        .join();

        saver.queue("{\"name\":\"after the poison\"}".to_owned());
        assert!(
            saver.wait_for_progress(1, std::time::Duration::from_secs(5)),
            "the writer kept going after the poison"
        );
        assert_eq!(
            store.read_profile(AUTO_SAVE_CONFIG_NAME).expect("the slot"),
            "{\"name\":\"after the poison\"}"
        );
    }
}
