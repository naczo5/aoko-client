//! The named-config store the host writes through.
//!
//! Every filesystem call goes to [`aoko_platform::ProfileStore`], which owns the atomic swap,
//! the legacy migration and the classified errors. Nothing here opens a file itself: a second
//! writer of the same directory is how a profile gets truncated.
//!
//! The *auto-save* slot (`config.json`, [`AUTO_SAVE_CONFIG_NAME`]) is the one file this module
//! must never be confused with — it is [`crate::host::auto_save::AutoSaver`]'s, and
//! [`is_reserved_config_name`] is what keeps a named save off it.

use std::path::PathBuf;

use aoko_platform::{PlatformError, ProfileStore};
use aoko_protocol::profile::AUTO_SAVE_CONFIG_NAME;

use crate::host::auto_save::AutoSaver;
use crate::ipc::errors::CommandError;
use crate::ipc::ConfigsDto;

/// The refusal for a named config that would land on the auto-save slot's file.
///
/// `config.json` is [`crate::host::auto_save::AutoSaver`]'s, and it is deliberately absent from
/// [`Configs::list`]. A named config saved as `config` therefore overwrote the slot — the
/// settings the app adopts at startup — while the name itself stayed invisible in the
/// picker, so the save looked like it had vanished and the next launch loaded the wrong
/// document.
pub const RESERVED_CONFIG_NAME_MESSAGE: &str =
    "'config' is the name of the auto-save slot, so it cannot be used for a saved config; pick \
     another name";

/// Whether a name belongs to the auto-save slot, matched case-insensitively.
///
/// The file system the shipped host targets is case-insensitive, so `Config` and `CONFIG`
/// are the same file as `config`. The text is trimmed first: a caller that has not sanitised
/// the name yet (`Configs::write` is the last line of defence, not the first) still gets the
/// same answer.
#[must_use]
pub fn is_reserved_config_name(name: &str) -> bool {
    name.trim().eq_ignore_ascii_case(AUTO_SAVE_CONFIG_NAME)
}

/// The refusal for a typed name a config already owns, asked for by a create-only save.
///
/// The message names the *sanitised* target rather than what was typed, because the target is
/// what gets replaced: a typed `my/config` over an existing `my_config` has to say `my_config`.
pub fn config_exists(name: &str) -> CommandError {
    CommandError::new(
        CommandError::EXISTS,
        format!("a config named '{name}' already exists; confirm the overwrite to replace it"),
    )
}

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
    /// what the GPUI shell's `Shell::from_system` did with `Profiles::store_error`.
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
    ///
    /// A listing that fails is surfaced, not defaulted to an empty list: the card shows why
    /// the names are missing. A store that never opened keeps its own reason, which is the
    /// more specific of the two sentences.
    #[must_use]
    pub fn status(&self) -> ConfigsDto {
        let (names, list_error) = match self.list() {
            Ok(names) => (names, None),
            Err(error) => (Vec::new(), Some(error.message)),
        };
        ConfigsDto {
            supported: self.store.is_some(),
            names,
            directory: self.directory().map(|path| path.display().to_string()),
            error: self.error.clone().or(list_error),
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

    /// Whether a config's file is already there, resolved the way a write resolves it.
    ///
    /// The store sanitises the name and asks `File.Exists` on the sanitised path, so this is
    /// the same question `write_profile` would silently answer by replacing the file — which
    /// is why a create-only save asks it first. A store that never opened has no file to
    /// collide with; its write refuses with [`CommandError::UNAVAILABLE`] either way.
    #[must_use]
    pub fn exists(&self, name: &str) -> bool {
        self.store
            .as_ref()
            .is_some_and(|store| store.profile_exists(name))
    }

    /// Writes one config's document, atomically.
    ///
    /// # Errors
    /// As [`Self::list`], plus a refusal for an unsanitised name or for the auto-save slot's
    /// own name ([`RESERVED_CONFIG_NAME_MESSAGE`]).
    pub fn write(&self, name: &str, json: &str) -> Result<(), CommandError> {
        if is_reserved_config_name(name) {
            return Err(CommandError::invalid(RESERVED_CONFIG_NAME_MESSAGE));
        }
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

    /// The auto-save slot's name is refused by the store itself, so no caller can clobber it.
    ///
    /// Deterministic and thread-free on purpose: the collision is the store's rule, and the
    /// auto-save writer's own writes go straight through [`ProfileStore`], so this cannot race
    /// the writer the host starts.
    #[test]
    fn the_store_refuses_the_auto_save_slots_own_name() {
        let (_root, configs) = store();
        for name in [AUTO_SAVE_CONFIG_NAME, "Config", "CONFIG"] {
            let error = configs
                .write(name, &to_profile_json(&Profile::default()))
                .expect_err("reserved");
            assert_eq!(error.code, CommandError::INVALID, "{name}");
            assert_eq!(error.message, RESERVED_CONFIG_NAME_MESSAGE, "{name}");
        }
        assert!(configs.list().expect("list").is_empty());
        assert!(is_reserved_config_name(" cOnFiG "));
        assert!(!is_reserved_config_name("Config 2"));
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
    fn the_status_row_surfaces_a_store_it_could_not_open() {
        let configs = Configs::unavailable("no app-data directory");
        let status = configs.status();
        assert!(!status.supported);
        assert!(status.names.is_empty());
        assert!(status
            .error
            .as_deref()
            .is_some_and(|error| error.contains("no app-data directory")));
    }

    #[test]
    fn the_status_row_surfaces_a_listing_that_failed() {
        // The store "opened", but the profiles path is a regular file, so the listing itself
        // fails: the row must say so rather than present a quietly empty list.
        let root = tempfile::tempdir().expect("a scratch root");
        std::fs::create_dir_all(root.path().join("Aoko")).expect("the parent");
        std::fs::write(root.path().join("Aoko").join("profiles"), "not a directory")
            .expect("a file where the directory belongs");
        let configs = Configs::at(ProfileStore::new(root.path()));

        let status = configs.status();
        assert!(status.supported, "the store itself opened");
        assert!(status.names.is_empty());
        assert!(status.error.is_some(), "the listing failure is surfaced");
    }
}
