//! Tests for the import orchestration.
//!
//! `run_import`'s success path is not exercised here: `AuthClient` is a
//! concrete blocking HTTP client with no trait seam to mock, so testing it
//! would hit the network. The preparation logic and the pure helpers
//! (`build_account`, `is_duplicate`) are covered, plus `run_import`'s
//! failure aggregation and `run_job`'s routing, which need no HTTP because
//! an unparseable job — or an expired token — fails before any request.

use super::*;
use aoko_protocol::accounts::import::looks_like_import_token;
use tempfile::TempDir;

/// A JWT-shaped Minecraft access token (payload `{"sub":"1234","name":"Steve","exp":…}`).
const TOKEN_A: &str =
    "eyJhbGciOiJub25lIn0.eyJzdWIiOiIxMjM0IiwibmFtZSI6IlN0ZXZlIiwiZXhwIjoxNzkwOTE3NTA1fQ.sig";
/// A second JWT-shaped access token (payload `{"sub":"5678","name":"Alex"}`).
const TOKEN_B: &str = "eyJhbGciOiJub25lIn0.eyJzdWIiOiI1Njc4IiwibmFtZSI6IkFsZXgifQ.sig";
/// A Localts refresh token (`M.C…`, longer than 40 chars).
const REFRESH: &str = "M.Cabcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJ";
/// A Netscape cookie export line carrying the auth cookie.
const COOKIE: &str = "login.live.com\tFALSE\t/\tTRUE\t1999999999\t__Host-MSAAUTHP\tauth-value";
/// An expired JWT-shaped access token (payload `{"sub":"1234","exp":1000}`,
/// no Minecraft profile claims, so no cookie format detects it).
/// `authenticate_token` rejects it in the local expiry check, which lets the
/// `run_job` routing tests run without any HTTP request.
const EXPIRED_MCA: &str = "eyJhbGciOiJub25lIn0.eyJzdWIiOiIxMjM0IiwiZXhwIjoxMDAwfQ.sig";

// --- prepare_jobs_from_text ---------------------------------------------------

#[test]
fn single_token_text_is_one_access_token_job() {
    let jobs = prepare_jobs_from_text(TOKEN_A);
    assert_eq!(jobs.len(), 1, "one job: {jobs:?}");
    assert_eq!(jobs[0].label, "paste");
    assert_eq!(jobs[0].record, TOKEN_A);
    assert_eq!(jobs[0].import_type, ImportType::AccessToken);
}

#[test]
fn multi_line_text_splits_into_numbered_jobs() {
    let text = format!("{TOKEN_A}\n{TOKEN_B}");
    let jobs = prepare_jobs_from_text(&text);
    assert_eq!(jobs.len(), 2, "one job per token: {jobs:?}");
    assert_eq!(jobs[0].label, "paste #1");
    assert_eq!(jobs[0].record, TOKEN_A);
    assert_eq!(jobs[1].label, "paste #2");
    assert_eq!(jobs[1].record, TOKEN_B);
    assert!(jobs
        .iter()
        .all(|job| job.import_type == ImportType::AccessToken));
}

#[test]
fn cookie_text_is_one_cookie_job() {
    let jobs = prepare_jobs_from_text(COOKIE);
    assert_eq!(jobs.len(), 1, "one job: {jobs:?}");
    assert_eq!(jobs[0].label, "paste");
    assert_eq!(jobs[0].import_type, ImportType::Cookie);
    // No token extracted: the whole record is kept for the cookie-first auth.
    assert_eq!(jobs[0].record, COOKIE);
}

#[test]
fn mc_token_json_is_one_access_token_job() {
    let text = format!("{{\"mcToken\":\"{TOKEN_A}\"}}");
    let jobs = prepare_jobs_from_text(&text);
    assert_eq!(jobs.len(), 1, "one job: {jobs:?}");
    assert_eq!(jobs[0].import_type, ImportType::AccessToken);
    // The extracted token is stored, not the whole JSON wrapper: run_job
    // normalizes the record on the token path, which would not recover the
    // token from the wrapper text.
    assert_eq!(jobs[0].record, TOKEN_A);
}

#[test]
fn a_single_wrapped_token_job_stores_the_normalized_token() {
    let text = format!("Bearer {TOKEN_A}");
    let jobs = prepare_jobs_from_text(&text);
    assert_eq!(jobs.len(), 1, "one job: {jobs:?}");
    assert_eq!(jobs[0].record, TOKEN_A);
    assert_eq!(jobs[0].import_type, ImportType::AccessToken);

    let text = format!("user:{REFRESH}");
    let jobs = prepare_jobs_from_text(&text);
    assert_eq!(jobs.len(), 1, "one job: {jobs:?}");
    assert_eq!(jobs[0].record, REFRESH);
    assert_eq!(jobs[0].import_type, ImportType::RefreshToken);
}

#[test]
fn blank_text_yields_no_jobs() {
    assert!(prepare_jobs_from_text("").is_empty());
    assert!(prepare_jobs_from_text("   \n  ").is_empty());
}

// --- prepare_jobs_from_path ---------------------------------------------------

#[test]
fn a_single_file_yields_jobs_labeled_by_file_name() {
    let dir = TempDir::new().expect("scratch dir");
    let file = dir.path().join("single.txt");
    fs::write(&file, TOKEN_A).expect("write token file");

    let (jobs, errors) = prepare_jobs_from_path(&file);
    assert!(errors.is_empty(), "no read errors: {errors:?}");
    assert_eq!(jobs.len(), 1, "one job: {jobs:?}");
    assert_eq!(jobs[0].label, "single.txt");
    assert_eq!(jobs[0].record, TOKEN_A);
    assert_eq!(jobs[0].import_type, ImportType::AccessToken);
}

#[test]
fn a_folder_scans_only_import_files_sorted() {
    let dir = TempDir::new().expect("scratch dir");
    fs::write(dir.path().join("b.json"), TOKEN_B).expect("write b.json");
    fs::write(dir.path().join("a.txt"), TOKEN_A).expect("write a.txt");
    // Non-import files are ignored.
    fs::write(dir.path().join("README.txt"), TOKEN_A).expect("write README");
    fs::write(dir.path().join("notes.md"), TOKEN_A).expect("write notes.md");

    let (jobs, errors) = prepare_jobs_from_path(dir.path());
    assert!(errors.is_empty(), "no read errors: {errors:?}");
    let labels: Vec<&str> = jobs.iter().map(|job| job.label.as_str()).collect();
    assert_eq!(
        labels,
        ["a.txt", "b.json"],
        "sorted import files only: {labels:?}"
    );
}

#[test]
fn a_missing_file_is_a_read_error_not_a_job() {
    let dir = TempDir::new().expect("scratch dir");
    let missing = dir.path().join("missing.txt");
    let (jobs, errors) = prepare_jobs_from_path(&missing);
    assert!(jobs.is_empty(), "no jobs: {jobs:?}");
    assert_eq!(errors.len(), 1, "one read error: {errors:?}");
    assert_eq!(errors[0].0, "missing.txt");
}

/// The store's ceiling bounds import reads too: a file past it is refused from the
/// metadata, so nothing that large is ever read into memory.
#[test]
fn an_oversized_file_is_refused_before_it_is_read() {
    let dir = TempDir::new().expect("scratch dir");
    let file = dir.path().join("huge.txt");
    // Sparse: only the announced length matters to the check.
    let handle = fs::File::create(&file).expect("create huge file");
    handle
        .set_len(MAXIMUM_FILE_BYTES + 1)
        .expect("size the file");
    drop(handle);

    let (jobs, errors) = prepare_jobs_from_path(&file);
    assert!(jobs.is_empty(), "no jobs: {jobs:?}");
    assert_eq!(errors.len(), 1, "one read error: {errors:?}");
    assert!(
        errors[0].1.contains("exceeds the"),
        "the refusal names the ceiling: {:?}",
        errors[0]
    );
}

#[test]
fn a_multi_record_file_numbers_the_record_labels() {
    let dir = TempDir::new().expect("scratch dir");
    let file = dir.path().join("multi.txt");
    fs::write(&file, format!("{TOKEN_A}\n---\n{TOKEN_B}")).expect("write multi file");

    let (jobs, errors) = prepare_jobs_from_path(&file);
    assert!(errors.is_empty(), "no read errors: {errors:?}");
    let labels: Vec<&str> = jobs.iter().map(|job| job.label.as_str()).collect();
    assert_eq!(labels, ["multi.txt #1", "multi.txt #2"], "{labels:?}");
}

// --- run_import (failure path only; no HTTP) ----------------------------------

#[test]
fn run_import_aggregates_unparseable_jobs_as_failures() {
    let dir = TempDir::new().expect("scratch dir");
    let mut store = AccountStore::open(dir.path());
    let auth = AuthClient::new();
    let jobs = vec![ImportJob {
        label: "paste #1".to_owned(),
        record: "!!! not a token or cookie !!!".to_owned(),
        import_type: ImportType::Unknown,
    }];

    let result = run_import(&jobs, &mut store, &auth);
    assert!(result.imported.is_empty(), "nothing imported: {result:?}");
    assert!(result.duplicates.is_empty(), "no duplicates: {result:?}");
    assert_eq!(result.failures.len(), 1, "one failure: {result:?}");
    assert_eq!(result.failures[0].0, "paste #1");
    assert!(!result.failures[0].1.is_empty(), "a reason is recorded");
    assert!(store.accounts().is_empty(), "the store is untouched");
}

// --- run_job routing (CookiePopupScreen.startCreateSingleSource) ---------------
// These run without HTTP: EXPIRED_MCA fails the local expiry check and the
// garbage record yields no tokens, so both fail before any request.

#[test]
fn run_job_routes_by_the_record_not_the_type_hint() {
    let auth = AuthClient::new();
    // Every hint — including deliberately wrong ones — must route the same
    // way: no cookie format detects EXPIRED_MCA, so the token fallback runs
    // and authenticate_token rejects the expired JWT locally. Routing on the
    // hint (the old behavior) would either fail with a cookie-format error or
    // attempt a refresh-token HTTP exchange.
    for import_type in [
        ImportType::Cookie,
        ImportType::AccessToken,
        ImportType::RefreshToken,
        ImportType::Unknown,
    ] {
        let job = ImportJob {
            label: "paste".to_owned(),
            record: EXPIRED_MCA.to_owned(),
            import_type,
        };
        let error = run_job(&job, &auth).expect_err("an expired token cannot authenticate");
        assert_eq!(
            error, "the token has expired",
            "type hint {import_type:?} must not route execution"
        );
    }
}

#[test]
fn run_job_unparseable_record_reports_the_mods_unrecognized_format() {
    let auth = AuthClient::new();
    // A wrong AccessToken hint must not send this to the token endpoint;
    // cookie detection finds nothing and the token fallback extracts no
    // token, failing locally with the mod's "Unrecognized import format."
    let job = ImportJob {
        label: "paste".to_owned(),
        record: "!!! not a token or cookie !!!".to_owned(),
        import_type: ImportType::AccessToken,
    };
    let error = run_job(&job, &auth).expect_err("an unparseable record cannot authenticate");
    assert_eq!(error, "unrecognized import format");
}

// --- ImportJob Debug redaction --------------------------------------------------

#[test]
fn import_job_debug_redacts_the_record() {
    let job = ImportJob {
        label: "paste #1".to_owned(),
        record: format!("{{\"mcToken\":\"{TOKEN_A}\"}}"),
        import_type: ImportType::AccessToken,
    };
    let debug = format!("{job:?}");
    assert!(!debug.contains(TOKEN_A), "record leaked: {debug}");
    assert!(!debug.contains("mcToken"), "record leaked: {debug}");
    assert!(!debug.contains("eyJ"), "record leaked: {debug}");
    assert!(debug.contains("paste #1"), "label missing: {debug}");
    assert!(debug.contains("AccessToken"), "type missing: {debug}");
    assert!(
        debug.contains(&job.record.len().to_string()),
        "record length missing: {debug}"
    );
}

// --- decode_bytes (CookieParser.decodeBytes) ------------------------------------

/// Encodes `text` as UTF-16 units in the given byte order.
fn utf16_bytes(text: &str, little_endian: bool) -> Vec<u8> {
    text.encode_utf16()
        .flat_map(|unit| {
            if little_endian {
                unit.to_le_bytes()
            } else {
                unit.to_be_bytes()
            }
        })
        .collect()
}

#[test]
fn decode_bytes_passes_plain_utf8_through() {
    assert_eq!(decode_bytes(TOKEN_A.as_bytes()), TOKEN_A);
    assert_eq!(decode_bytes("héllo".as_bytes()), "héllo");
    assert_eq!(decode_bytes(b""), "");
}

#[test]
fn decode_bytes_strips_the_utf8_bom() {
    let mut bytes = vec![0xEF, 0xBB, 0xBF];
    bytes.extend_from_slice(TOKEN_A.as_bytes());
    assert_eq!(decode_bytes(&bytes), TOKEN_A);
}

#[test]
fn decode_bytes_decodes_utf16_boms() {
    // Java decodes the whole array, so the BOM survives as a leading
    // \u{FEFF}; normalize_input strips it during parsing, as the mod does.
    let mut little_endian = vec![0xFF, 0xFE];
    little_endian.extend_from_slice(&utf16_bytes(TOKEN_A, true));
    assert_eq!(decode_bytes(&little_endian), format!("\u{FEFF}{TOKEN_A}"));

    let mut big_endian = vec![0xFE, 0xFF];
    big_endian.extend_from_slice(&utf16_bytes(TOKEN_A, false));
    assert_eq!(decode_bytes(&big_endian), format!("\u{FEFF}{TOKEN_A}"));
}

#[test]
fn decode_bytes_detects_bomless_utf16_by_nul_density() {
    // ASCII text as UTF-16LE without a BOM: every second byte is NUL, far
    // over the mod's eight-NUL threshold in the first 64 bytes.
    let bytes = utf16_bytes(TOKEN_A, true);
    assert_eq!(decode_bytes(&bytes), TOKEN_A);
    // Plain ASCII has no NULs and stays on the UTF-8 path.
    assert_eq!(decode_bytes(TOKEN_A.as_bytes()), TOKEN_A);
}

#[test]
fn decode_bytes_falls_back_to_windows_1252_for_invalid_utf8() {
    // 0x93/0x94 are windows-1252 curly quotes and invalid UTF-8 on their own.
    let bytes = [b'a', 0x93, b'b', 0x94];
    assert_eq!(decode_bytes(&bytes), "a\u{201C}b\u{201D}");
    // 0x80 is the euro sign; the unassigned 0x81 decodes to U+FFFD.
    assert_eq!(decode_bytes(&[0x80, 0x81]), "\u{20AC}\u{FFFD}");
}

#[test]
fn decode_utf16_replaces_malformed_units() {
    // A trailing odd byte and an unpaired surrogate become U+FFFD, like
    // Java's decoder.
    let mut bytes = utf16_bytes("ab", true);
    bytes.push(b'x');
    assert_eq!(decode_utf16(&bytes, true), "ab\u{FFFD}");
    let unpaired = [0x00, 0xD8, b'a', 0x00]; // high surrogate, then 'a'
    assert_eq!(decode_utf16(&unpaired, true), "\u{FFFD}a");
}

#[test]
fn a_utf16_import_file_yields_the_same_jobs_as_utf8() {
    let dir = TempDir::new().expect("scratch dir");
    let mut bom_le = vec![0xFF, 0xFE];
    bom_le.extend_from_slice(&utf16_bytes(TOKEN_A, true));
    let mut bom_be = vec![0xFE, 0xFF];
    bom_be.extend_from_slice(&utf16_bytes(TOKEN_A, false));
    let cases: [(&str, Vec<u8>); 4] = [
        ("utf8.txt", TOKEN_A.as_bytes().to_vec()),
        (
            "utf8-bom.txt",
            [vec![0xEF, 0xBB, 0xBF], TOKEN_A.as_bytes().to_vec()].concat(),
        ),
        ("utf16le.txt", bom_le),
        ("utf16be.txt", bom_be),
    ];
    for (name, bytes) in &cases {
        let file = dir.path().join(name);
        fs::write(&file, bytes).expect("write import file");
        let (jobs, errors) = prepare_jobs_from_path(&file);
        assert!(errors.is_empty(), "no read errors for {name}: {errors:?}");
        assert_eq!(jobs.len(), 1, "one job for {name}: {jobs:?}");
        assert_eq!(jobs[0].record, TOKEN_A, "record for {name}");
        assert_eq!(
            jobs[0].import_type,
            ImportType::AccessToken,
            "type for {name}"
        );
        assert_eq!(jobs[0].label, *name, "label for {name}");
    }

    // BOM-less UTF-16LE is caught by the NUL-density heuristic.
    let file = dir.path().join("utf16le-bomless.txt");
    fs::write(&file, utf16_bytes(TOKEN_A, true)).expect("write import file");
    let (jobs, errors) = prepare_jobs_from_path(&file);
    assert!(errors.is_empty(), "no read errors: {errors:?}");
    assert_eq!(jobs.len(), 1, "one job: {jobs:?}");
    assert_eq!(jobs[0].record, TOKEN_A);
}

// --- pure helpers -------------------------------------------------------------

#[test]
fn build_account_leaves_id_and_stamp_blank_for_upsert() {
    let profile = MinecraftProfile {
        name: "Steve".to_owned(),
        uuid: "b50ad385829d3141a2167e7d7539ba7f".to_owned(),
        access_token: "access".to_owned(),
        refresh_token: Some("refresh".to_owned()),
    };
    let account = build_account(&profile, "localts");
    assert_eq!(account.name, "Steve");
    assert_eq!(account.uuid, "b50ad385829d3141a2167e7d7539ba7f");
    assert_eq!(account.access_token, "access");
    assert_eq!(account.refresh_token, "refresh");
    assert_eq!(account.source, "localts");
    assert!(account.id.is_empty(), "upsert fills the id");
    assert!(account.added_at.is_empty(), "upsert stamps added_at");
    assert_eq!(account.last_used_at, None);
}

#[test]
fn is_duplicate_matches_the_upsert_rule() {
    let dir = TempDir::new().expect("scratch dir");
    let mut store = AccountStore::open(dir.path());
    let existing = build_account(
        &MinecraftProfile {
            name: "Steve".to_owned(),
            uuid: "b50ad385-829d-3141-a216-7e7d7539ba7f".to_owned(),
            access_token: "access".to_owned(),
            refresh_token: None,
        },
        "token",
    );
    store.upsert(existing).expect("seed the store");

    // Same UUID without dashes matches.
    let same_uuid_dashed = build_account(
        &MinecraftProfile {
            name: "Other".to_owned(),
            uuid: "b50ad385829d3141a2167e7d7539ba7f".to_owned(),
            access_token: "access".to_owned(),
            refresh_token: None,
        },
        "token",
    );
    assert!(is_duplicate(&store, &same_uuid_dashed), "uuid match");

    // Same name, different case, matches.
    let same_name = build_account(
        &MinecraftProfile {
            name: "steve".to_owned(),
            uuid: "ffffffff-ffff-ffff-ffff-ffffffffffff".to_owned(),
            access_token: "access".to_owned(),
            refresh_token: None,
        },
        "token",
    );
    assert!(is_duplicate(&store, &same_name), "name match");

    // A different account does not match.
    let other = build_account(
        &MinecraftProfile {
            name: "Alex".to_owned(),
            uuid: "ffffffff-ffff-ffff-ffff-ffffffffffff".to_owned(),
            access_token: "access".to_owned(),
            refresh_token: None,
        },
        "token",
    );
    assert!(!is_duplicate(&store, &other), "no match");
}

// --- stand-in record helpers ----------------------------------------------------

#[test]
fn split_records_splits_on_source_dash_and_netscape_headers() {
    // A single blob stays whole.
    assert_eq!(split_records(TOKEN_A), vec![TOKEN_A.to_owned()]);
    assert!(split_records("").is_empty());

    // `Source:` metadata blocks.
    let by_source = format!("Source: one\n{TOKEN_A}\nSource: two\n{TOKEN_B}");
    assert_eq!(split_records(&by_source).len(), 2, "source split");

    // `---` separator lines.
    let by_dash = format!("{TOKEN_A}\n---\n{TOKEN_B}");
    assert_eq!(
        split_records(&by_dash),
        vec![TOKEN_A.to_owned(), TOKEN_B.to_owned()]
    );

    // Repeated Netscape headers.
    let by_netscape =
        format!("# Netscape HTTP Cookie File\n{COOKIE}\n# Netscape HTTP Cookie File\n{COOKIE}");
    assert_eq!(split_records(&by_netscape).len(), 2, "netscape split");
}

#[test]
fn extract_tokens_reads_mc_token_json_then_lines() {
    // mcToken JSON fields win.
    let json = format!("{{\"mcToken\":\"{TOKEN_A}\"}}");
    assert_eq!(extract_tokens(&json), vec![TOKEN_A.to_owned()]);

    // One candidate per non-blank line, deduplicated.
    let lines = format!("{TOKEN_A}\n{TOKEN_B}\n{TOKEN_A}");
    assert_eq!(
        extract_tokens(&lines),
        vec![TOKEN_A.to_owned(), TOKEN_B.to_owned()]
    );

    // Cookie TSV rows and headers are not tokens.
    assert!(extract_tokens(COOKIE).is_empty());
    assert!(extract_tokens("# Netscape HTTP Cookie File").is_empty());
}

#[test]
fn detect_import_type_classifies_records() {
    assert_eq!(detect_import_type(COOKIE), ImportType::Cookie);
    assert_eq!(detect_import_type(TOKEN_A), ImportType::AccessToken);
    assert_eq!(detect_import_type(REFRESH), ImportType::RefreshToken);
    assert_eq!(detect_import_type("!!! garbage !!!"), ImportType::Unknown);
}

#[test]
fn normalize_token_strips_wrappers_and_prefixes() {
    assert_eq!(normalize_token(&format!("Bearer {TOKEN_A}")), TOKEN_A);
    assert_eq!(normalize_token(&format!("MCToken {TOKEN_A}")), TOKEN_A);
    assert_eq!(normalize_token(&format!("\"{TOKEN_A}\"")), TOKEN_A);
    assert_eq!(normalize_token(&format!("user:{REFRESH}")), REFRESH);
    assert_eq!(normalize_token(TOKEN_A), TOKEN_A);
}

#[test]
fn looks_like_import_token_accepts_tokens_rejects_cookie_rows() {
    assert!(looks_like_import_token(TOKEN_A));
    assert!(looks_like_import_token(REFRESH));
    assert!(!looks_like_import_token(COOKIE), "tab-separated row");
    assert!(!looks_like_import_token("# comment"));
    assert!(!looks_like_import_token(""));
}

#[test]
fn is_import_file_matches_the_extensions_and_skips_readme() {
    for name in ["a.txt", "a.json", "a.cookies", "a.cookie", "A.TXT"] {
        assert!(is_import_file(name), "{name} is an import file");
    }
    for name in ["README.txt", "readme.txt", "notes.md", "a.exe", "noext"] {
        assert!(!is_import_file(name), "{name} is not");
    }
}
