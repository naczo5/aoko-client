//! The named-config surface: the picker's four commands and the documents they write.
//!
//! Split out of [`crate::host::ops`] to keep one domain per file: `ops` is the switches, the
//! settings patches and the keybinds, and this is the store — list, load, save, delete, reveal,
//! plus the two shapes a save writes (`Core::live_document` and its named twin).
//!
//! Everything here goes through [`Configs`](crate::host::profiles::Configs), which owns the
//! reserved-name refusal and the [`aoko_platform::ProfileStore`] behind it. The auto-save writer
//! is [`crate::host::auto_save::AutoSaver`]; `Core::persist_auto` only hands it a document,
//! and [`Core::flush_live_profile`] is the close path that makes it land before the process goes.

use aoko_platform::open_path;
use aoko_protocol::profile::{load_profile, to_profile_json};
use serde_json::Value;

use crate::host::core::Core;
use crate::ipc::errors::CommandError;

impl Core {
    /// The named configs on disk.
    ///
    /// # Errors
    /// The store's refusal when there is no directory or it cannot be read.
    pub fn list_configs(&self) -> Result<Vec<String>, CommandError> {
        self.configs().list()
    }

    /// Loads a named config into the controller.
    ///
    /// The document goes in through `Runtime::apply_profile`, the replace semantics a config
    /// load has: the switches are reseeded from the file, so a config whose switches differ from
    /// the running ones starts or stops the loop bundle it describes. A settings patch takes
    /// `Runtime::patch_profile` instead, because an edit must leave the switches alone.
    ///
    /// # Errors
    /// A miss for a name that is not on disk, or a document that will not parse.
    pub fn load_config(&mut self, name: &str) -> Result<Value, CommandError> {
        let document = self.configs().read(name)?;
        let loaded = load_profile(&document);
        let Some(profile) = loaded.profile else {
            return Err(CommandError::invalid(format!(
                "'{name}' is not a profile document"
            )));
        };
        if !loaded.problems.is_empty() {
            tracing::warn!(
                config = name,
                problems = loaded.problems.len(),
                "a config loaded with fields this build did not decode"
            );
        }
        self.runtime_mut().apply_profile(profile);
        self.persist_auto();
        Ok(self.profile_json())
    }

    /// Saves the current settings under a name, returning the sanitised name.
    ///
    /// `overwrite` is the two meanings a save has in the card. `false` is a name typed into the
    /// name box: create-only, so a name the store already owns — matched on the sanitised stem,
    /// which is what catches a typed `my/config` against an existing `my_config` — is refused
    /// with [`CommandError::EXISTS`] instead of replacing a file nobody picked from the list.
    /// `true` is the user's second answer to that refusal, and also the empty name box, where
    /// the save is explicitly over the config the picker holds selected.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for a name that sanitises to nothing or to
    /// [`crate::host::profiles::RESERVED_CONFIG_NAME_MESSAGE`]'s reserved stem,
    /// [`CommandError::EXISTS`] for a taken name when `overwrite` is false, else the store's
    /// error.
    pub fn save_config(&mut self, name: &str, overwrite: bool) -> Result<String, CommandError> {
        let sanitised = aoko_protocol::profile::sanitize_config_name(Some(name));
        if sanitised.is_empty() {
            return Err(CommandError::invalid("a config needs a name"));
        }
        if crate::host::profiles::is_reserved_config_name(&sanitised) {
            return Err(CommandError::invalid(
                crate::host::profiles::RESERVED_CONFIG_NAME_MESSAGE,
            ));
        }
        if !overwrite && self.configs().exists(&sanitised) {
            return Err(crate::host::profiles::config_exists(&sanitised));
        }
        let document = self.saveable_document(&sanitised);
        self.configs().write(&sanitised, &document)?;
        Ok(sanitised)
    }

    /// Deletes a named config and returns the remaining names.
    ///
    /// # Errors
    /// A miss for a name that is not on disk, else the store's error.
    pub fn delete_config(&mut self, name: &str) -> Result<Vec<String>, CommandError> {
        self.configs().delete(name)?;
        self.configs().list()
    }

    /// Reveals the config directory in the OS file manager.
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when the platform cannot open a path, or there is no
    /// directory to open.
    pub fn open_configs_folder(&self) -> Result<(), CommandError> {
        if !self.runtime().controller().capabilities().open_path {
            return Err(CommandError::unavailable(
                "this session has no file manager to open the folder with",
            ));
        }
        let directory = self
            .configs()
            .directory()
            .ok_or_else(|| CommandError::unavailable("there is no config directory"))?;
        open_path(&directory).map_err(|error| {
            CommandError::unavailable(format!("could not open {}: {error}", directory.display()))
        })
    }

    /// Writes the live profile to the auto-save slot before returning.
    ///
    /// `persist_auto` only queues, and a queued document is lost when the process goes
    /// away before the writer thread runs — which is exactly what a window close does. Every
    /// close path calls this first: the UI's own close button, the window's `CloseRequested`,
    /// and the run loop's `Exit`.
    ///
    /// The document is the same one the auto-save queue carries, so the flush and the
    /// background writer can never disagree about what "the live profile" means: live switches,
    /// live HUD layout, and an in-game HUD drag that never reached a save.
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when the store refuses the write. A host with no store has
    /// nothing to flush and answers `Ok`.
    pub fn flush_live_profile(&self) -> Result<(), CommandError> {
        let Some(saver) = self.saver() else {
            return Ok(());
        };
        saver.flush(self.live_document()).map_err(|error| {
            CommandError::unavailable(format!("the profile could not be written: {error}"))
        })
    }

    /// Queues the auto-save slot with the settings as they now stand.
    ///
    /// `AppController::profile_for_save` folds the live switch set into the working copy, so a
    /// module toggled on is in the file and a switch turned off is not resurrected on the next
    /// launch — the four-direction rule in `MIGRATION_ARCHITECTURE.md` note 27.
    pub(super) fn persist_auto(&self) {
        let Some(saver) = self.saver() else {
            return;
        };
        saver.queue(self.live_document());
    }

    /// The profile document a save writes: the live switches and HUD layout folded in.
    pub(super) fn live_document(&self) -> String {
        let working = self
            .runtime()
            .controller()
            .profile_for_save(&self.profile());
        to_profile_json(&working)
    }

    fn saveable_document(&self, name: &str) -> String {
        let mut profile = self
            .runtime()
            .controller()
            .profile_for_save(&self.profile());
        profile.name = name.to_owned();
        to_profile_json(&profile)
    }
}
