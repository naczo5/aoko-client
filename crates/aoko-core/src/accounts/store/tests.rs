use super::*;
use aoko_protocol::accounts::offline::SOURCE_NAME as OFFLINE_SOURCE;
use tempfile::TempDir;

/// A store over a fresh scratch directory, plus the directory itself.
fn store() -> (TempDir, AccountStore) {
    let dir = tempfile::tempdir().expect("a scratch directory");
    let store = AccountStore::open(dir.path());
    (dir, store)
}

/// One account row with the given identity; tokens and stamps filled in.
fn account(id: &str, name: &str, uuid: &str, source: &str) -> StoredAccount {
    StoredAccount {
        id: id.to_owned(),
        name: name.to_owned(),
        uuid: uuid.to_owned(),
        access_token: "access".to_owned(),
        refresh_token: String::new(),
        source: source.to_owned(),
        added_at: "2024-01-02T03:04:05.0000000+00:00".to_owned(),
        last_used_at: None,
    }
}

/// The paths of every quarantined copy in the directory, sorted.
fn quarantined(dir: &Path) -> Vec<PathBuf> {
    let mut copies: Vec<PathBuf> = fs::read_dir(dir)
        .expect("list directory")
        .map(|entry| entry.expect("entry").path())
        .filter(|path| {
            path.file_name()
                .is_some_and(|name| name.to_string_lossy().contains(QUARANTINE_MARKER))
        })
        .collect();
    copies.sort();
    copies
}

/// Every sibling temporary a save wrote before the rename: `<file>.tmp-<id>`.
fn temporaries(dir: &Path) -> Vec<PathBuf> {
    fs::read_dir(dir)
        .expect("list directory")
        .map(|entry| entry.expect("entry").path())
        .filter(|path| {
            path.file_name()
                .is_some_and(|name| name.to_string_lossy().contains(TEMP_SUFFIX))
        })
        .collect()
}

#[test]
fn an_empty_directory_opens_an_empty_store() {
    let (dir, store) = store();
    assert!(store.accounts().is_empty());
    assert_eq!(store.directory(), dir.path());
    assert!(!dir.path().join(ACCOUNTS_FILE_NAME).exists());
}

#[test]
fn a_saved_account_roundtrips_through_the_file() {
    let (dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "cookie"))
        .expect("save");

    let text = fs::read_to_string(dir.path().join(ACCOUNTS_FILE_NAME)).expect("read file");
    // camelCase and indented, the managed shape.
    assert!(text.contains("\"accessToken\""));
    assert!(text.contains("\n  {"));

    let reopened = AccountStore::open(dir.path());
    assert_eq!(reopened.accounts(), store.accounts());
    assert_eq!(reopened.accounts()[0].name, "Alice");
}

#[test]
fn upsert_matches_by_uuid_in_any_spelling() {
    let (_dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "aaaa-bbbb", "cookie"))
        .expect("save");
    // The same UUID undashed and in another case, under a new name.
    store
        .upsert(account("2", "Alicia", "AAAABBBB", "cookie"))
        .expect("save");

    assert_eq!(store.accounts().len(), 1);
    // The matched row keeps its local key and takes the new name.
    assert_eq!(store.accounts()[0].id, "1");
    assert_eq!(store.accounts()[0].name, "Alicia");
}

#[test]
fn upsert_matches_by_name_case_insensitively() {
    let (_dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "cookie"))
        .expect("save");
    // A different UUID but the same name in another case.
    store
        .upsert(account("2", "ALICE", "uuid-b", "token"))
        .expect("save");

    assert_eq!(store.accounts().len(), 1);
    assert_eq!(store.accounts()[0].id, "1");
    assert_eq!(store.accounts()[0].uuid, "uuid-b");
}

#[test]
fn an_offline_account_matches_by_uuid_only() {
    let (_dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "localts"))
        .expect("save");
    // The same name as the saved Microsoft account, but offline: the name
    // arm is disabled, so this is a second row, not an overwrite.
    store
        .upsert(account("2", "Alice", "uuid-b", OFFLINE_SOURCE))
        .expect("save");
    assert_eq!(store.accounts().len(), 2);

    // The same offline UUID in another spelling updates the second row.
    store
        .upsert(account("3", "Alice", "UUID-B", OFFLINE_SOURCE))
        .expect("save");
    assert_eq!(store.accounts().len(), 2);
    assert_eq!(store.accounts()[1].id, "2");
}

#[test]
fn a_refresh_backed_row_is_not_downgraded_by_a_refresh_less_import() {
    let (_dir, mut store) = store();
    let mut saved = account("1", "Alice", "uuid-a", "localts");
    saved.refresh_token = "refresh".to_owned();
    store.upsert(saved).expect("save");

    // The same account re-imported via a source that issued no refresh
    // token keeps the refresh-backed source and token.
    store
        .upsert(account("2", "Alice", "uuid-a", "cookie"))
        .expect("save");

    assert_eq!(store.accounts().len(), 1);
    assert_eq!(store.accounts()[0].source, "localts");
    assert_eq!(store.accounts()[0].refresh_token, "refresh");
}

#[test]
fn remove_deletes_the_row_and_reports_a_missing_id() {
    let (dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "cookie"))
        .expect("save");
    store
        .upsert(account("2", "Bob", "uuid-b", "cookie"))
        .expect("save");

    assert!(store.remove("1").expect("remove"));
    assert_eq!(store.accounts().len(), 1);
    assert_eq!(store.accounts()[0].id, "2");
    // Unknown and empty ids remove nothing.
    assert!(!store.remove("1").expect("remove again"));
    assert!(!store.remove("").expect("remove empty"));

    let reopened = AccountStore::open(dir.path());
    assert_eq!(reopened.accounts().len(), 1);
}

#[test]
fn a_corrupt_file_is_quarantined_and_the_store_starts_empty() {
    let dir = tempfile::tempdir().expect("a scratch directory");
    let path = dir.path().join(ACCOUNTS_FILE_NAME);
    fs::write(&path, "this is not json {{{").expect("write corrupt file");

    let mut store = AccountStore::open(dir.path());
    assert!(store.accounts().is_empty());
    assert!(!path.exists(), "the corrupt file was renamed aside");
    assert_eq!(quarantined(dir.path()).len(), 1);

    // The store is usable immediately: the next save writes a fresh file.
    store
        .upsert(account("1", "Alice", "uuid-a", "cookie"))
        .expect("save");
    assert!(path.exists());
    assert_eq!(AccountStore::open(dir.path()).accounts().len(), 1);
}

#[test]
fn an_oversized_file_is_treated_as_corrupt() {
    let dir = tempfile::tempdir().expect("a scratch directory");
    let path = dir.path().join(ACCOUNTS_FILE_NAME);
    let bytes = vec![b' '; (MAXIMUM_FILE_BYTES + 1) as usize];
    fs::write(&path, bytes).expect("write oversized file");

    let store = AccountStore::open(dir.path());
    assert!(store.accounts().is_empty());
    assert_eq!(quarantined(dir.path()).len(), 1);
}

/// Two writes never share a temporary name, so a second save cannot rename a
/// half-written file another save owns.
#[test]
fn every_write_names_its_own_temporary() {
    let path = Path::new(ACCOUNTS_FILE_NAME);
    let first = temporary_path(path);
    let second = temporary_path(path);
    assert_ne!(first, second);
    for name in [first, second] {
        assert!(
            name.to_string_lossy().starts_with(ACCOUNTS_FILE_NAME),
            "{}",
            name.display()
        );
    }
}

#[test]
fn a_successful_save_leaves_no_temporary_behind() {
    let (dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "cookie"))
        .expect("save");

    assert!(dir.path().join(ACCOUNTS_FILE_NAME).exists());
    assert!(temporaries(dir.path()).is_empty());
}

#[test]
fn a_failed_save_keeps_the_old_file_and_cleans_the_temporary() {
    let dir = tempfile::tempdir().expect("a scratch directory");
    // A directory where the file belongs: the read is blocked and the
    // rename over it must fail.
    let path = dir.path().join(ACCOUNTS_FILE_NAME);
    fs::create_dir(&path).expect("a directory at the file path");

    let mut store = AccountStore::open(dir.path());
    let result = store.upsert(account("1", "Alice", "uuid-a", "cookie"));
    assert!(matches!(result, Err(StoreError::Io(_))));
    // The in-memory list was not adopted and no temporary was left behind.
    assert!(store.accounts().is_empty());
    assert!(path.is_dir());
    assert!(temporaries(dir.path()).is_empty());
}

#[test]
fn tokens_and_last_used_are_updated_by_id() {
    let (dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "localts"))
        .expect("save");

    store
        .update_tokens("1", "new-access", Some("new-refresh"))
        .expect("update tokens");
    store.mark_used("1").expect("mark used");

    let reopened = AccountStore::open(dir.path());
    let saved = &reopened.accounts()[0];
    assert_eq!(saved.access_token, "new-access");
    assert_eq!(saved.refresh_token, "new-refresh");
    assert!(saved.last_used_at.is_some());

    // A blank refresh token leaves the saved one alone.
    store
        .update_tokens("1", "newer-access", Some(" "))
        .expect("update tokens");
    assert_eq!(store.accounts()[0].refresh_token, "new-refresh");

    assert!(matches!(
        store.update_tokens("missing", "x", None),
        Err(StoreError::NotFound(_))
    ));
    assert!(matches!(
        store.mark_used("missing"),
        Err(StoreError::NotFound(_))
    ));
}

#[test]
fn a_malformed_row_is_skipped_without_quarantining_the_file() {
    let dir = tempfile::tempdir().expect("a scratch directory");
    let path = dir.path().join(ACCOUNTS_FILE_NAME);
    let valid =
        serde_json::to_string(&account("1", "Alice", "uuid-a", "cookie")).expect("serialize");
    // One good row between three malformed ones: a string, a number and an
    // object whose field types are wrong.
    let json = format!("[\"junk\", {valid}, 42, {{\"id\": 123}}]");
    fs::write(&path, json).expect("write mixed file");

    let store = AccountStore::open(dir.path());
    assert_eq!(store.accounts().len(), 1, "the valid row still loads");
    assert_eq!(store.accounts()[0].name, "Alice");
    assert!(path.exists(), "the file is not quarantined");
    assert!(quarantined(dir.path()).is_empty());
}

#[test]
fn a_non_array_payload_is_quarantined() {
    let dir = tempfile::tempdir().expect("a scratch directory");
    let path = dir.path().join(ACCOUNTS_FILE_NAME);
    // Valid JSON, but the top level is an object, not an array of rows.
    fs::write(&path, "{\"accounts\": []}").expect("write object file");

    let store = AccountStore::open(dir.path());
    assert!(store.accounts().is_empty());
    assert!(!path.exists(), "the file was renamed aside");
    assert_eq!(quarantined(dir.path()).len(), 1);
}

#[test]
fn a_null_file_loads_as_an_empty_store() {
    let dir = tempfile::tempdir().expect("a scratch directory");
    let path = dir.path().join(ACCOUNTS_FILE_NAME);
    fs::write(&path, "null").expect("write null file");

    let store = AccountStore::open(dir.path());
    assert!(store.accounts().is_empty());
    assert!(path.exists(), "a null file is not corrupt");
    assert!(quarantined(dir.path()).is_empty());
}

#[cfg(unix)]
#[test]
fn the_store_file_is_created_owner_only() {
    use std::os::unix::fs::PermissionsExt;

    let (dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "localts"))
        .expect("save");

    let permissions = fs::metadata(dir.path().join(ACCOUNTS_FILE_NAME))
        .expect("metadata")
        .permissions();
    assert_eq!(
        permissions.mode() & 0o777,
        0o600,
        "the file holds refresh tokens and must be owner-only"
    );
}

#[test]
fn the_debug_form_redacts_the_accounts() {
    let (dir, mut store) = store();
    let mut saved = account("1", "Alice", "uuid-a", "localts");
    saved.access_token = "secret-access-token".to_owned();
    saved.refresh_token = "secret-refresh-token".to_owned();
    store.upsert(saved).expect("save");

    let debug = format!("{store:?}");
    assert!(debug.contains("AccountStore"), "{debug}");
    assert!(
        debug.contains("account_count: 1"),
        "the account count shows: {debug}"
    );
    assert!(
        debug.contains(&format!("{:?}", dir.path())),
        "the directory shows: {debug}"
    );
    for secret in [
        "secret-access-token",
        "secret-refresh-token",
        "Alice",
        "uuid-a",
    ] {
        assert!(!debug.contains(secret), "{secret} leaked into {debug}");
    }
}

#[test]
fn reload_picks_up_an_external_change_and_reports_corruption() {
    let (dir, mut store) = store();
    store
        .upsert(account("1", "Alice", "uuid-a", "cookie"))
        .expect("save");

    // Another process rewrites the file behind the store's back.
    let json =
        serde_json::to_string_pretty(&[account("2", "Bob", "uuid-b", "token")]).expect("serialize");
    fs::write(dir.path().join(ACCOUNTS_FILE_NAME), json).expect("external write");
    store.reload().expect("reload");
    assert_eq!(store.accounts().len(), 1);
    assert_eq!(store.accounts()[0].id, "2");

    // A corrupt file is quarantined, the store starts empty, and the
    // reload reports it.
    fs::write(dir.path().join(ACCOUNTS_FILE_NAME), "garbage").expect("corrupt the file");
    assert!(matches!(store.reload(), Err(StoreError::Parse(_))));
    assert!(store.accounts().is_empty());
    assert_eq!(quarantined(dir.path()).len(), 1);
}
