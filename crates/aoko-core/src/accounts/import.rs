//! Bulk import orchestration: job preparation and sequential execution.
//!
//! Ported from the IAS `CookiePopupScreen` (`addJobs`, `importCookieFiles`,
//! `importFromFolder`, `detectType`) and `IAS.listImportFiles`: pasted text,
//! a file, or a folder of files is split into one [`ImportJob`] per account,
//! and [`run_import`] authenticates each job and stores the result.
//!
//! [`prepare_jobs_from_text`] and [`prepare_jobs_from_path`] are pure
//! (parsing and disk reads only); [`run_import`] blocks on HTTP, so the host
//! runs it on a worker thread.
//!
//! Record splitting, token extraction and type detection come from
//! `aoko_protocol::accounts::import` ([`split_records`], [`extract_tokens`],
//! [`detect_import_type`], [`ImportType`]); this module adds the job
//! preparation and the sequential authenticate-and-store orchestration.
//!
//! Execution mirrors `CookiePopupScreen.startCreateSingleSource`: every job
//! is tried against the cookie formats first and only falls back to token
//! auth when the record does not parse as cookies. [`ImportType`] is a
//! display hint and never routes execution.

use std::fmt;
use std::fs;
use std::path::{Path, PathBuf};

use aoko_protocol::accounts::cookie::{self, CookieFormat, ParsedCookies};
use aoko_protocol::accounts::import::{
    detect_import_type, extract_tokens, is_import_file, looks_like_mca_token, normalize_token,
    split_records,
};

use super::auth::{AuthClient, MinecraftProfile};
use super::store::{AccountStore, MAXIMUM_FILE_BYTES};
use super::StoredAccount;
pub use aoko_protocol::accounts::import::ImportType;

/// One import job: a single account to authenticate and store.
#[derive(Clone, PartialEq, Eq)]
pub struct ImportJob {
    /// Human-readable label (e.g. "file.txt #2" or "paste #1").
    pub label: String,
    /// The record content (cookie text or token string). Sensitive: the
    /// manual `Debug` impl never prints it, only its length.
    pub record: String,
    /// The detected import type. A display hint for labeling only; execution
    /// routing ignores it (`run_job` tries cookies first for every job).
    pub import_type: ImportType,
}

/// Redacted: the record holds live cookie text or tokens, so the debug form
/// prints only the label, the type hint and the record length — never the
/// record itself.
impl fmt::Debug for ImportJob {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("ImportJob")
            .field("label", &self.label)
            .field("import_type", &self.import_type)
            .field("record_len", &self.record.len())
            .finish()
    }
}

/// The outcome of a bulk import.
#[derive(Debug, Default)]
pub struct ImportResult {
    /// Successfully imported accounts.
    pub imported: Vec<StoredAccount>,
    /// Labels of records that failed, with reasons.
    pub failures: Vec<(String, String)>,
    /// Labels of records that matched an existing account (duplicates).
    pub duplicates: Vec<String>,
}

/// The authentication outcome for one import job.
///
/// Produced by [`authenticate_jobs`] on a worker thread with no host lock
/// held; consumed by [`store_authenticated`] under the lock. Keeping the
/// HTTP phase separate from the store phase is what lets a bulk import run
/// without freezing the host's tick thread.
#[derive(Debug)]
pub enum JobAuthOutcome {
    /// Authentication succeeded.
    Ok {
        /// The job's label, carried through for result reporting.
        label: String,
        /// The authenticated profile.
        profile: MinecraftProfile,
        /// The store `source` label for the account row.
        source: &'static str,
    },
    /// Authentication failed with a token-free reason.
    Failed {
        /// The job's label.
        label: String,
        /// The failure reason.
        error: String,
    },
}

/// Prepares import jobs from pasted text.
///
/// Splits multi-account text into records, extracts tokens, and detects
/// types. Records are labeled `paste`, or `paste #N` when the text holds
/// several.
#[must_use]
pub fn prepare_jobs_from_text(text: &str) -> Vec<ImportJob> {
    let records = split_records(text);
    let mut jobs = Vec::new();
    for (index, record) in records.iter().enumerate() {
        let label = if records.len() == 1 {
            "paste".to_owned()
        } else {
            format!("paste #{}", index + 1)
        };
        add_jobs(&mut jobs, &label, record);
    }
    jobs
}

/// Prepares import jobs from a file or folder path.
///
/// If the path is a directory, scans it for import files
/// (`.txt`/`.json`/`.cookies`/`.cookie`). If it is a file, reads and splits
/// it. Returns the jobs plus any file-read errors as `(label, reason)`.
pub fn prepare_jobs_from_path(path: &Path) -> (Vec<ImportJob>, Vec<(String, String)>) {
    let mut jobs = Vec::new();
    let mut errors = Vec::new();
    if path.is_dir() {
        for file in list_import_files(path) {
            let label = file_name(&file);
            match read_import_text(&file) {
                Ok(text) => add_file_jobs(&mut jobs, &label, &text),
                Err(error) => errors.push((label, error)),
            }
        }
    } else {
        let label = file_name(path);
        match read_import_text(path) {
            Ok(text) => add_file_jobs(&mut jobs, &label, &text),
            Err(error) => errors.push((label, error)),
        }
    }
    (jobs, errors)
}

/// Authenticates every job sequentially, with no store access.
///
/// Blocks on HTTP; the caller runs this on a worker thread with no host
/// lock held. Returns one [`JobAuthOutcome`] per job, in order.
pub fn authenticate_jobs(jobs: &[ImportJob], auth: &AuthClient) -> Vec<JobAuthOutcome> {
    jobs.iter()
        .map(|job| match run_job(job, auth) {
            Ok((profile, source)) => JobAuthOutcome::Ok {
                label: job.label.clone(),
                profile,
                source,
            },
            Err(error) => JobAuthOutcome::Failed {
                label: job.label.clone(),
                error,
            },
        })
        .collect()
}

/// Stores authenticated outcomes, returning the aggregate result.
///
/// Takes the store; the caller holds the host lock for this phase only.
pub fn store_authenticated(outcomes: &[JobAuthOutcome], store: &mut AccountStore) -> ImportResult {
    let mut result = ImportResult::default();
    for outcome in outcomes {
        match outcome {
            JobAuthOutcome::Failed { label, error } => {
                result.failures.push((label.clone(), error.clone()));
            }
            JobAuthOutcome::Ok {
                label,
                profile,
                source,
            } => {
                let account = build_account(profile, source);
                let duplicate = is_duplicate(store, &account);
                if let Err(error) = store.upsert(account.clone()) {
                    result.failures.push((label.clone(), error.to_string()));
                    continue;
                }
                if duplicate {
                    result.duplicates.push(label.clone());
                } else {
                    result.imported.push(account);
                }
            }
        }
    }
    result
}

/// Convenience wrapper: [`authenticate_jobs`] then [`store_authenticated`].
///
/// Blocks on HTTP while holding the store; callers that hold a host lock
/// should call the two phases separately instead.
pub fn run_import(jobs: &[ImportJob], store: &mut AccountStore, auth: &AuthClient) -> ImportResult {
    let outcomes = authenticate_jobs(jobs, auth);
    store_authenticated(&outcomes, store)
}

/// Adds one job for the record, or one job per token when the record holds
/// several (`CookiePopupScreen.addJobs`).
///
/// Unlike the mod — which keeps the whole record and re-extracts the token at
/// execution time — a single-token record stores the extracted token itself:
/// the record can be a wrapper (a `{"mcToken":"eyJ…"}` JSON export, a
/// `Bearer …` line), and the token auth path normalizes the job record, which
/// would not recover the token from the whole wrapper text.
fn add_jobs(out: &mut Vec<ImportJob>, label: &str, record: &str) {
    let tokens = extract_tokens(record);
    if tokens.len() > 1 {
        for (index, token) in tokens.iter().enumerate() {
            out.push(ImportJob {
                label: format!("{label} #{}", index + 1),
                record: token.clone(),
                import_type: detect_import_type(token),
            });
        }
        return;
    }
    if let [token] = tokens.as_slice() {
        out.push(ImportJob {
            label: label.to_owned(),
            record: token.clone(),
            import_type: detect_import_type(token),
        });
        return;
    }
    // No token: keep the whole record; run_job tries it as cookies first.
    out.push(ImportJob {
        label: label.to_owned(),
        record: record.to_owned(),
        import_type: detect_import_type(record),
    });
}

/// Splits one file's text into records and adds their jobs, numbering the
/// labels when the file holds several records (`importCookieFiles`).
fn add_file_jobs(jobs: &mut Vec<ImportJob>, label: &str, text: &str) {
    let records = split_records(text);
    for (index, record) in records.iter().enumerate() {
        let record_label = if records.len() == 1 {
            label.to_owned()
        } else {
            format!("{label} #{}", index + 1)
        };
        add_jobs(jobs, &record_label, record);
    }
}

/// Authenticates one job, returning the profile and the store `source`
/// label. Errors are token-free message strings for [`ImportResult::failures`].
///
/// Mirrors `CookiePopupScreen.startCreateSingleSource`: the cookie formats
/// are always tried first (`CookieParser.fromText`, then cookie auth), and
/// only a record that does not parse as cookies falls back to token auth
/// (`TokenImporter.importText`). The [`ImportType`] hint never routes
/// execution, so a misclassified record still imports.
fn run_job(job: &ImportJob, auth: &AuthClient) -> Result<(MinecraftProfile, &'static str), String> {
    if let Some(format) = cookie::detect_format(&job.record) {
        if let Ok(parsed) = parse_cookie_format(format, &job.record) {
            // Parsed as cookies: the cookie auth result is final, like the
            // mod reporting `createFromCookies` failures without a token
            // retry.
            let profile = auth
                .authenticate_cookies(&parsed)
                .map_err(|error| error.to_string())?;
            let source = cookie_source(format, &profile);
            return Ok((profile, source));
        }
        // Not parseable as cookies: fall through to the token fallback, like
        // the mod's `fromText` failure routing to `TokenImporter.importText`.
    }
    run_token_fallback(&job.record, auth)
}

/// The store `source` label for a cookie-path import: an MCA file is a
/// `token` import, a Localts file a refresh import, and Netscape/header
/// cookies a `cookie` import — `localts` whenever the flow produced a
/// refresh token. Matches the labels the old per-type arms produced.
fn cookie_source(format: CookieFormat, profile: &MinecraftProfile) -> &'static str {
    match format {
        CookieFormat::Mca => "token",
        CookieFormat::Localts => {
            if profile.refresh_token.is_some() {
                "localts"
            } else {
                "token"
            }
        }
        CookieFormat::Netscape | CookieFormat::CookieHeader => {
            if profile.refresh_token.is_some() {
                "localts"
            } else {
                "cookie"
            }
        }
    }
}

/// The `TokenImporter.importText` fallback: authenticate each extracted
/// token in turn, trying the next when one fails and reporting the last
/// error when none succeeds.
fn run_token_fallback(
    record: &str,
    auth: &AuthClient,
) -> Result<(MinecraftProfile, &'static str), String> {
    let tokens = extract_tokens(record);
    if tokens.is_empty() {
        return Err("unrecognized import format".to_owned());
    }
    let mut last_error = "unrecognized import format".to_owned();
    for token in &tokens {
        match authenticate_token_value(token, auth) {
            Ok(outcome) => return Ok(outcome),
            Err(error) => last_error = error,
        }
    }
    Err(last_error)
}

/// Authenticates one bare token value: a JWT-shaped value as a Minecraft
/// access token, anything else as a refresh token (`createAccountFromToken`).
fn authenticate_token_value(
    token: &str,
    auth: &AuthClient,
) -> Result<(MinecraftProfile, &'static str), String> {
    let token = normalize_token(token);
    if looks_like_mca_token(&token) {
        let profile = auth
            .authenticate_token(&token)
            .map_err(|error| error.to_string())?;
        return Ok((profile, "token"));
    }
    let profile = auth
        .refresh_profile(&token)
        .map_err(|error| error.to_string())?;
    let source = if profile.refresh_token.is_some() {
        "localts"
    } else {
        "token"
    };
    Ok((profile, source))
}

/// Parses one detected cookie format. An MCA token file is wrapped so
/// [`AuthClient::authenticate_cookies`] takes its access-token path.
fn parse_cookie_format(format: CookieFormat, record: &str) -> Result<ParsedCookies, String> {
    match format {
        CookieFormat::Netscape => cookie::parse_netscape(record),
        CookieFormat::CookieHeader => cookie::parse_cookie_header(record),
        CookieFormat::Localts => cookie::parse_localts(record),
        CookieFormat::Mca => {
            let token = cookie::try_extract_mca_token(record)
                .ok_or_else(|| "no Minecraft access token found".to_owned())?;
            Ok(ParsedCookies {
                access_token: token,
                ..ParsedCookies::default()
            })
        }
    }
}

/// Builds the store record for an authenticated profile. The id and
/// `added_at` stay blank: `AccountStore::upsert` fills them on insert.
fn build_account(profile: &MinecraftProfile, source: &str) -> StoredAccount {
    StoredAccount {
        id: String::new(),
        name: profile.name.clone(),
        uuid: profile.uuid.clone(),
        access_token: profile.access_token.clone(),
        refresh_token: profile.refresh_token.clone().unwrap_or_default(),
        source: source.to_owned(),
        added_at: String::new(),
        last_used_at: None,
    }
}

/// Whether the store already holds this account, using the same matching
/// rule as `AccountStore::upsert` (UUID first, then name case-insensitive;
/// offline accounts match by UUID only).
fn is_duplicate(store: &AccountStore, account: &StoredAccount) -> bool {
    let offline = account.is_offline();
    store.accounts().iter().any(|row| {
        same_uuid(&row.uuid, &account.uuid)
            || (!offline
                && !account.name.trim().is_empty()
                && row.name.eq_ignore_ascii_case(&account.name))
    })
}

/// Two spellings of the same profile UUID (with/without dashes, any case)
/// are the same account; a blank pair never matches. Mirrors `store.rs`.
fn same_uuid(left: &str, right: &str) -> bool {
    !left.trim().is_empty()
        && !right.trim().is_empty()
        && left
            .replace('-', "")
            .eq_ignore_ascii_case(&right.replace('-', ""))
}

/// The import files in a directory, sorted by path (`IAS.listImportFiles`).
fn list_import_files(dir: &Path) -> Vec<PathBuf> {
    let Ok(entries) = fs::read_dir(dir) else {
        return Vec::new();
    };
    let mut files: Vec<PathBuf> = entries
        .filter_map(|entry| entry.ok().map(|entry| entry.path()))
        .filter(|path| {
            path.is_file()
                && path
                    .file_name()
                    .is_some_and(|name| is_import_file(&name.to_string_lossy()))
        })
        .collect();
    files.sort();
    files
}

/// Reads an import file, rejecting non-regular files (FIFOs/devices) so a
/// bad path cannot block the import thread (`readImportText`). The bytes are
/// decoded with [`decode_bytes`] (`CookieParser.readText`/`decodeBytes`).
///
/// The size is checked from the metadata before the read, under the store's own
/// [`MAXIMUM_FILE_BYTES`] ceiling: a dropped-in file of unbounded size is refused
/// instead of being read into memory. The decoded text can hold up to two bytes
/// per character (UTF-16), so the ceiling bounds the read, not the decoded size.
fn read_import_text(path: &Path) -> Result<String, String> {
    let metadata = fs::metadata(path)
        .map_err(|error| format!("unable to read {}: {error}", path.display()))?;
    if !metadata.is_file() {
        return Err(format!("not a regular file: {}", path.display()));
    }
    if metadata.len() > MAXIMUM_FILE_BYTES {
        return Err(format!(
            "{} exceeds the {MAXIMUM_FILE_BYTES}-byte limit",
            path.display()
        ));
    }
    let bytes =
        fs::read(path).map_err(|error| format!("unable to read {}: {error}", path.display()))?;
    // The file can grow between the stat and the read; the ceiling holds on the
    // bytes actually in hand, not only on the size that was announced.
    if u64::try_from(bytes.len()).unwrap_or(u64::MAX) > MAXIMUM_FILE_BYTES {
        return Err(format!(
            "{} exceeds the {MAXIMUM_FILE_BYTES}-byte limit",
            path.display()
        ));
    }
    Ok(decode_bytes(&bytes))
}

/// Decodes import-file bytes to text. Port of `CookieParser.decodeBytes`:
/// a UTF-16LE/BE BOM (`FF FE` / `FE FF`) first, then a UTF-8 BOM (`EF BB BF`)
/// which is stripped, then a NUL-density heuristic for BOM-less UTF-16LE,
/// then UTF-8 with a windows-1252 fallback when the bytes are not valid
/// UTF-8.
///
/// Like the Java original, the UTF-16 arms decode the whole byte array, so a
/// BOM survives as a leading `\u{FEFF}`; `normalize_input` strips it during
/// parsing, exactly as the mod's `normalizeInput` does.
fn decode_bytes(bytes: &[u8]) -> String {
    if bytes.len() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE {
        return decode_utf16(bytes, true);
    }
    if bytes.len() >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF {
        return decode_utf16(bytes, false);
    }
    if bytes.len() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF {
        return String::from_utf8_lossy(&bytes[3..]).into_owned();
    }
    let probe = bytes.len().min(64);
    let nuls = bytes[..probe].iter().filter(|&&byte| byte == 0).count();
    if nuls > 8 {
        return decode_utf16(bytes, true);
    }
    let utf8 = String::from_utf8_lossy(bytes);
    if utf8.contains('\u{FFFD}') {
        return decode_windows_1252(bytes);
    }
    utf8.into_owned()
}

/// Decodes UTF-16 with Java's `new String(bytes, charset)` semantics:
/// malformed input (unpaired surrogates, a trailing odd byte) becomes
/// U+FFFD, and a BOM decodes to a leading `\u{FEFF}` because Java's
/// `UTF_16LE`/`UTF_16BE` charsets do not strip it.
fn decode_utf16(bytes: &[u8], little_endian: bool) -> String {
    let (chunks, remainder) = bytes.as_chunks::<2>();
    let units = chunks.iter().map(|pair| {
        if little_endian {
            u16::from_le_bytes(*pair)
        } else {
            u16::from_be_bytes(*pair)
        }
    });
    let mut text = String::with_capacity(bytes.len() / 2);
    for unit in char::decode_utf16(units) {
        text.push(unit.unwrap_or(char::REPLACEMENT_CHARACTER));
    }
    if !remainder.is_empty() {
        // A trailing odd byte is malformed input: U+FFFD, like Java.
        text.push(char::REPLACEMENT_CHARACTER);
    }
    text
}

/// Decodes windows-1252 (Java's `windows-1252` charset): ASCII and the
/// Latin-1 range map directly, `0x80..=0x9F` use the Windows table, and the
/// five unassigned bytes decode to U+FFFD like Java's replacement action.
fn decode_windows_1252(bytes: &[u8]) -> String {
    /// The `0x80..=0x9F` row of the windows-1252 table; `None` marks the
    /// bytes Java leaves unmapped (decoded as U+FFFD).
    const HIGH: [Option<char>; 32] = [
        Some('\u{20AC}'),
        None,
        Some('\u{201A}'),
        Some('\u{0192}'),
        Some('\u{201E}'),
        Some('\u{2026}'),
        Some('\u{2020}'),
        Some('\u{2021}'),
        Some('\u{02C6}'),
        Some('\u{2030}'),
        Some('\u{0160}'),
        Some('\u{2039}'),
        Some('\u{0152}'),
        None,
        Some('\u{017D}'),
        None,
        None,
        Some('\u{2018}'),
        Some('\u{2019}'),
        Some('\u{201C}'),
        Some('\u{201D}'),
        Some('\u{2022}'),
        Some('\u{2013}'),
        Some('\u{2014}'),
        Some('\u{02DC}'),
        Some('\u{2122}'),
        Some('\u{0161}'),
        Some('\u{203A}'),
        Some('\u{0153}'),
        None,
        Some('\u{017E}'),
        Some('\u{0178}'),
    ];
    bytes
        .iter()
        .map(|&byte| match byte {
            0x80..=0x9F => HIGH[usize::from(byte - 0x80)].unwrap_or(char::REPLACEMENT_CHARACTER),
            _ => char::from(byte),
        })
        .collect()
}

/// The file name as a label, falling back to the whole path.
fn file_name(path: &Path) -> String {
    path.file_name()
        .map(|name| name.to_string_lossy().into_owned())
        .unwrap_or_else(|| path.to_string_lossy().into_owned())
}

#[cfg(test)]
mod tests;
