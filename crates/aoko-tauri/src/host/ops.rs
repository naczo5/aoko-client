//! The bodies behind the IPC commands.
//!
//! Each one is a few calls into `aoko-core`/`aoko-protocol` plus a decision about what to say
//! when the answer is no. Keeping them here rather than in `commands/` is what holds every
//! Tauri command under the playbook's 40-line limit: the command function is the type
//! conversion, this is the operation.

use aoko_core::accounts::{iso8601_utc, new_local_id, now_millis};
use aoko_core::runtime::commands::{CommandReplyError, CommandWaiter, COMMAND_REPLY_TIMEOUT};
use aoko_core::runtime::KeyCapture;
use aoko_protocol::command_result::{failure_message, BridgeCommandResult};
use aoko_protocol::module_catalog;
use aoko_protocol::palettes;
use aoko_protocol::profile::apply_patch;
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
    /// Turning one on runs the same `DevOnly` and bridge-support guard the cards apply.
    /// Turning one off never does: a module already on has to stay reachable from every path,
    /// or a mode the user turned off while the module was running would leave it running with
    /// no button able to stop it.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an id the catalog does not carry, a `DevOnly` module while
    /// Developer Mode is off, or a module the attached bridge does not advertise.
    pub fn set_module_enabled(
        &mut self,
        id: &str,
        enabled: bool,
    ) -> Result<ModuleStateDto, CommandError> {
        let entry = catalog_entry(id)?;
        if enabled {
            self.refuse_unavailable_module(entry)?;
        }
        self.runtime_mut().set_module_enabled(entry.id, enabled);
        self.persist_auto();
        module_state(self.runtime(), entry.id)
    }

    /// Applies a partial profile document and returns the clamped result.
    ///
    /// The patch is merged and validated by `aoko_protocol::profile::apply_patch`, so the
    /// bounds a settings card enforces are the bounds a config file is loaded with.
    ///
    /// The result is adopted through `Runtime::patch_profile`, which updates the profile in
    /// place and then reconciles the loop supervisor. An edit is not an apply: routing it
    /// through `Runtime::apply_profile` reseeded the switches from the profile the document was
    /// built from, so moving a slider with the AutoClicker on turned the module off and stopped
    /// its bundle. Only a named config replaces a profile (`Self::load_config`).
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
        self.runtime_mut().patch_profile(profile);
        self.persist_auto();
        Ok(self.profile_json())
    }

    /// Binds a module key.
    ///
    /// `vk == 0` clears the bind. Multiple modules and action triggers are allowed
    /// to share the same key; runtime conflicts (for example AutoRod and ThrowPot
    /// both holding items on a shared trigger) are resolved and surfaced via
    /// notifications instead of refusing the bind.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an unknown module or an out-of-range code.
    pub fn set_module_keybind(
        &mut self,
        id: &str,
        vk: i32,
    ) -> Result<ModuleStateDto, CommandError> {
        let entry = catalog_entry(id)?;
        check_vk(vk)?;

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

    /// Binds one of the three action keys (`autoRod`, `throwpot`, `blockIn`).
    ///
    /// Multiple action triggers and module binds may share the same key. When
    /// two enabled triggers share a key and both have usable items in the hotbar,
    /// the bridge picks deterministically and sends a conflict notification.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an unknown action or an out-of-range code.
    pub fn set_action_keybind(
        &mut self,
        action: &str,
        vk: i32,
    ) -> Result<KeybindsDto, CommandError> {
        let field = action_field(action)?;
        check_vk(vk)?;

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
            block_in_action_key: profile.block_in_action_key,
            clutch_action_key: profile.clutch_action_key,
        }
    }

    /// Applies a built-in palette by writing the profile's `guiTheme`.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for a name that is not a built-in palette. A user palette is
    /// refused with [`CommandError::NOT_BACKED`] by [`Self::custom_palette_refusal`].
    pub fn apply_palette(&mut self, name: &str) -> Result<Value, CommandError> {
        let palette = palettes::builtin(name)
            .ok_or_else(|| CommandError::invalid(format!("'{name}' is not a built-in palette")))?;
        let patch = serde_json::json!({ "guiTheme": palette.name });
        self.update_profile(&patch)
    }

    /// The refusal for the custom-palette commands.
    #[must_use]
    pub fn custom_palette_refusal(action: &str) -> CommandError {
        CommandError::not_backed(
            action,
            "user palettes have no store in this build: their only writer was removed in \
             the Tauri migration, so this host serves the built-in palettes",
        )
    }

    /// Clears the click and playtime counters.
    pub fn reset_stats(&mut self) -> StatsDto {
        self.runtime_mut().reset_stats();
        crate::host::snapshot::stats_of(self.runtime())
    }

    /// Sends `account.getSession`, which asks the bridge for the live session.
    ///
    /// The waiter is registered before the line is written and the caller waits off this mutex
    /// (`finish_command`), so the answer is the bridge's rather than "the frame went out".
    ///
    /// # Errors
    /// [`CommandError::UNAVAILABLE`] when no link is up, because a command with no reader to
    /// send it is dropped rather than queued.
    pub fn get_session(&self) -> Result<CommandWaiter, CommandError> {
        self.runtime()
            .request_account_command(&aoko_protocol::commands::AccountCommand::get_session())
            .ok_or_else(no_link)
    }

    /// Sends `account.restoreSession`.
    ///
    /// # Errors
    /// As [`Self::get_session`].
    pub fn restore_session(&self) -> Result<CommandWaiter, CommandError> {
        self.runtime()
            .request_account_command(&aoko_protocol::commands::AccountCommand::restore_session())
            .ok_or_else(no_link)
    }

    /// The saved accounts, as wire rows with computed display fields.
    ///
    /// # Errors
    /// [`CommandError::NOT_BACKED`] when there is no app-data directory.
    pub fn account_list(&self) -> Result<Vec<Value>, CommandError> {
        let store = self.accounts.as_ref().ok_or_else(|| {
            CommandError::not_backed(
                "the account list",
                "no app-data directory is available, so accounts.json has no home",
            )
        })?;
        Ok(store.accounts().iter().map(account_row_json).collect())
    }

    /// Adds or updates a saved account from a wire row.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for a row missing required fields, or
    /// [`CommandError::NOT_BACKED`] when there is no store.
    pub fn account_save(&mut self, row: &Value) -> Result<Vec<Value>, CommandError> {
        let account = parse_account_row(row)?;
        let store = self.accounts.as_mut().ok_or_else(|| {
            CommandError::not_backed(
                "saving an account",
                "no app-data directory is available, so accounts.json has no home",
            )
        })?;
        store.upsert(account).map_err(|e| {
            CommandError::unavailable(format!("the account could not be saved: {e}"))
        })?;
        self.account_list()
    }

    /// Removes a saved account by id.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an empty id, [`CommandError::NOT_BACKED`]
    /// when there is no store, or [`CommandError::UNAVAILABLE`] when the id is unknown.
    pub fn account_remove(&mut self, id: &str) -> Result<Vec<Value>, CommandError> {
        if id.trim().is_empty() {
            return Err(CommandError::invalid("an account id is required"));
        }
        let store = self.accounts.as_mut().ok_or_else(|| {
            CommandError::not_backed(
                "removing an account",
                "no app-data directory is available, so accounts.json has no home",
            )
        })?;
        let removed = store.remove(id).map_err(|e| {
            CommandError::unavailable(format!("the account could not be removed: {e}"))
        })?;
        if !removed {
            return Err(CommandError::invalid(format!(
                "no saved account with id '{id}'"
            )));
        }
        self.account_list()
    }

    /// Switches the game session to a saved account: `account.setSession`.
    ///
    /// The account's tokens come from the store; the bridge does the swap. The row is not
    /// stamped here: a refusal arrives in the reply, so the caller stamps through
    /// [`Self::mark_account_used`] once [`finish_command`] returned success.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an unknown id, [`CommandError::NOT_BACKED`]
    /// when there is no store, or [`CommandError::UNAVAILABLE`] when no link is up.
    pub fn account_use(&mut self, id: &str) -> Result<CommandWaiter, CommandError> {
        if id.trim().is_empty() {
            return Err(CommandError::invalid("an account id is required"));
        }
        // Check the link before reading the store, so an unlinked switch fails for
        // the reason that matters rather than for a missing row.
        if !self.runtime().controller().store().is_connected() {
            return Err(no_link());
        }
        // The read borrow ends here, before the command is sent, so it does
        // not overlap the `self.runtime()` borrow below.
        let account = self
            .accounts
            .as_ref()
            .ok_or_else(|| {
                CommandError::not_backed(
                    "switching accounts",
                    "no app-data directory is available, so accounts.json has no home",
                )
            })?
            .accounts()
            .iter()
            .find(|a| a.id == id)
            .cloned()
            .ok_or_else(|| CommandError::invalid(format!("no saved account with id '{id}'")))?;
        let command = aoko_protocol::commands::AccountCommand::set_session(
            &account.name,
            &account.uuid,
            &account.access_token,
            account.has_refresh().then(|| account.refresh_token.clone()),
        );
        self.runtime()
            .request_account_command(&command)
            .ok_or_else(no_link)
    }

    /// Stamps a saved account as used: `last_used_at` becomes now and the file is rewritten.
    ///
    /// Called after the bridge confirmed a switch, never before: a refused switch must not
    /// move a row to the top of the list as though it had been used.
    ///
    /// # Errors
    /// [`CommandError::NOT_BACKED`] when there is no store, or [`CommandError::UNAVAILABLE`]
    /// when the row is unknown or the rewrite failed.
    pub fn mark_account_used(&mut self, id: &str) -> Result<(), CommandError> {
        let store = self.accounts.as_mut().ok_or_else(|| {
            CommandError::not_backed(
                "marking an account used",
                "no app-data directory is available, so accounts.json has no home",
            )
        })?;
        store.mark_used(id).map_err(|e| {
            CommandError::unavailable(format!("the account could not be marked used: {e}"))
        })
    }

    /// Creates an offline ("cracked") account from a username.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] for an invalid username, or
    /// [`CommandError::NOT_BACKED`] when there is no store.
    pub fn account_add_offline(&mut self, name: &str) -> Result<Vec<Value>, CommandError> {
        let (name, uuid) =
            aoko_protocol::accounts::offline::try_create(name).map_err(CommandError::invalid)?;
        let account = aoko_protocol::accounts::StoredAccount {
            id: new_local_id(),
            name,
            uuid,
            access_token: aoko_protocol::accounts::offline::OFFLINE_TOKEN.to_owned(),
            refresh_token: String::new(),
            source: aoko_protocol::accounts::offline::SOURCE_NAME.to_owned(),
            added_at: iso8601_utc(now_millis()),
            last_used_at: None,
        };
        let store = self.accounts.as_mut().ok_or_else(|| {
            CommandError::not_backed(
                "adding an account",
                "no app-data directory is available, so accounts.json has no home",
            )
        })?;
        store.upsert(account).map_err(|e| {
            CommandError::unavailable(format!("the account could not be saved: {e}"))
        })?;
        self.account_list()
    }

    /// Stores authenticated import outcomes and returns the result as JSON.
    ///
    /// This is the ONLY phase of an import that takes the host lock. Job
    /// preparation ([`aoko_core::accounts::import::prepare_jobs_from_text`]
    /// / [`aoko_core::accounts::import::prepare_jobs_from_path`]) and HTTP authentication
    /// ([`aoko_core::accounts::import::authenticate_jobs`]) are free
    /// functions the command runs on the blocking pool with no lock held,
    /// so a bulk import never freezes the tick thread or the panic key.
    ///
    /// `read_errors` are file-read failures from path preparation, prepended
    /// to the failures list.
    ///
    /// # Errors
    /// [`CommandError::NOT_BACKED`] when there is no store.
    pub fn store_import_outcomes(
        &mut self,
        outcomes: &[aoko_core::accounts::import::JobAuthOutcome],
        read_errors: Vec<(String, String)>,
    ) -> Result<Value, CommandError> {
        let store = self.accounts.as_mut().ok_or_else(|| {
            CommandError::not_backed(
                "importing accounts",
                "no app-data directory is available, so accounts.json has no home",
            )
        })?;
        let mut result = aoko_core::accounts::import::store_authenticated(outcomes, store);
        let mut failures = read_errors;
        failures.append(&mut result.failures);
        result.failures = failures;
        Ok(import_result_json(&result))
    }

    /// Sends `server.join` for an already-validated address.
    ///
    /// The host's two-field form is joined by the parser's own bracketed form
    /// ([`aoko_protocol::servers::ServerAddress::try_parse_parts`]) rather than by string
    /// interpolation, so a bare IPv6 host keeps the port it was sent with.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] when the host or port is not usable, or
    /// [`CommandError::UNAVAILABLE`] when no link is up.
    pub fn join_server(&self, host: &str, port: u16) -> Result<CommandWaiter, CommandError> {
        let address = aoko_protocol::servers::ServerAddress::try_parse_parts(Some(host), port)
            .ok_or_else(|| {
                CommandError::invalid(format!(
                    "'{host}' with port {port} is not a server address: {}",
                    aoko_protocol::servers::INVALID_ADDRESS_MESSAGE
                ))
            })?;
        // The bridge wants the parsed host and port, which is what the parser normalised.
        let (host, port) = aoko_protocol::servers::try_build_join_request(&address)
            .ok_or_else(|| CommandError::invalid("that address cannot be joined"))?;
        self.runtime()
            .request_server_command(&host, port)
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

    /// The `DevOnly` and bridge-support guard a card applies before it lets a switch close.
    ///
    /// Both rules already existed on the surfaces — the card is hidden outside Developer Mode
    /// and its toggle is disabled for a module the bridge does not advertise — and neither was
    /// on the host, so `F2` or a hand-written IPC call could turn on a module whose card the UI
    /// would not show. The `panic` entry is exempt from the support half: its flag is
    /// [`module_catalog::EnabledFlag::Never`], it owns no switch, and there is nothing for a
    /// bridge to advertise.
    ///
    /// # Errors
    /// [`CommandError::INVALID`] naming the module and the rule it broke.
    fn refuse_unavailable_module(&self, entry: &module_catalog::Entry) -> Result<(), CommandError> {
        if entry.dev_only && !self.profile().dev_mode {
            return Err(CommandError::invalid(format!(
                "{} is a Developer Mode module: turn Developer Mode on to enable it",
                entry.display_name
            )));
        }
        let carries_a_switch = entry.enabled_flag != module_catalog::EnabledFlag::Never;
        if carries_a_switch && !self.runtime().module_supported(entry.id) {
            return Err(CommandError::invalid(format!(
                "{} is not supported by the attached bridge: update aoko to a build that \
                 advertises it",
                entry.display_name
            )));
        }
        Ok(())
    }
}

/// Waits for the bridge's answer to a command and turns it into the sentence the UI shows.
///
/// This runs off the host's mutex, deliberately: the command registered its waiter under the lock
/// and the wait itself is up to [`COMMAND_REPLY_TIMEOUT`], which a tick thread, the panic key and
/// every synchronous command would otherwise queue behind. The caller — an `async` command on
/// Tauri's blocking pool — owns the wait instead.
///
/// The two answers a caller can get that used to be indistinguishable:
///
/// * `ok: true` — the bridge started the work, and its own success sentence is what the panel
///   shows ("Join started. The client is connecting to the server.").
/// * `ok: false` — the bridge refused (`in_world`, `no_session`, `helper_not_ready`). The sentence
///   is [`failure_message`]'s mapping of the bridge's code, never the raw reason, because that
///   reason can carry Java exception text.
///
/// # Errors
/// [`CommandError::UNAVAILABLE`] for a refusal, a timeout, or a link that dropped first: all three
/// mean "the bridge did not do it", and the message says which.
pub fn finish_command(waiter: CommandWaiter) -> Result<String, CommandError> {
    answer(waiter.wait(COMMAND_REPLY_TIMEOUT))
}

/// The reply-to-answer mapping, split out so a test can drive every branch without waiting.
fn answer(reply: Result<BridgeCommandResult, CommandReplyError>) -> Result<String, CommandError> {
    match reply {
        Ok(result) if result.ok => Ok(result.message()),
        Ok(result) => Err(CommandError::unavailable(failure_message(&result.error))),
        Err(error) => Err(CommandError::unavailable(error.message())),
    }
}

fn no_link() -> CommandError {
    CommandError::unavailable(
        "the bridge link is not up, so there is nobody to send that command to; inject the \
         bridge and wait for it to connect",
    )
}

/// Converts an import result to the wire JSON the UI renders.
///
/// Includes the imported account rows (tokens stripped, same as
/// [`account_row_json`]), failure labels with reasons, and duplicate labels.
fn import_result_json(result: &aoko_core::accounts::import::ImportResult) -> Value {
    serde_json::json!({
        "imported": result.imported.iter().map(account_row_json).collect::<Vec<_>>(),
        "failures": result.failures.iter()
            .map(|(label, reason)| serde_json::json!({ "label": label, "reason": reason }))
            .collect::<Vec<_>>(),
        "duplicates": result.duplicates,
        "summary": format!(
            "{} imported, {} failed, {} duplicate{}",
            result.imported.len(),
            result.failures.len(),
            result.duplicates.len(),
            if result.duplicates.len() == 1 { "" } else { "s" },
        ),
    })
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
    CommandError::invalid(format!(
        "the profile patch was refused: {}",
        problems.join("; ")
    ))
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
        _ if action.eq_ignore_ascii_case("blockIn") => Ok("blockInActionKey"),
        _ if action.eq_ignore_ascii_case("clutch") => Ok("clutchActionKey"),
        other => Err(CommandError::invalid(format!(
            "'{other}' is not an action bind; use 'autoRod', 'throwpot', 'blockIn' or 'clutch'"
        ))),
    }
}

/// The action's canonical spelling, which is what the capture target and the panel agree on.
fn action_name(action: &str) -> &str {
    if action.eq_ignore_ascii_case("autoRod") {
        "autoRod"
    } else if action.eq_ignore_ascii_case("throwpot") {
        "throwpot"
    } else {
        "blockIn"
    }
}

/// Converts a stored account to the wire row the UI renders.
///
/// Adds the computed `hasRefresh` and `displayLabel` fields, and STRIPS
/// `accessToken` and `refreshToken`: the UI never reads them, and shipping
/// live credentials into the webview JS context turns any frontend XSS into
/// bulk token theft. The tokens stay in the store file, which the host reads
/// directly when switching.
fn account_row_json(account: &aoko_protocol::accounts::StoredAccount) -> Value {
    serde_json::json!({
        "id": account.id,
        "name": account.name,
        "uuid": account.uuid,
        "source": account.source,
        "addedAt": account.added_at,
        "lastUsedAt": account.last_used_at,
        "hasRefresh": account.has_refresh(),
        "displayLabel": account.display_label(),
    })
}

/// Parses a wire row into a `StoredAccount` for [`Core::account_save`].
///
/// Only `name`, `uuid` and `accessToken` are required; the rest take the same
/// defaults the managed `StoredAccount` property initializers had.
fn parse_account_row(row: &Value) -> Result<aoko_protocol::accounts::StoredAccount, CommandError> {
    let object = row
        .as_object()
        .ok_or_else(|| CommandError::invalid("an account row is an object"))?;
    let name = object
        .get("name")
        .and_then(Value::as_str)
        .filter(|s| !s.trim().is_empty())
        .ok_or_else(|| CommandError::invalid("an account row needs a name"))?;
    let uuid = object
        .get("uuid")
        .and_then(Value::as_str)
        .filter(|s| !s.trim().is_empty())
        .ok_or_else(|| CommandError::invalid("an account row needs a uuid"))?;
    let access_token = object
        .get("accessToken")
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_owned();
    Ok(aoko_protocol::accounts::StoredAccount {
        id: object
            .get("id")
            .and_then(Value::as_str)
            .filter(|s| !s.trim().is_empty())
            .map(str::to_owned)
            .unwrap_or_else(new_local_id),
        name: name.to_owned(),
        uuid: uuid.to_owned(),
        access_token,
        refresh_token: object
            .get("refreshToken")
            .and_then(Value::as_str)
            .unwrap_or("")
            .to_owned(),
        source: object
            .get("source")
            .and_then(Value::as_str)
            .unwrap_or("unknown")
            .to_owned(),
        added_at: object
            .get("addedAt")
            .and_then(Value::as_str)
            .map(str::to_owned)
            .unwrap_or_else(|| iso8601_utc(now_millis())),
        last_used_at: object
            .get("lastUsedAt")
            .and_then(Value::as_str)
            .map(str::to_owned),
    })
}

#[cfg(test)]
mod tests;
