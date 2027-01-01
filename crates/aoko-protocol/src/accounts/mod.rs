//! Account-switcher data types.
//!
//! Ported from lunar-cookies: `Core/AccountStore.cs` (the `StoredAccount`
//! schema below), `Core/OfflineAccount.cs` ([`offline`]) and
//! `Core/CookieParser.cs` ([`cookie`]), plus the IAS mod's `TokenImporter`,
//! `CookieParser.splitRecords`, `CookiePopupScreen.detectType` and
//! `IAS.isImportFile` ([`import`]). Pure data and parsing only — the store
//! file, the token refresh flow and the UI all live in the host crates.

pub mod cookie;
pub mod import;
pub mod jwt;
pub mod offline;

use std::fmt;

use serde::{Deserialize, Serialize};

/// One saved account, matching the C# `StoredAccount` schema.
///
/// The JSON keys are the contract: the managed host serialises with
/// `JsonNamingPolicy.CamelCase`, so every field carries an explicit `rename`
/// rather than relying on `rename_all`.
#[derive(Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct StoredAccount {
    /// Account id, Guid "N" format: 32 hex chars, no dashes.
    #[serde(rename = "id", default)]
    pub id: String,
    /// Minecraft username.
    #[serde(rename = "name", default)]
    pub name: String,
    /// Minecraft profile id; offline accounts carry the derived uuid.
    #[serde(rename = "uuid", default)]
    pub uuid: String,
    /// Minecraft services access token. Sensitive: the manual `Debug` impl
    /// below never prints it, so an account is safe to log.
    #[serde(rename = "accessToken", default)]
    pub access_token: String,
    /// Empty for cookie and token imports; skipped when serialising if empty.
    #[serde(
        rename = "refreshToken",
        default,
        skip_serializing_if = "String::is_empty"
    )]
    pub refresh_token: String,
    /// `localts` | `cookie` | `token` | `offline` | `microsoft`.
    #[serde(rename = "source", default)]
    pub source: String,
    /// ISO 8601 timestamp of when the account was added.
    #[serde(rename = "addedAt", default)]
    pub added_at: String,
    /// ISO 8601 timestamp of the last use, if any; skipped when `None`.
    #[serde(
        rename = "lastUsedAt",
        default,
        skip_serializing_if = "Option::is_none"
    )]
    pub last_used_at: Option<String>,
}

impl fmt::Debug for StoredAccount {
    /// Redacted like the managed `ToString()`: only the non-sensitive fields
    /// are printed. `access_token` and `refresh_token` never reach a log.
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("StoredAccount")
            .field("id", &self.id)
            .field("name", &self.name)
            .field("uuid", &self.uuid)
            .field("source", &self.source)
            .field("added_at", &self.added_at)
            .field("last_used_at", &self.last_used_at)
            .finish()
    }
}

impl StoredAccount {
    /// Whether a refresh token is present (non-empty, non-whitespace).
    #[must_use]
    pub fn has_refresh(&self) -> bool {
        !self.refresh_token.trim().is_empty()
    }

    /// Whether this is an offline ("cracked") entry.
    #[must_use]
    pub fn is_offline(&self) -> bool {
        self.source.eq_ignore_ascii_case(offline::SOURCE_NAME)
    }

    /// The label the account list shows, matching `StoredAccount.DisplayLabel`:
    /// `(cracked)` for offline entries, `(Localts)` when a refresh token is
    /// present, `(token)` for token imports, `(cookie)` otherwise.
    #[must_use]
    pub fn display_label(&self) -> String {
        if self.is_offline() {
            format!("{}  (cracked)", self.name)
        } else if self.has_refresh() {
            format!("{}  (Localts)", self.name)
        } else if self.source.eq_ignore_ascii_case("token") {
            format!("{}  (token)", self.name)
        } else {
            format!("{}  (cookie)", self.name)
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample_account() -> StoredAccount {
        StoredAccount {
            id: "0123456789abcdef0123456789abcdef".to_owned(),
            name: "Steve".to_owned(),
            uuid: "b50ad385829d3141a2167e7d7539ba7f".to_owned(),
            access_token: "access".to_owned(),
            refresh_token: "M.Crefresh".to_owned(),
            source: "localts".to_owned(),
            added_at: "2026-01-02T03:04:05Z".to_owned(),
            last_used_at: None,
        }
    }

    /// The JSON keys are the wire contract with the managed host.
    #[test]
    fn serialises_with_camel_case_keys() {
        let json = serde_json::to_value(sample_account()).expect("serialize");
        let object = json.as_object().expect("an object");
        for key in [
            "id",
            "name",
            "uuid",
            "accessToken",
            "refreshToken",
            "source",
            "addedAt",
        ] {
            assert!(object.contains_key(key), "missing key {key}");
        }
        assert!(!object.contains_key("lastUsedAt"), "None is skipped");
        assert_eq!(json["accessToken"], "access");
        assert_eq!(json["refreshToken"], "M.Crefresh");
        assert_eq!(json["addedAt"], "2026-01-02T03:04:05Z");
    }

    #[test]
    fn skips_empty_refresh_token_and_round_trips() {
        let mut account = sample_account();
        account.refresh_token.clear();
        account.last_used_at = Some("2026-02-03T04:05:06Z".to_owned());
        let json = serde_json::to_value(&account).expect("serialize");
        let object = json.as_object().expect("an object");
        assert!(!object.contains_key("refreshToken"), "empty is skipped");
        assert_eq!(json["lastUsedAt"], "2026-02-03T04:05:06Z");

        let back: StoredAccount = serde_json::from_value(json).expect("deserialize");
        assert_eq!(back, account);
    }

    /// Decoding is permissive like the rest of the crate: absent fields take
    /// the C# default instead of failing the whole document.
    #[test]
    fn deserialise_tolerates_missing_fields() {
        let account: StoredAccount =
            serde_json::from_str("{\"name\":\"Steve\"}").expect("deserialize");
        assert_eq!(account.name, "Steve");
        assert_eq!(account.source, "");
        assert_eq!(account.last_used_at, None);
    }

    #[test]
    fn helper_methods_match_the_c_sharp_properties() {
        let mut account = sample_account();
        assert!(account.has_refresh());
        assert!(!account.is_offline());
        assert_eq!(account.display_label(), "Steve  (Localts)");

        account.refresh_token = "  ".to_owned();
        assert!(!account.has_refresh(), "whitespace is not a refresh token");

        account.refresh_token.clear();
        account.source = "token".to_owned();
        assert_eq!(account.display_label(), "Steve  (token)");

        account.source = "cookie".to_owned();
        assert_eq!(account.display_label(), "Steve  (cookie)");

        account.source = offline::SOURCE_NAME.to_owned();
        assert!(account.is_offline());
        assert_eq!(account.display_label(), "Steve  (cracked)");
    }

    /// `Debug` is the logging path: credentials must never appear in it,
    /// while the non-sensitive fields stay visible for diagnostics.
    #[test]
    fn debug_output_redacts_credentials() {
        let mut account = sample_account();
        account.access_token = "SECRET-ACCESS-TOKEN".to_owned();
        account.refresh_token = "SECRET-REFRESH-TOKEN".to_owned();
        let debug = format!("{account:?}");
        for leaked in [
            "SECRET-ACCESS-TOKEN",
            "SECRET-REFRESH-TOKEN",
            "access_token",
            "refresh_token",
            "accessToken",
            "refreshToken",
        ] {
            assert!(
                !debug.contains(leaked),
                "{leaked} leaked into Debug: {debug}"
            );
        }
        assert!(debug.contains("Steve"), "name missing: {debug}");
        assert!(
            debug.contains("0123456789abcdef0123456789abcdef"),
            "id missing: {debug}"
        );
        assert!(debug.contains("localts"), "source missing: {debug}");
    }
}
