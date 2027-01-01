//! File-backed store for saved Minecraft accounts, persisted as `accounts.json`.
//!
//! Port of the managed `AccountStore.cs`: the list is read once when the store
//! is opened, kept in memory, and rewritten whole on every mutation. The JSON
//! is camelCase and indented, so an existing install's file keeps loading.
//!
//! Every save writes its own sibling `<file>.tmp-<id>` (created owner-only, mode 0600 on
//! Unix, because the file holds refresh tokens), flushes it, and renames it
//! over the target, so a failed write never truncates saved credentials; the
//! in-memory list is adopted only after the rename succeeded. Rows are parsed
//! one by one, so a single malformed row is skipped with a warning rather than
//! quarantining the file; only a payload that is not a JSON array at all, or
//! exceeds `MAXIMUM_FILE_BYTES`, is renamed aside to `<file>.corrupt-<stamp>`
//! and the store starts empty.

use std::fmt;
use std::fs;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};
use std::time::{SystemTime, UNIX_EPOCH};

use aoko_platform::app_data_directory;

use super::StoredAccount;
use crate::SplitMix64;

/// The folder inside the app-data root that holds this client's files.
pub const APP_DIR: &str = "Aoko";

/// The file the account list is persisted as, inside [`APP_DIR`].
pub const ACCOUNTS_FILE_NAME: &str = "accounts.json";

/// Marker in the sibling a save writes before the rename: `<file>.tmp-<id>`.
const TEMP_SUFFIX: &str = ".tmp-";

/// Marker inside a quarantined copy's name: `<file>.corrupt-<stamp>`.
const QUARANTINE_MARKER: &str = ".corrupt-";

/// Ceiling on the store file's size; a larger file counts as corrupt. Eight
/// mebibytes is orders of magnitude past a real account list. Import files
/// are read under the same ceiling, so one constant bounds every file this
/// module parses.
pub(crate) const MAXIMUM_FILE_BYTES: u64 = 8 * 1024 * 1024;

// Millisecond lengths the two stamp formatters divide by.
const MINUTE_MS: i64 = 60_000;
const HOUR_MS: i64 = 3_600_000;
const DAY_MS: i64 = 86_400_000;

/// Why a read or write of the store failed.
#[derive(Debug, thiserror::Error)]
pub enum StoreError {
    /// The file could not be read or written.
    #[error("account store I/O failed: {0}")]
    Io(#[from] io::Error),
    /// The payload was not a JSON account list. On [`AccountStore::reload`]
    /// the file has already been renamed aside and the store started empty.
    #[error("accounts.json could not be parsed: {0}")]
    Parse(String),
    /// No saved account carries the given id.
    #[error("no saved account with id '{0}'")]
    NotFound(String),
}

/// The saved accounts, loaded from and written to one `accounts.json`.
///
/// Every mutation takes `&mut self`: the host serializes access, so the store
/// needs no lock of its own.
pub struct AccountStore {
    /// The directory the file lives in (`<app data>/Aoko` by default).
    directory: PathBuf,
    /// The accounts in file order.
    accounts: Vec<StoredAccount>,
}

/// Redacted: the rows carry access and refresh tokens, so the debug form
/// prints only the directory and the account count, never the contents.
impl fmt::Debug for AccountStore {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("AccountStore")
            .field("directory", &self.directory)
            .field("account_count", &self.accounts.len())
            .finish()
    }
}

impl AccountStore {
    /// Opens the store over an explicit directory, reading `accounts.json`
    /// once. Nothing is created: the directory appears with the first save.
    ///
    /// A missing file is an empty store; a corrupt one is renamed aside and
    /// starts empty, which this infallible signature cannot report.
    #[must_use]
    pub fn open(dir: &Path) -> Self {
        let accounts = match load(&dir.join(ACCOUNTS_FILE_NAME)) {
            Load::Rows(rows) => rows,
            Load::Recovered(_) | Load::Blocked(_) => Vec::new(),
        };
        Self {
            directory: dir.to_path_buf(),
            accounts,
        }
    }

    /// The store in the platform's app-data directory, `<app data>/Aoko`.
    ///
    /// `None` when the session names no app-data location; there is no
    /// fallback to the working directory, where the file would be lost.
    #[must_use]
    pub fn at_default_root() -> Option<Self> {
        let root = app_data_directory().ok()?;
        Some(Self::open(&root.join(APP_DIR)))
    }

    /// All saved accounts, in file order.
    #[must_use]
    pub fn accounts(&self) -> &[StoredAccount] {
        &self.accounts
    }

    /// The directory the store file lives in.
    #[must_use]
    pub fn directory(&self) -> &Path {
        &self.directory
    }

    /// Adds or updates an account, rewriting the file.
    ///
    /// Matching is by UUID first, then by name (case-insensitive); an offline
    /// incoming account matches by UUID only, so a cracked username can never
    /// overwrite a saved Microsoft or cookie account with the same name. A
    /// matched row keeps its `id`, `added_at` and `last_used_at`; its access
    /// token is only replaced by a non-blank one, its refresh token only by a
    /// non-blank one, and its `source` only when the incoming account carries
    /// a refresh token or the row has none, so a re-import never downgrades a
    /// refresh-backed entry and a credential-less save never wipes a token.
    ///
    /// # Errors
    /// [`StoreError::Io`] when the file could not be written; the in-memory
    /// list is left unchanged.
    pub fn upsert(&mut self, account: StoredAccount) -> Result<(), StoreError> {
        let mut next = self.accounts.clone();
        let offline = account.is_offline();
        let incoming_has_refresh = account.has_refresh();
        let existing = next.iter().position(|row| {
            same_uuid(&row.uuid, &account.uuid)
                || (!offline
                    && !account.name.trim().is_empty()
                    && row.name.eq_ignore_ascii_case(&account.name))
        });

        match existing {
            Some(index) => {
                let row = &mut next[index];
                row.name = account.name.clone();
                row.uuid = account.uuid.clone();
                // Only replace the access token with a non-blank one, the same
                // rule the refresh token follows: a row saved without credentials
                // (e.g. a hand-written IPC call) must not wipe a stored token.
                if !account.access_token.trim().is_empty() {
                    row.access_token = account.access_token.clone();
                }
                if incoming_has_refresh {
                    row.refresh_token = account.refresh_token.clone();
                }
                if incoming_has_refresh || !row.has_refresh() {
                    row.source = account.source.clone();
                }
            }
            None => {
                let mut account = account;
                // A blank key or stamp takes the managed initializer's value,
                // so every row stays addressable and sortable.
                if account.id.trim().is_empty() {
                    account.id = new_local_id();
                }
                if account.added_at.trim().is_empty() {
                    account.added_at = iso8601_utc(now_millis());
                }
                next.push(account);
            }
        }

        self.commit(next)
    }

    /// Removes the account with the given id, rewriting the file.
    ///
    /// Returns `false` without writing when no row carries the id.
    ///
    /// # Errors
    /// [`StoreError::Io`] when the file could not be written.
    pub fn remove(&mut self, id: &str) -> Result<bool, StoreError> {
        if id.is_empty() {
            return Ok(false);
        }
        let mut next = self.accounts.clone();
        let before = next.len();
        next.retain(|row| row.id != id);
        if next.len() == before {
            return Ok(false);
        }
        self.commit(next)?;
        Ok(true)
    }

    /// Replaces an account's tokens after a refresh, rewriting the file.
    ///
    /// A `None` or blank `refresh_token` leaves the saved one alone.
    ///
    /// # Errors
    /// [`StoreError::NotFound`] when no row carries `id`, [`StoreError::Io`]
    /// when the file could not be written.
    pub fn update_tokens(
        &mut self,
        id: &str,
        access_token: &str,
        refresh_token: Option<&str>,
    ) -> Result<(), StoreError> {
        let mut next = self.accounts.clone();
        let Some(row) = next.iter_mut().find(|row| row.id == id) else {
            return Err(StoreError::NotFound(id.to_owned()));
        };
        row.access_token = access_token.to_owned();
        if let Some(token) = refresh_token.filter(|token| !token.trim().is_empty()) {
            row.refresh_token = token.to_owned();
        }
        self.commit(next)
    }

    /// Stamps an account's `last_used_at` with now, rewriting the file.
    ///
    /// # Errors
    /// [`StoreError::NotFound`] when no row carries `id`, [`StoreError::Io`]
    /// when the file could not be written.
    pub fn mark_used(&mut self, id: &str) -> Result<(), StoreError> {
        let mut next = self.accounts.clone();
        let Some(row) = next.iter_mut().find(|row| row.id == id) else {
            return Err(StoreError::NotFound(id.to_owned()));
        };
        row.last_used_at = Some(iso8601_utc(now_millis()));
        self.commit(next)
    }

    /// Re-reads the file, for the case another process changed it.
    ///
    /// A corrupt file is renamed aside and the store starts empty, reported as
    /// [`StoreError::Parse`]; an environmental read failure keeps the rows
    /// already loaded and reports [`StoreError::Io`].
    ///
    /// # Errors
    /// [`StoreError::Parse`] or [`StoreError::Io`], as described.
    pub fn reload(&mut self) -> Result<(), StoreError> {
        match load(&self.path()) {
            Load::Rows(rows) => {
                self.accounts = rows;
                Ok(())
            }
            Load::Recovered(reason) => {
                self.accounts = Vec::new();
                Err(StoreError::Parse(reason))
            }
            Load::Blocked(error) => Err(StoreError::Io(error)),
        }
    }

    /// The store file's path.
    fn path(&self) -> PathBuf {
        self.directory.join(ACCOUNTS_FILE_NAME)
    }

    /// Writes `next` whole and adopts it only after the rename succeeded, so
    /// what the caller sees is always what the file holds.
    fn commit(&mut self, next: Vec<StoredAccount>) -> Result<(), StoreError> {
        // A serialization failure must not become an empty file.
        let json = serde_json::to_string_pretty(&next)
            .map_err(|error| StoreError::Parse(error.to_string()))?;
        write_atomically(&self.path(), &json)?;
        self.accounts = next;
        Ok(())
    }
}

/// How one read of the store file ended.
enum Load {
    /// The payload parsed; a missing or `null` file is an empty list.
    Rows(Vec<StoredAccount>),
    /// The payload was rejected and the file renamed aside; start empty.
    /// The string is the reason, reported as [`StoreError::Parse`].
    Recovered(String),
    /// The file exists but could not be read (locked, denied, a directory).
    Blocked(io::Error),
}

/// Reads the store file once, deciding between parsed, rejected and unreadable.
fn load(path: &Path) -> Load {
    // The ceiling is checked on the metadata, before anything is read, so a
    // runaway file cannot size an allocation.
    if fs::metadata(path).is_ok_and(|metadata| metadata.len() > MAXIMUM_FILE_BYTES) {
        quarantine(path);
        return Load::Recovered(format!(
            "the file exceeds the {MAXIMUM_FILE_BYTES}-byte limit"
        ));
    }

    let bytes = match fs::read(path) {
        Ok(bytes) => bytes,
        // A first launch has no file.
        Err(error) if error.kind() == io::ErrorKind::NotFound => {
            return Load::Rows(Vec::new());
        }
        Err(error) => return Load::Blocked(error),
    };

    // The metadata check above raced the read: the file may have grown
    // between the two calls. Re-check the size of what was actually read.
    if u64::try_from(bytes.len()).unwrap_or(u64::MAX) > MAXIMUM_FILE_BYTES {
        quarantine(path);
        return Load::Recovered(format!(
            "the file exceeds the {MAXIMUM_FILE_BYTES}-byte limit"
        ));
    }

    // `File.ReadAllText` decodes with a replacement fallback, so invalid bytes
    // become U+FFFD and the parse decides whether the document is usable.
    let text = String::from_utf8_lossy(&bytes);

    // Only a payload that is not a JSON array at all quarantines the file; a
    // `null` file still reads as an empty list, as the managed store wrote.
    let values = match serde_json::from_str::<Option<Vec<serde_json::Value>>>(text.as_ref()) {
        Ok(values) => values.unwrap_or_default(),
        Err(error) => {
            // Keep the bytes for the user instead of discarding saved
            // credentials.
            quarantine(path);
            return Load::Recovered(error.to_string());
        }
    };

    // Rows deserialize one by one, matching the old file_store.rs: one
    // malformed row is skipped with a warning instead of quarantining every
    // saved credential in the file.
    let mut rows = Vec::with_capacity(values.len());
    for (index, value) in values.into_iter().enumerate() {
        match serde_json::from_value::<StoredAccount>(value) {
            Ok(row) => rows.push(row),
            Err(error) => {
                tracing::warn!(row = index, %error, "skipping a malformed account row");
            }
        }
    }
    Load::Rows(rows)
}

/// The sibling one save writes before the rename: `<file>.tmp-<id>`.
///
/// The id is fresh per write — [`new_local_id`] mixes the clock, the process id and a per-call
/// sequence — so two saves, in this process or in another one pointed at the same folder, never
/// share a temporary and neither can rename the other's half-written file into place.
fn temporary_path(path: &Path) -> PathBuf {
    let mut name = path.as_os_str().to_owned();
    name.push(TEMP_SUFFIX);
    name.push(new_local_id());
    PathBuf::from(name)
}

/// Writes `contents` through a sibling `<file>.tmp-<id>` and renames it over `path`.
///
/// The rename is the atomic step: either the old file or the complete new one
/// is visible. A failure half way leaves the old file untouched and deletes
/// the temporary.
fn write_atomically(path: &Path, contents: &str) -> io::Result<()> {
    // The directory appears with the first save; an empty parent is the
    // working directory, which needs no creating.
    if let Some(directory) = path
        .parent()
        .filter(|parent| !parent.as_os_str().is_empty())
    {
        fs::create_dir_all(directory)?;
    }

    let temporary = temporary_path(path);

    let written = (|| {
        // The file holds MSA refresh tokens, so on Unix it is created
        // owner-read/write only (0600) rather than with the umask's default
        // group/world bits. Windows relies on ACLs and needs no mode.
        let mut options = fs::OpenOptions::new();
        options.write(true).create(true).truncate(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        let mut file = options.open(&temporary)?;
        file.write_all(contents.as_bytes())?;
        // Only a flushed file makes the bytes durable; a crash between an
        // unsynced rename and the write-back would leave an empty store where
        // a good one was.
        file.sync_all()?;
        // Windows cannot rename a file that is still open.
        drop(file);
        fs::rename(&temporary, path)
    })();

    if written.is_err() {
        let _ = fs::remove_file(&temporary);
    }
    written
}

/// Moves an unreadable file aside to `<file>.corrupt-<yyyyMMdd-HHmmss>` and
/// reports where it went, or `None` when the rename itself failed (the store
/// starts empty either way).
fn quarantine(path: &Path) -> Option<PathBuf> {
    let name = path.file_name()?;
    let mut quarantined = name.to_os_string();
    quarantined.push(QUARANTINE_MARKER);
    quarantined.push(quarantine_stamp(now_millis()));

    let target = path.with_file_name(quarantined);
    fs::rename(path, &target).ok().map(|()| target)
}

/// Two spellings of the same profile UUID — with or without dashes, in either
/// case — are the same account; a blank pair never matches.
fn same_uuid(left: &str, right: &str) -> bool {
    !left.trim().is_empty()
        && !right.trim().is_empty()
        && left
            .replace('-', "")
            .eq_ignore_ascii_case(&right.replace('-', ""))
}

/// A fresh local key: `Guid.NewGuid().ToString("N")`, 32 lowercase hex digits.
///
/// The key never leaves the app, so mixing the clock with a per-call sequence
/// through the crate's own [`SplitMix64`] is enough: two ids would have to
/// share both the nanosecond and the counter value to collide.
///
/// This is the canonical id generator for every layer; the tauri host uses it
/// instead of keeping its own collision-prone copy.
#[must_use]
pub fn new_local_id() -> String {
    static SEQUENCE: AtomicU64 = AtomicU64::new(0);

    let sequence = SEQUENCE.fetch_add(1, Ordering::Relaxed);
    let nanos = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |elapsed| elapsed.as_nanos() as u64);
    let seed = nanos ^ (u64::from(std::process::id()) << 32) ^ sequence.rotate_left(17);

    let mut rng = SplitMix64::new(seed);
    format!("{:016x}{:016x}", rng.next_u64(), rng.next_u64())
}

/// Milliseconds since the Unix epoch, for the stamps this module writes.
///
/// Exported so callers can stamp "now" through [`iso8601_utc`], the canonical
/// formatter, instead of keeping a second one.
#[must_use]
pub fn now_millis() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |elapsed| {
            i64::try_from(elapsed.as_millis()).unwrap_or(i64::MAX)
        })
}

/// The round-trip form `System.Text.Json` writes for a `DateTimeOffset`:
/// `yyyy-MM-ddTHH:mm:ss.fffffff+00:00`. The system clock stops at
/// milliseconds, so the last four fraction digits are zeros.
///
/// This is the canonical ISO 8601 formatter for account stamps; the tauri
/// host uses it (with [`now_millis`]) instead of its own formatter.
#[must_use]
pub fn iso8601_utc(millis: i64) -> String {
    let (days, rest) = (millis.div_euclid(DAY_MS), millis.rem_euclid(DAY_MS));
    let (year, month, day) = civil_from_days(days);
    let hour = rest / HOUR_MS;
    let minute = (rest % HOUR_MS) / MINUTE_MS;
    let second = (rest % MINUTE_MS) / 1000;
    let fraction = rest % 1000;

    format!(
        "{year:04}-{month:02}-{day:02}T{hour:02}:{minute:02}:{second:02}.{fraction:03}0000+00:00"
    )
}

/// The UTC `yyyyMMdd-HHmmss` stamp inside a quarantine name.
fn quarantine_stamp(millis: i64) -> String {
    let (days, rest) = (millis.div_euclid(DAY_MS), millis.rem_euclid(DAY_MS));
    let (year, month, day) = civil_from_days(days);

    format!(
        "{year:04}{month:02}{day:02}-{:02}{:02}{:02}",
        rest / HOUR_MS,
        (rest % HOUR_MS) / MINUTE_MS,
        (rest % MINUTE_MS) / 1000
    )
}

/// The date half of a Unix timestamp (Howard Hinnant's `civil_from_days`), so
/// no date crate is pulled in for two stamps.
fn civil_from_days(days: i64) -> (i64, i64, i64) {
    let shifted = days + 719_468;
    let era = if shifted >= 0 {
        shifted
    } else {
        shifted - 146_096
    } / 146_097;
    let day_of_era = shifted - era * 146_097;
    let year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36_524 - day_of_era / 146_096) / 365;
    let year = year_of_era + era * 400;
    let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    let month_prime = (5 * day_of_year + 2) / 153;
    let day = day_of_year - (153 * month_prime + 2) / 5 + 1;
    let month = if month_prime < 10 {
        month_prime + 3
    } else {
        month_prime - 9
    };

    (if month <= 2 { year + 1 } else { year }, month, day)
}

#[cfg(test)]
mod tests;
