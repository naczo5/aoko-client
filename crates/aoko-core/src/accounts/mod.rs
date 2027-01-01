//! Saved Minecraft accounts: the stored record and its file-backed store.
//!
//! [`StoredAccount`] is the JSON shape the managed `StoredAccount.cs` wrote
//! (camelCase, indented). It is defined in `aoko_protocol::accounts` — the
//! wire contract shared with the host — and re-exported here so this module's
//! API is self-contained. [`store::AccountStore`] persists the list as
//! `accounts.json` under `<app data>/Aoko`, ported from `AccountStore.cs`.
//! [`auth::AuthClient`] runs the blocking HTTP import flows (Microsoft device
//! code, Localts refresh, MCA token, cookie SISU), ported from `CookieAuth.cs`.

pub mod auth;
pub mod import;
pub mod store;

pub use aoko_protocol::accounts::StoredAccount;
pub use store::{iso8601_utc, new_local_id, now_millis, AccountStore, StoreError};
