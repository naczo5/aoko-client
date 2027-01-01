//! HTTP authentication flows for importing Minecraft accounts.
//!
//! Ported from lunar-cookies `Core/CookieAuth.cs` and the IAS `MSAuth.java`:
//! the Microsoft OAuth device code flow (`device_code`), the Localts refresh
//! token flow and the MSA → XBL → XSTS → MCA chain (`msa`), MCA access token
//! validation, and the cookie SISU flow (`sisu`). All HTTP is blocking
//! `ureq` against the official Microsoft, Xbox Live and Minecraft services
//! endpoints. Tokens only ever travel in request bodies and headers, and no
//! error message embeds one.
//!
//! Every flow blocks the calling thread; the host runs imports on a worker.

mod device_code;
mod msa;
mod sisu;

use std::fmt;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

use aoko_protocol::accounts::cookie::ParsedCookies;
use aoko_protocol::accounts::jwt;
use serde_json::Value;

/// Browser-like user agent, matching `CookieAuth.CookieUserAgent`.
const USER_AGENT: &str =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:146.0) Gecko/20100101 Firefox/146.0";

/// Overall per-request timeout, matching `CookieAuth`'s 45 seconds.
const REQUEST_TIMEOUT: Duration = Duration::from_secs(45);

/// The Minecraft launcher OAuth client id (`CookieAuth.MinecraftOauthClientId`).
const CLIENT_ID: &str = "00000000402b5328";

/// The OAuth scope the launcher requests (`CookieAuth.MinecraftOauthScope`).
const SCOPE: &str = "service::user.auth.xboxlive.com::MBI_SSL";

/// The launcher redirect uri sent with refresh-token grants.
const REDIRECT_URI: &str = "https://login.live.com/oauth20_desktop.srf";

/// Microsoft OAuth token endpoint (refresh grant and device code poll).
const MSA_TOKEN_URL: &str = "https://login.live.com/oauth20_token.srf";

/// Microsoft OAuth device code endpoint.
const DEVICE_CODE_URL: &str = "https://login.live.com/oauth20_connect.srf";

/// Xbox Live user authentication endpoint (MSA → XBL).
const XBL_AUTH_URL: &str = "https://user.auth.xboxlive.com/user/authenticate";

/// Xbox Secure Token Service endpoint (XBL → XSTS).
const XSTS_AUTH_URL: &str = "https://xsts.auth.xboxlive.com/xsts/authorize";

/// Minecraft services endpoint (XSTS → MCA).
const MCA_LOGIN_URL: &str = "https://api.minecraftservices.com/authentication/login_with_xbox";

/// Minecraft services profile endpoint (MCA → name + uuid).
const PROFILE_URL: &str = "https://api.minecraftservices.com/minecraft/profile";

/// SISU entry point for cookie authentication (`CookieAuth.SisuAuthUrl`).
const SISU_AUTH_URL: &str = "https://sisu.xboxlive.com/connect/XboxLive/?state=login&cobrandId=8058f65d-ce06-4c30-9559-473c9275a65d&tid=896928775&ru=https%3A%2F%2Fwww.minecraft.net%2Fen-us%2Flogin&aid=1142970254";

// Service names used in [`AuthError::Api`] and [`AuthError::Http`] messages.
const MSA_SERVICE: &str = "Microsoft token exchange";
const DEVICE_CODE_SERVICE: &str = "Microsoft device code";
const XBL_SERVICE: &str = "Xbox Live authentication";
const XSTS_SERVICE: &str = "Xbox XSTS authorization";
const MCA_SERVICE: &str = "Minecraft token exchange";
const PROFILE_SERVICE: &str = "Minecraft profile lookup";
const SISU_SERVICE: &str = "Microsoft/Xbox SISU authentication";

/// Leeway beyond an MCA token's `exp` claim before it counts as expired,
/// matching `CookieAuth.ThrowIfMcaExpired`'s one minute.
const EXPIRY_LEEWAY_SECS: i64 = 60;

/// A Minecraft profile obtained from authentication.
#[derive(Clone, PartialEq, Eq)]
pub struct MinecraftProfile {
    /// The profile name.
    pub name: String,
    /// The profile id (uuid), as the profile endpoint returns it.
    pub uuid: String,
    /// The Minecraft access token (MCA) that fetched the profile.
    pub access_token: String,
    /// The Microsoft refresh token, when the flow produced one (device code
    /// and Localts refresh flows); `None` for token and cookie imports.
    pub refresh_token: Option<String>,
}

/// Redacted: the profile carries live access and refresh tokens, so the
/// debug form prints the identity and only whether each token is present,
/// never the tokens themselves.
impl fmt::Debug for MinecraftProfile {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("MinecraftProfile")
            .field("name", &self.name)
            .field("uuid", &self.uuid)
            .field("access_token", &"<redacted>")
            .field(
                "refresh_token",
                &self.refresh_token.as_ref().map(|_| "<redacted>"),
            )
            .finish()
    }
}

/// Errors from the auth flows.
///
/// Messages never embed access or refresh tokens: API failures carry the
/// service name, the HTTP status and a static reason.
#[derive(Debug, thiserror::Error)]
pub enum AuthError {
    /// The request never got a response (DNS, TLS, timeout, connection).
    #[error("HTTP request failed: {0}")]
    Http(String),
    /// A service answered with a non-success status code.
    #[error("{service}: {message} (HTTP {status})")]
    Api {
        /// The flow step that failed, e.g. `"Xbox XSTS authorization"`.
        service: String,
        /// The HTTP status the service returned.
        status: u16,
        /// A static, token-free reason.
        message: String,
    },
    /// A token was rejected, revoked or malformed.
    #[error("invalid token: {0}")]
    InvalidToken(String),
    /// A token's expiry has passed.
    #[error("the token has expired")]
    Expired,
    /// The account has no Minecraft profile attached.
    #[error("the account has no Minecraft profile")]
    NoProfile,
    /// A response body did not match the expected shape.
    #[error("parse failed: {0}")]
    Parse(String),
}

/// Result of starting a Microsoft device code flow.
#[derive(Clone, PartialEq, Eq)]
pub struct DeviceCodeSession {
    /// The device code to poll with.
    pub device_code: String,
    /// The code the user types at the verification uri.
    pub user_code: String,
    /// The URL the user opens to enter [`DeviceCodeSession::user_code`].
    pub verification_uri: String,
    /// Seconds until the codes expire.
    pub expires_in: u64,
    /// Seconds to wait between polls.
    pub interval: u64,
}

/// Redacted: the device code is a live credential and never appears in the
/// debug form. The user code and verification uri are meant to be shown to
/// the user, so they are safe to print.
impl fmt::Debug for DeviceCodeSession {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("DeviceCodeSession")
            .field("device_code", &"<redacted>")
            .field("user_code", &self.user_code)
            .field("verification_uri", &self.verification_uri)
            .field("expires_in", &self.expires_in)
            .field("interval", &self.interval)
            .finish()
    }
}

/// Blocking HTTP client for the account auth flows.
///
/// Cheap to clone (the underlying agent shares one connection pool). All
/// methods block the calling thread.
#[derive(Debug, Clone)]
pub struct AuthClient {
    agent: ureq::Agent,
}

impl AuthClient {
    /// Builds a client with the shared timeout and user agent.
    #[must_use]
    pub fn new() -> Self {
        Self {
            agent: agent_builder().build(),
        }
    }

    /// Authenticates from parsed cookies: the Localts refresh token when one
    /// is present, else an embedded MCA access token, else the cookie SISU
    /// flow — matching `CookieAuth.AuthenticateAsync`'s dispatch order.
    ///
    /// # Errors
    /// Whichever [`AuthError`] the underlying flow produces.
    pub fn authenticate_cookies(
        &self,
        cookies: &ParsedCookies,
    ) -> Result<MinecraftProfile, AuthError> {
        let refresh = cookies.refresh_token.trim();
        if !refresh.is_empty() {
            return self.refresh_profile(refresh);
        }
        let access = cookies.access_token.trim();
        if !access.is_empty() {
            return self.authenticate_token(access);
        }
        let mca = sisu::cookies_to_mca_via_sisu(self, cookies)?;
        let (name, uuid) = self.fetch_profile(&mca)?;
        Ok(MinecraftProfile {
            name,
            uuid,
            access_token: mca,
            refresh_token: None,
        })
    }

    /// Authenticates from an MCA access token: rejects a token whose JWT
    /// expiry has passed, then fetches the profile (which rejects revoked
    /// tokens).
    ///
    /// # Errors
    /// [`AuthError::Expired`] when the JWT `exp` claim is past,
    /// [`AuthError::InvalidToken`] when the profile endpoint rejects the
    /// token, [`AuthError::NoProfile`] when the account has no profile.
    pub fn authenticate_token(&self, token: &str) -> Result<MinecraftProfile, AuthError> {
        let token = token.trim();
        if token.is_empty() {
            return Err(AuthError::InvalidToken(
                "the access token is empty".to_owned(),
            ));
        }
        throw_if_expired(token)?;
        let (name, uuid) = self.fetch_profile(token)?;
        Ok(MinecraftProfile {
            name,
            uuid,
            access_token: token.to_owned(),
            refresh_token: None,
        })
    }

    /// Fetches the Minecraft profile for an MCA token: `(name, uuid)`.
    ///
    /// # Errors
    /// [`AuthError::InvalidToken`] on 401/403, [`AuthError::NoProfile`] on
    /// 404, [`AuthError::Api`] on any other non-success status.
    pub fn fetch_profile(&self, mca_token: &str) -> Result<(String, String), AuthError> {
        let response = self
            .agent
            .get(PROFILE_URL)
            .set("Accept", "application/json")
            .set("Authorization", &format!("Bearer {}", mca_token.trim()))
            .call();
        let response = match response {
            Ok(response) => response,
            Err(ureq::Error::Status(401 | 403, _)) => {
                return Err(AuthError::InvalidToken(
                    "the Minecraft profile endpoint rejected the token; it may be expired or revoked"
                        .to_owned(),
                ));
            }
            Err(ureq::Error::Status(404, _)) => return Err(AuthError::NoProfile),
            Err(error) => return Err(map_http_error(PROFILE_SERVICE, error)),
        };
        let json = read_json(response, PROFILE_SERVICE)?;
        let name = required_str(&json, PROFILE_SERVICE, "name")?.to_owned();
        let uuid = required_str(&json, PROFILE_SERVICE, "id")?.to_owned();
        Ok((name, uuid))
    }
}

impl Default for AuthClient {
    fn default() -> Self {
        Self::new()
    }
}

/// The shared agent configuration: 45-second overall timeout and the
/// browser-like user agent. SISU builds on this with redirects disabled.
fn agent_builder() -> ureq::AgentBuilder {
    ureq::AgentBuilder::new()
        .timeout(REQUEST_TIMEOUT)
        .user_agent(USER_AGENT)
}

/// Maps a failed ureq call to [`AuthError`]. Only used with the constant
/// endpoint URLs above, which carry no tokens; SISU redirect URLs can carry
/// tokens in the query and map their errors themselves.
fn map_http_error(service: &str, error: ureq::Error) -> AuthError {
    match error {
        ureq::Error::Status(status, _) => AuthError::Api {
            service: service.to_owned(),
            status,
            message: "request failed".to_owned(),
        },
        // A transport's message embeds the URL, which can carry tokens in the
        // query; report the kind only, never the transport itself (the same
        // rule sisu.rs applies to its redirect URLs).
        ureq::Error::Transport(transport) => {
            AuthError::Http(format!("{service}: network error ({})", transport.kind()))
        }
    }
}

/// POSTs a JSON body and parses the JSON response.
fn post_json(
    agent: &ureq::Agent,
    service: &str,
    url: &str,
    body: Value,
) -> Result<Value, AuthError> {
    let response = agent
        .post(url)
        .set("Accept", "application/json")
        .send_json(body)
        .map_err(|error| map_http_error(service, error))?;
    read_json(response, service)
}

/// POSTs an `application/x-www-form-urlencoded` body and parses the JSON
/// response.
fn post_form(
    agent: &ureq::Agent,
    service: &str,
    url: &str,
    body: &str,
) -> Result<Value, AuthError> {
    let response = agent
        .post(url)
        .set("Accept", "application/json")
        .set("Content-Type", "application/x-www-form-urlencoded")
        .send_string(body)
        .map_err(|error| map_http_error(service, error))?;
    read_json(response, service)
}

/// Reads a response body as JSON.
fn read_json(response: ureq::Response, service: &str) -> Result<Value, AuthError> {
    let body = response.into_string().map_err(|error| {
        AuthError::Http(format!("{service}: reading the response failed: {error}"))
    })?;
    serde_json::from_str(&body)
        .map_err(|error| AuthError::Parse(format!("{service} returned malformed JSON: {error}")))
}

/// Reads a required string field from a response JSON object.
fn required_str<'a>(json: &'a Value, service: &str, field: &str) -> Result<&'a str, AuthError> {
    json.get(field)
        .and_then(Value::as_str)
        .ok_or_else(|| AuthError::Parse(format!("{service} response is missing `{field}`")))
}

/// Reads the OAuth `error` code from an error response body, when the body is
/// JSON with a string `error` field. Used to recognise `authorization_pending`
/// and `invalid_grant` without embedding the raw body in any message.
fn oauth_error_code(response: ureq::Response) -> Option<String> {
    let body = response.into_string().ok()?;
    serde_json::from_str::<Value>(&body)
        .ok()?
        .get("error")?
        .as_str()
        .map(str::to_owned)
}

/// Rejects an MCA token whose JWT `exp` claim is past (plus a one-minute
/// leeway). A token without a readable expiry is left to the profile lookup,
/// matching `CookieAuth.ThrowIfMcaExpired`.
fn throw_if_expired(token: &str) -> Result<(), AuthError> {
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |elapsed| {
            i64::try_from(elapsed.as_secs()).unwrap_or(i64::MAX)
        });
    throw_if_expired_at(token, now)
}

/// [`throw_if_expired`] with an explicit clock reading, for tests.
fn throw_if_expired_at(token: &str, now: i64) -> Result<(), AuthError> {
    let Some(expiry) = jwt::read_expiry(token) else {
        return Ok(());
    };
    // Saturating: a malicious `exp` near i64::MAX must not overflow here.
    if now > expiry.saturating_add(EXPIRY_LEEWAY_SECS) {
        return Err(AuthError::Expired);
    }
    Ok(())
}

/// Percent-encodes one `application/x-www-form-urlencoded` component (WHATWG
/// rules: alphanumerics and `*-._` stay literal, space becomes `+`, everything
/// else is percent-encoded per UTF-8 byte).
fn form_component(value: &str) -> String {
    let mut encoded = String::with_capacity(value.len());
    for byte in value.bytes() {
        match byte {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'*' | b'-' | b'.' | b'_' => {
                encoded.push(char::from(byte));
            }
            b' ' => encoded.push('+'),
            _ => encoded.push_str(&format!("%{byte:02X}")),
        }
    }
    encoded
}

/// Builds a form body from key/value pairs, in order.
fn form_body(pairs: &[(&str, &str)]) -> String {
    pairs
        .iter()
        .map(|(key, value)| format!("{}={}", form_component(key), form_component(value)))
        .collect::<Vec<_>>()
        .join("&")
}

#[cfg(test)]
mod tests;
