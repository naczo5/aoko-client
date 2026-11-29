//! The one error shape every IPC command returns.
//!
//! Tauri turns an `Err` from a command into a rejected promise carrying the serialized
//! value, so the shape has to be usable from TypeScript without a lookup table: a stable
//! `code` the UI can branch on, and a `message` it can show. The same three codes cover
//! every refusal, which is what makes the UI's disabled states honest rather than guessed.

use std::fmt;

use serde::{Deserialize, Serialize};

/// A refused command.
///
/// Cloned rather than borrowed because a command's error crosses the IPC boundary as a
/// value, and `PartialEq` exists so the contract test can assert which code a refusal used.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CommandError {
    /// Stable machine code. See [`CommandError::INVALID`] and friends.
    pub code: String,
    /// What to show the user. Never a Rust `Debug` rendering of an internal type.
    pub message: String,
}

impl CommandError {
    /// The caller sent something the host refuses: an unknown module id, an out-of-range
    /// virtual-key code, a bind that collides with one already stored.
    pub const INVALID: &'static str = "invalid";

    /// The command is real and refused because this build cannot serve it. The account,
    /// server and custom-palette store commands answer this way: their file layer was deleted
    /// in the Tauri migration and nothing replaces it yet.
    pub const NOT_BACKED: &'static str = "notBacked";

    /// The platform cannot do it: no injector on this OS, no `xdg-open` on `PATH`, no
    /// profile directory.
    pub const UNAVAILABLE: &'static str = "unavailable";

    /// The target is already there and the caller did not agree to replace it.
    ///
    /// `profile_save` answers this when it was asked for a create-only save (`overwrite:
    /// false`) and the sanitised name resolves to a config that exists — so the card can put
    /// its "Overwrite '…'?" question to the user instead of replacing a file nobody picked
    /// from the list. The check runs on the sanitised name, which is what makes a typed
    /// `my/config` colliding with an existing `my_config` the same question.
    pub const EXISTS: &'static str = "exists";

    /// The host's own invariant broke. A bug, reported as such rather than as a user error.
    pub const INTERNAL: &'static str = "internal";

    /// A refusal with an explicit code.
    #[must_use]
    pub fn new(code: &str, message: impl Into<String>) -> Self {
        Self {
            code: code.to_owned(),
            message: message.into(),
        }
    }

    /// [`Self::INVALID`].
    #[must_use]
    pub fn invalid(message: impl Into<String>) -> Self {
        Self::new(Self::INVALID, message)
    }

    /// [`Self::UNAVAILABLE`].
    #[must_use]
    pub fn unavailable(message: impl Into<String>) -> Self {
        Self::new(Self::UNAVAILABLE, message)
    }

    /// [`Self::NOT_BACKED`], with the reason spelled out for the user.
    ///
    /// One helper so every unbacked family reads the same way and no caller can invent a
    /// cheerier wording: the surface says which control it is, why it cannot work yet, and
    /// what will make it work.
    #[must_use]
    pub fn not_backed(what: &str, why: &str) -> Self {
        Self::new(
            Self::NOT_BACKED,
            format!("{what} is not wired to this host yet: {why}"),
        )
    }

    /// Whether this refusal is the "not built yet" family.
    #[must_use]
    pub fn is_not_backed(&self) -> bool {
        self.code == Self::NOT_BACKED
    }
}

impl fmt::Display for CommandError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{}: {}", self.code, self.message)
    }
}

impl std::error::Error for CommandError {}

/// Maps a platform refusal into an IPC one, keeping the platform's own sentence.
impl From<aoko_platform::PlatformError> for CommandError {
    fn from(error: aoko_platform::PlatformError) -> Self {
        Self::unavailable(error.to_string())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_refusal_carries_a_stable_code_the_ui_can_branch_on() {
        assert_eq!(CommandError::invalid("x").code, "invalid");
        assert_eq!(CommandError::unavailable("x").code, "unavailable");
        assert_eq!(CommandError::not_backed("a", "b").code, "notBacked");
        assert_eq!(CommandError::new("internal", "x").code, "internal");
        assert_eq!(CommandError::new(CommandError::EXISTS, "x").code, "exists");
    }

    #[test]
    fn an_unbacked_refusal_names_the_control_the_reason_and_keeps_its_code() {
        let error = CommandError::not_backed("the account list", "the store lives elsewhere");
        assert!(error.is_not_backed());
        assert_eq!(
            error.message,
            "the account list is not wired to this host yet: the store lives elsewhere"
        );
        assert!(!CommandError::invalid("x").is_not_backed());
    }

    #[test]
    fn the_wire_shape_is_the_two_fields_in_camel_case() {
        let json = serde_json::to_value(CommandError::not_backed("a", "b")).expect("serializes");
        assert_eq!(json["code"], "notBacked");
        assert_eq!(
            json.as_object()
                .map(|o| o.keys().cloned().collect::<Vec<_>>()),
            Some(vec!["code".to_owned(), "message".to_owned()])
        );
    }
}
