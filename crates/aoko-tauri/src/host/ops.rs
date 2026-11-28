//! The bodies behind the IPC commands.
//!
//! Each one is a few calls into `aoko-core`/`aoko-protocol` plus a decision about what to say
//! when the answer is no. Keeping them here rather than in `commands/` is what holds every
//! Tauri command under the playbook's 40-line limit: the command function is the type
//! conversion, this is the operation.

use aoko_core::runtime::KeyCapture;
use aoko_platform::open_path;
use aoko_protocol::module_catalog;
use aoko_protocol::palettes;
use aoko_protocol::profile::{apply_patch, load_profile, to_profile_json};
use serde_json::Value;

use crate::host::core::Core;
use crate::host::snapshot::{module_state, module_states};
use crate::ipc::bootstrap::KeybindsDto;
use crate::ipc::errors::CommandError;
use crate::ipc::state::StatsDto;
use crate::ipc::{ModuleStateDto, StateEventDto};

/// The largest virtual-key code a bind may hold.
///
/// `VK_LBUTTON` is `0x01` and the mouse pseudo-keys stop at `0x06`; the keyboard codes run to
/// `0xFE`. Anything outside `0`..=`0xFF` cannot be produced by the hook, so it is refused
/// rather than stored as a bind that could never fire.
const MAX_VK: i32 = 0xFF;

impl Core {
    /// Writes one module switch and returns its new state.
    ///
    /// The switch goes through `AokoRuntime::set_module_enabled`, which is the only path that
    /// also reconciles the loop supervisor and routes the HUD editor's modal mode.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an id the catalog does not carry.
    pub fn set_module_enabled(
        &mut self,
        id: &str,
        enabled: bool,
    ) -> Result<ModuleStateDto, CommandError> {
        module_state(self.runtime(), id)?;
        self.runtime_mut().set_module_enabled(id, enabled);
        self.persist_auto();
        module_state(self.runtime(), id)
    }

    /// Applies a partial profile document and returns the clamped result.
    ///
    /// The patch is merged and validated by `aoko_protocol::profile::apply_patch`, so the
    /// bounds a settings card enforces are the bounds a config file is loaded with.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] naming the keys the document does not carry, or the values it
    /// refused, when the patch is not usable.
    pub fn update_profile(&mut self, patch: &Value) -> Result<Value, CommandError> {
        let current = self.profile();
        let applied = apply_patch(&current, patch);
        let Some(profile) = applied.profile else {
            return Err(patch_refusal(&applied.unknown, &applied.problems));
        };
        self.runtime().controller().replace_profile(profile);
        self.persist_auto();
        Ok(self.profile_json())
    }

    /// Binds a module key.
    ///
    /// `vk == 0` clears the bind. A code another bind already holds is refused, which is the
    /// managed `InputHooks` rule in one place (`Profile::keybind_owner`).
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an unknown module, an out-of-range code, or a code that is
    /// already bound.
    pub fn set_module_keybind(
        &mut self,
        id: &str,
        vk: i32,
    ) -> Result<ModuleStateDto, CommandError> {
        let entry = catalog_entry(id)?;
        check_vk(vk)?;
        let target = format!("module:{}", entry.id);
        refuse_foreign_owner(&self.profile(), &target, vk)?;

        let mut keys = self.profile().module_keys;
        if vk == 0 {
            keys.remove(entry.id);
        } else {
            keys.insert(entry.id.to_owned(), vk);
        }
        let patch = serde_json::json!({ "moduleKeys": keys });
        self.update_profile(&patch)?;
        module_state(self.runtime(), entry.id)
    }

    /// Binds one of the two action keys, or the panic key.
    ///
    /// Panic is a catalog entry with no stored boolean, so its bind is written through the
    /// same `moduleKeys` table the hook reads (`Profile.ModuleKeys["panic"]`).
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an unknown action, an out-of-range code, or a code that is
    /// already bound.
    pub fn set_action_keybind(&mut self, action: &str, vk: i32) -> Result<KeybindsDto, CommandError> {
        let field = action_field(action)?;
        check_vk(vk)?;
        let target = format!("action:{}", action_name(action));
        refuse_foreign_owner(&self.profile(), &target, vk)?;

        let mut patch = serde_json::Map::new();
        patch.insert(field.to_owned(), serde_json::json!(vk));
        self.update_profile(&Value::Object(patch))?;
        Ok(self.keybinds())
    }

    /// Arms a capture for the next key or mouse button.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] when the target is neither a catalog module nor a known action.
    pub fn start_capture(&mut self, target: &str) -> Result<Option<String>, CommandError> {
        let request = capture_request(target)?;
        let label = request.target();
        self.runtime_mut().begin_key_capture(request);
        Ok(Some(label))
    }

    /// Drops a pending capture.
    pub fn cancel_capture(&mut self) {
        self.runtime_mut().cancel_key_capture();
    }

    /// The keybinds the hook dispatches.
    #[must_use]
    pub fn keybinds(&self) -> KeybindsDto {
        let profile = self.profile();
        KeybindsDto {
            module_keys: profile.module_keys.clone(),
            auto_rod_action_key: profile.auto_rod_action_key,
            throwpot_action_key: profile.throwpot_action_key,
        }
    }

    /// The named configs on disk.
    ///
    /// # Errors
    /// The store's refusal when there is no directory or it cannot be read.
    pub fn list_configs(&self) -> Result<Vec<String>, CommandError> {
        self.configs().list()
    }

    /// Loads a named config into the controller.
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
        self.runtime().controller().replace_profile(profile);
        self.persist_auto();
        Ok(self.profile_json())
    }

    /// Saves the current settings under a name, returning the sanitised name.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for a name that sanitises to nothing, else the store's error.
    pub fn save_config(&mut self, name: &str) -> Result<String, CommandError> {
        let sanitised = aoko_protocol::profile::sanitize_config_name(Some(name));
        if sanitised.is_empty() {
            return Err(CommandError::invalid("a config needs a name"));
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
            CommandError::unavailable(format!(
                "could not open {}: {error}",
                directory.display()
            ))
        })
    }

    /// Applies a built-in palette by writing the profile's `guiTheme`.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for a name that is not a built-in palette. A user palette is
    /// refused with [`CommandError::NOT_BACKED`] by [`Self::custom_palette_refusal`].
    pub fn apply_palette(&mut self, name: &str) -> Result<Value, CommandError> {
        let palette = palettes::builtin(name).ok_or_else(|| {
            CommandError::invalid(format!("'{name}' is not a built-in palette"))
        })?;
        let patch = serde_json::json!({ "guiTheme": palette.name });
        self.update_profile(&patch)
    }

    /// The refusal for the custom-palette commands.
    #[must_use]
    pub fn custom_palette_refusal(action: &str) -> CommandError {
        CommandError::not_backed(
            action,
            "user palettes are stored by views::palette_store in crates/aoko-app; this host \
             serves the 18 built-in palettes until that file layer moves",
        )
    }

    /// Clears the click and playtime counters.
    pub fn reset_stats(&mut self) -> StatsDto {
        self.runtime_mut().reset_stats();
        crate::host::snapshot::stats_of(self.runtime())
    }

    /// Sends `account.getSession`, which asks the bridge for the live session.
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when no link is up, because a command with no reader to
    /// send it is dropped rather than queued.
    pub fn get_session(&self) -> Result<i32, CommandError> {
        self.runtime()
            .send_account_command(&aoko_protocol::commands::AccountCommand::get_session())
            .ok_or_else(no_link)
    }

    /// Sends `account.restoreSession`.
    ///
    /// # Errors
    /// As [`Self::get_session`].
    pub fn restore_session(&self) -> Result<i32, CommandError> {
        self.runtime()
            .send_account_command(&aoko_protocol::commands::AccountCommand::restore_session())
            .ok_or_else(no_link)
    }

    /// Sends `server.join` for an already-validated address.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] when the host or port is not usable, or
    /// [`CommandError::UNAVAILABLE`] when no link is up.
    pub fn join_server(&self, host: &str, port: u16) -> Result<i32, CommandError> {
        let target = aoko_protocol::servers::validate_target(Some(&format!("{host}:{port}")));
        let Some(address) = target.address else {
            return Err(CommandError::invalid(format!(
                "'{host}:{port}' is not a server address: {}",
                target.error
            )));
        };
        // The bridge wants the parsed host and port, which is what the parser normalised.
        let (host, port) = aoko_protocol::servers::try_build_join_request(&address)
            .ok_or_else(|| CommandError::invalid("that address cannot be joined"))?;
        self.runtime()
            .send_server_command(&host, port)
            .ok_or_else(no_link)
    }

    /// The state event the UI repaints from, without advancing the tick.
    pub fn snapshot_now(&mut self) -> StateEventDto {
        self.state(std::time::Instant::now())
    }

    /// Every module's state.
    #[must_use]
    pub fn modules(&self) -> Vec<ModuleStateDto> {
        module_states(self.runtime())
    }

    /// The current profile as the wire document.
    #[must_use]
    pub fn profile_json(&self) -> Value {
        serde_json::to_value(self.profile()).unwrap_or(Value::Null)
    }

    /// Queues the auto-save slot with the settings as they now stand.
    ///
    /// `AppController::profile_for_save` folds the live switch set into the working copy, so a
    /// module toggled on is in the file and a switch turned off is not resurrected on the next
    /// launch — the four-direction rule in `MIGRATION_ARCHITECTURE.md` note 27.
    fn persist_auto(&self) {
        let Some(saver) = self.saver() else {
            return;
        };
        let working = self.runtime().controller().profile_for_save(&self.profile());
        saver.queue(to_profile_json(&working));
    }

    fn saveable_document(&self, name: &str) -> String {
        let mut profile = self.runtime().controller().profile_for_save(&self.profile());
        profile.name = name.to_owned();
        to_profile_json(&profile)
    }
}

fn no_link() -> CommandError {
    CommandError::unavailable(
        "the bridge link is not up, so there is nobody to send that command to; inject the \
         bridge and wait for it to connect",
    )
}

fn patch_refusal(unknown: &[String], problems: &[String]) -> CommandError {
    if !unknown.is_empty() {
        return CommandError::invalid(format!(
            "these keys are not profile fields: {}",
            unknown.join(", ")
        ));
    }
    if problems.is_empty() {
        return CommandError::invalid("the profile patch was refused");
    }
    CommandError::invalid(format!("the profile patch was refused: {}", problems.join("; ")))
}

fn catalog_entry(id: &str) -> Result<&'static module_catalog::Entry, CommandError> {
    module_catalog::ALL
        .iter()
        .find(|entry| entry.id.eq_ignore_ascii_case(id))
        .ok_or_else(|| CommandError::invalid(format!("'{id}' is not a catalog module")))
}

fn check_vk(vk: i32) -> Result<(), CommandError> {
    if (0..=MAX_VK).contains(&vk) {
        Ok(())
    } else {
        Err(CommandError::invalid(format!(
            "{vk} is not a virtual-key code (0 to {MAX_VK})"
        )))
    }
}

fn refuse_foreign_owner(
    profile: &aoko_protocol::profile::Profile,
    target: &str,
    vk: i32,
) -> Result<(), CommandError> {
    match profile.keybind_owner(vk) {
        Some(owner) if owner != target => Err(CommandError::invalid(format!(
            "{vk} is already bound to {owner}"
        ))),
        _ => Ok(()),
    }
}

fn capture_request(target: &str) -> Result<KeyCapture, CommandError> {
    if let Some(action) = target.strip_prefix("action:") {
        action_field(action)?;
        return Ok(KeyCapture::Action(action_name(action).to_owned()));
    }
    let entry = catalog_entry(target)?;
    Ok(KeyCapture::Module(entry.id.to_owned()))
}

/// The profile field an action bind is stored in.
fn action_field(action: &str) -> Result<&'static str, CommandError> {
    match action {
        _ if action.eq_ignore_ascii_case("autoRod") => Ok("autoRodActionKey"),
        _ if action.eq_ignore_ascii_case("throwpot") => Ok("throwpotActionKey"),
        other => Err(CommandError::invalid(format!(
            "'{other}' is not an action bind; use 'autoRod' or 'throwpot'"
        ))),
    }
}

/// The action's canonical spelling, which is what the capture target and the panel agree on.
fn action_name(action: &str) -> &str {
    if action.eq_ignore_ascii_case("autoRod") {
        "autoRod"
    } else {
        "throwpot"
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_module_switch_flips_the_controller_and_refuses_an_unknown_id() {
        let mut core = Core::headless();
        let state = core.set_module_enabled("autoclicker", true).expect("flips");
        assert!(state.enabled);
        assert!(core.runtime().module_enabled("autoclicker"));

        let error = core
            .set_module_enabled("notARealModule", true)
            .expect_err("refused");
        assert_eq!(error.code, CommandError::INVALID);
    }

    #[test]
    fn a_slider_patch_is_clamped_and_an_unknown_key_is_refused() {
        let mut core = Core::headless();
        let profile = core
            .update_profile(&serde_json::json!({ "autoRodExtensionTicks": 999 }))
            .expect("applies");
        assert_eq!(profile["autoRodExtensionTicks"], 40, "clamped to the maximum");

        let error = core
            .update_profile(&serde_json::json!({ "notAProfileKey": 1 }))
            .expect_err("refused");
        assert!(error.message.contains("notAProfileKey"));
    }

    #[test]
    fn a_second_bind_on_one_key_is_refused_and_clearing_is_allowed() {
        let mut core = Core::headless();
        core.set_module_keybind("autoclicker", 0x41).expect("first bind");
        let error = core
            .set_module_keybind("triggerbot", 0x41)
            .expect_err("already bound");
        assert!(error.message.contains("module:autoclicker"));

        // Re-binding the same module is not a conflict with itself.
        core.set_module_keybind("autoclicker", 0x41).expect("same owner");

        // Zero clears, and a cleared key is free for another module.
        let cleared = core.set_module_keybind("autoclicker", 0).expect("clear");
        assert_eq!(cleared.key, 0);
        core.set_module_keybind("triggerbot", 0x41).expect("now free");
    }

    #[test]
    fn an_action_bind_refuses_a_key_a_module_holds_and_reports_the_table() {
        let mut core = Core::headless();
        core.set_module_keybind("autoclicker", 0x41).expect("bind");
        let error = core
            .set_action_keybind("autoRod", 0x41)
            .expect_err("occupied");
        assert!(error.message.contains("module:autoclicker"));

        let keys = core.set_action_keybind("autoRod", 0x52).expect("free key");
        assert_eq!(keys.auto_rod_action_key, 0x52);
        assert_eq!(core.profile_json()["autoRodActionKey"], 0x52);
    }

    #[test]
    fn an_unknown_action_and_an_out_of_range_code_are_refused() {
        let mut core = Core::headless();
        assert_eq!(
            core.set_action_keybind("nope", 0x41).expect_err("action").code,
            CommandError::INVALID
        );
        assert_eq!(
            core.set_action_keybind("throwpot", 999)
                .expect_err("code")
                .code,
            CommandError::INVALID
        );
        assert_eq!(
            core.set_module_keybind("autoclicker", -1)
                .expect_err("code")
                .code,
            CommandError::INVALID
        );
    }

    #[test]
    fn a_capture_targets_a_module_or_an_action_and_nothing_else() {
        let mut core = Core::headless();
        assert_eq!(
            core.start_capture("triggerbot").expect("module"),
            Some("triggerbot".to_owned())
        );
        assert_eq!(core.capture_target().as_deref(), Some("triggerbot"));
        assert_eq!(
            core.start_capture("action:autoRod").expect("action"),
            Some("action:autoRod".to_owned())
        );
        core.cancel_capture();
        assert!(core.capture_target().is_none());
        assert!(core.start_capture("nope").is_err());
        assert!(core.start_capture("action:nope").is_err());
    }

    #[test]
    fn applying_a_builtin_palette_writes_the_profile_theme_and_custom_ones_refuse() {
        let mut core = Core::headless();
        let profile = core.apply_palette("nord").expect("case-insensitive");
        assert_eq!(profile["guiTheme"], "Nord");

        let error = core.apply_palette("My Custom").expect_err("not built-in");
        assert_eq!(error.code, CommandError::INVALID);
        assert!(Core::custom_palette_refusal("saving a palette").is_not_backed());
    }

    #[test]
    fn the_bridge_commands_refuse_rather_than_dropping_a_frame_on_a_floor() {
        let core = Core::headless();
        for error in [
            core.get_session().expect_err("no link"),
            core.restore_session().expect_err("no link"),
            core.join_server("mc.example.net", 25565).expect_err("no link"),
        ] {
            assert_eq!(error.code, CommandError::UNAVAILABLE);
            assert!(error.message.contains("bridge link"));
        }
        // An unusable address is a caller error, not a link problem.
        assert_eq!(
            core.join_server("not a host", 25_565)
                .expect_err("bad address")
                .code,
            CommandError::INVALID
        );
    }

    #[test]
    fn the_config_commands_round_trip_through_a_real_directory() {
        let root = tempfile::tempdir().expect("a scratch root");
        let store = aoko_platform::ProfileStore::new(root.path());
        store.initialize().expect("the directory");
        let mut core = Core::with_configs(
            aoko_core::runtime::Runtime::headless(),
            crate::host::profiles::Configs::at(store),
        );

        core.set_module_enabled("autoclicker", true).expect("on");
        assert_eq!(core.save_config("Daily").expect("save"), "Daily");
        assert_eq!(core.list_configs().expect("list"), vec!["Daily".to_owned()]);

        // A second config, then loading the first restores its switch.
        core.set_module_enabled("autoclicker", false).expect("off");
        core.load_config("Daily").expect("load");
        assert!(
            core.runtime().module_enabled("autoclicker"),
            "the switch came back with the config"
        );

        assert_eq!(
            core.delete_config("Daily").expect("delete"),
            Vec::<String>::new()
        );
        assert_eq!(
            core.delete_config("Daily").expect_err("gone").code,
            CommandError::INVALID
        );
        assert_eq!(core.save_config("  ").expect_err("no name").code, CommandError::INVALID);
    }
}
