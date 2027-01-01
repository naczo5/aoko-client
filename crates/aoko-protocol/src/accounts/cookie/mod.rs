//! Cookie and token import parsing.
//!
//! Ported from lunar-cookies `Core/CookieParser.cs` (itself a port of the IAS
//! forge-1.8 parser). Pure text parsing: reading the file from disk belongs to
//! the host. Detection order matches `CookieParser.FromText`: Netscape, Localts,
//! cookie header, then a Minecraft access token (MCA JWT). The parsers live
//! in per-format submodules and are re-exported here.

mod header;
mod localts;
mod mca;
mod netscape;

pub use header::parse_cookie_header;
pub use localts::parse_localts;
pub use mca::try_extract_mca_token;
pub use netscape::parse_netscape;

use std::collections::BTreeMap;
use std::fmt;

/// Netscape lines carrying this prefix are cookies, not comments.
const HTTP_ONLY_PREFIX: &str = "#HttpOnly_";

/// One cookie from an import file.
///
/// `Debug` is redacted: the cookie `value` can be a session token and is
/// never printed, so an entry is safe to log.
#[derive(Clone, PartialEq, Eq)]
pub struct CookieEntry {
    /// Cookie domain, e.g. `login.live.com`.
    pub domain: String,
    /// Cookie path, almost always `/`.
    pub path: String,
    /// Whether the cookie is marked `Secure`.
    pub secure: bool,
    /// Cookie name, e.g. `__Host-MSAAUTHP`.
    pub name: String,
    /// Cookie value; frequently a session token. Sensitive: the manual
    /// `Debug` impl never prints it.
    pub value: String,
}

impl fmt::Debug for CookieEntry {
    /// Redacted: every field except the sensitive `value` is printed.
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("CookieEntry")
            .field("domain", &self.domain)
            .field("path", &self.path)
            .field("secure", &self.secure)
            .field("name", &self.name)
            .finish()
    }
}

impl CookieEntry {
    /// `name=value`, the form a cookie header carries.
    #[must_use]
    pub fn pair(&self) -> String {
        format!("{}={}", self.name, self.value)
    }
}

/// The result of parsing an import file.
///
/// `refresh_token` and `access_token` are empty when the format does not carry
/// them, mirroring the C# `ParsedCookies` (empty strings, not null).
#[derive(Clone, Default, PartialEq, Eq)]
pub struct ParsedCookies {
    /// Cookies keyed by `domain` + `'\0'` + `name`, matching the C# dictionary.
    pub cookies: BTreeMap<String, CookieEntry>,
    /// Localts refresh token (`M.C…`); empty when the format does not carry
    /// one. Sensitive: the manual `Debug` impl never prints it.
    pub refresh_token: String,
    /// Minecraft access token; empty when the format does not carry one.
    /// Sensitive: the manual `Debug` impl never prints it.
    pub access_token: String,
}

impl fmt::Debug for ParsedCookies {
    /// Redacted: `refresh_token` and `access_token` are never printed, and
    /// cookie values stay hidden behind [`CookieEntry`]'s own redacted
    /// `Debug` (the map keys carry only domain and name).
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("ParsedCookies")
            .field("cookies", &self.cookies)
            .finish()
    }
}

/// The import formats [`detect_format`] recognises.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CookieFormat {
    /// Tab-separated Netscape export (space-separated lines accepted too).
    Netscape,
    /// Semicolon-separated `name=value` cookie header.
    CookieHeader,
    /// Localts token file: a JSON `refreshToken` field, a `user:M.C…` line, or
    /// a bare `M.C…` token.
    Localts,
    /// A Minecraft access token (JWT) file.
    Mca,
}

/// Detects the format of `text`, following the `CookieParser.FromText`
/// detection chain. `None` means the text is not a recognised import.
#[must_use]
pub fn detect_format(text: &str) -> Option<CookieFormat> {
    let normalized = normalize_input(text);
    let trimmed = normalized.trim();
    if trimmed.contains('\t') && netscape::looks_like_netscape(trimmed) {
        return Some(CookieFormat::Netscape);
    }
    if localts::looks_like_localts(trimmed) {
        return Some(CookieFormat::Localts);
    }
    if header::looks_like_cookie_header(trimmed) {
        return Some(CookieFormat::CookieHeader);
    }
    if try_extract_mca_token(trimmed).is_some() {
        return Some(CookieFormat::Mca);
    }
    if trimmed.contains('\t') {
        return Some(CookieFormat::Netscape);
    }
    None
}

// --- Shared helpers (visible to the submodules and `accounts::import`) -------

/// Strips the BOM, normalises line endings, and converts space-separated
/// Netscape lines to tab-separated ones (`CookieParser.NormalizeInput`).
pub(crate) fn normalize_input(text: &str) -> String {
    let text = text
        .replace('\u{FEFF}', "")
        .replace("\r\n", "\n")
        .replace('\r', "\n");
    if text.contains('\t') || !netscape::looks_like_space_separated_netscape(&text) {
        return text;
    }
    netscape::convert_space_separated_netscape(&text)
}

/// The first line that is neither blank nor a comment, trimmed.
fn first_content_line(text: &str) -> Option<&str> {
    text.split('\n')
        .map(str::trim)
        .find(|line| !line.is_empty() && !is_comment_line(line))
}

/// Comments start with `#`, except the `#HttpOnly_` cookie prefix (any case).
fn is_comment_line(line: &str) -> bool {
    line.starts_with('#') && !has_http_only_prefix(line)
}

fn has_http_only_prefix(line: &str) -> bool {
    line.get(..HTTP_ONLY_PREFIX.len())
        .is_some_and(|prefix| prefix.eq_ignore_ascii_case(HTTP_ONLY_PREFIX))
}

fn strip_http_only_prefix(line: &str) -> &str {
    if has_http_only_prefix(line) {
        &line[HTTP_ONLY_PREFIX.len()..]
    } else {
        line
    }
}

fn cookie_key(domain: &str, name: &str) -> String {
    format!("{domain}\0{name}")
}

/// Prefix of a Localts/MSA refresh token (`M.C…`).
const MSA_TOKEN_PREFIX: &str = "M.C";

/// Cookie names that can authenticate a Microsoft session, matched
/// case-insensitively (`CookieParser.AUTH_COOKIE_NAMES`).
const AUTH_COOKIE_NAMES: [&str; 7] = [
    "__host-msaauthp",
    "__host-msaauth",
    "msaauthp",
    "msaauth",
    "mspauth",
    "mspprof",
    "wlssid",
];

/// `CookieParser.isAuthCookie`: case-insensitive membership in
/// [`AUTH_COOKIE_NAMES`].
fn is_auth_cookie(name: &str) -> bool {
    AUTH_COOKIE_NAMES
        .iter()
        .any(|candidate| name.eq_ignore_ascii_case(candidate))
}

/// At least one cookie, and either an auth-cookie entry among them or an
/// embedded refresh token in some cookie value — the invariant both cookie
/// formats share (`CookieParser.validateAuthCookies`).
fn validate_auth_cookies(cookies: BTreeMap<String, CookieEntry>) -> Result<ParsedCookies, String> {
    if cookies.is_empty() {
        return Err("Cookie file is empty.".to_owned());
    }
    let has_auth = cookies.values().any(|entry| is_auth_cookie(&entry.name));
    let embedded = extract_embedded_refresh(&cookies);
    if !has_auth && embedded.is_none() {
        return Err("Cookie file is missing Microsoft session cookies (__Host-MSAAUTHP / __Host-MSAAUTH / MSPAuth).".to_owned());
    }
    Ok(ParsedCookies {
        cookies,
        refresh_token: embedded.unwrap_or_default(),
        access_token: String::new(),
    })
}

/// Finds a refresh token embedded in a cookie value (`CookieParser.extractEmbeddedRefresh`):
/// the first value carrying an `M.C…`/`M.…`/`0.…` prefix yields the token run
/// up to the next whitespace, when it is refresh-token shaped.
fn extract_embedded_refresh(cookies: &BTreeMap<String, CookieEntry>) -> Option<String> {
    for entry in cookies.values() {
        let value = &entry.value;
        if value.trim().is_empty() {
            continue;
        }
        let Some(start) = index_of_token_prefix(value) else {
            continue;
        };
        let rest = &value[start..];
        let end = rest.find(['\n', '\r', ' ', '\t']).unwrap_or(rest.len());
        let token = &rest[..end];
        if looks_like_refresh_token(token) {
            return Some(token.to_owned());
        }
    }
    None
}

/// The first `M.C…`/`M.…`/`0.…` prefix position in `value`, in that priority
/// order (`CookieParser.indexOfTokenPrefix`).
fn index_of_token_prefix(value: &str) -> Option<usize> {
    value
        .find(MSA_TOKEN_PREFIX)
        .or_else(|| value.find("M."))
        .or_else(|| value.find("0."))
}

/// Whether `value` is shaped like a Microsoft refresh token
/// (`CookieParser.looksLikeRefreshToken`): an `M.C…`/`M.…`/`0.…` prefix with
/// length over 40, or a long opaque token. Minecraft access tokens (MCA JWTs)
/// are excluded so they route to the token importer, never the refresh grant.
fn looks_like_refresh_token(value: &str) -> bool {
    if value.starts_with(MSA_TOKEN_PREFIX) || value.starts_with("M.") || value.starts_with("0.") {
        return value.len() > 40;
    }
    if looks_like_mca_token_shape(value) {
        return false;
    }
    value.len() >= 80 && is_token_charset(value)
}

/// Whether `value` is shaped like a Minecraft access-token JWT (`eyJ…`).
/// Mirrors `CookieParser.looksLikeMinecraftAccessToken`, kept local to avoid a
/// `cookie` ↔ `import` module cycle.
fn looks_like_mca_token_shape(value: &str) -> bool {
    if !value.starts_with("eyJ") {
        return false;
    }
    let Some(first_dot) = value.find('.') else {
        return false;
    };
    first_dot > 3 && value[first_dot + 1..].find('.').is_some_and(|rel| rel > 0)
}

/// The mod's `[A-Za-z0-9._\-+=/*!$]+` full-match charset for opaque tokens.
fn is_token_charset(token: &str) -> bool {
    !token.is_empty()
        && token
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || b"._-+=/*!$".contains(&byte))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The FakeMcaJwt vector from the lunar-cookies test suite: payload with
    /// `xuid`, `profiles.mc`, `pfd` and `exp` claims.
    const MCA_TOKEN: &str = "eyJraWQiOiIwNDkxODEiLCJhbGciOiJSUzI1NiJ9.eyJ4dWlkIjoiMjUzMzI3NDkwOTA4NjQ3MCIsImFnZyI6IkFkdWx0Iiwic3ViIjoiZGEzMDdlYmMtNTU2Zi00YjNhLWIxY2EtODY0ZmZkZWRlNGI2IiwiYXV0aCI6IlhCT1giLCJucyI6ImRlZmF1bHQiLCJyb2xlcyI6W10sImlzcyI6ImF1dGhlbnRpY2F0aW9uIiwiZmxhZ3MiOlsibXVsdGlwbGF5ZXIiXSwicHJvZmlsZXMiOnsibWMiOiJjODEyYTU2NC1hOWRhLTQzN2YtYTMzYy1hMzI3NjBlMzE1NmYifSwicGxhdGZvcm0iOiJQQ19MQVVOQ0hFUiIsInRpZCI6IkU5OUIwIiwicGZkIjpbeyJ0eXBlIjoibWMiLCJpZCI6ImM4MTJhNTY0LWE5ZGEtNDM3Zi1hMzNjLWEzMjc2MGUzMTU2ZiIsIm5hbWUiOiJTdjJWb2lkN3ZoIn1dLCJ4aWQiOiIyNTMzMjc0OTA5MDg2NDcwIiwibmJmIjoxNzkwODMxMTA1LCJleHAiOjE3OTA5MTc1MDUsImlhdCI6MTc5MDgzMTEwNSwiYWlkIjoiMDAwMDAwMDAtMDAwMC0wMDAwLTAwMDAtMDAwMDQwMmI1MzI4In0.sig";

    #[test]
    fn detects_each_format() {
        assert_eq!(
            detect_format("login.live.com\tFALSE\t/\tTRUE\t1999999999\t__Host-MSAAUTHP\tv\n"),
            Some(CookieFormat::Netscape)
        );
        assert_eq!(
            detect_format("login.live.com FALSE / TRUE 1999999999 __Host-MSAAUTH v"),
            Some(CookieFormat::Netscape)
        );
        assert_eq!(
            detect_format("__Host-MSAAUTH=one; __Host-MSAAUTHP=two"),
            Some(CookieFormat::CookieHeader)
        );
        assert_eq!(
            detect_format("example:M.Csynthetic-token"),
            Some(CookieFormat::Localts)
        );
        assert_eq!(
            detect_format("{\"refreshToken\": \"M.Csynthetic-token\"}"),
            Some(CookieFormat::Localts)
        );
        assert_eq!(detect_format(MCA_TOKEN), Some(CookieFormat::Mca));
        assert_eq!(detect_format("not a supported account format"), None);
        assert_eq!(detect_format(""), None);
    }

    /// `CookieParser.fromText` checks Localts before the cookie header, so a
    /// `key=value` line whose value is a refresh token is Localts.
    #[test]
    fn detect_format_checks_localts_before_cookie_header() {
        assert_eq!(
            detect_format("refreshToken=M.Csynthetic-token"),
            Some(CookieFormat::Localts)
        );
        // A real cookie header still detects as CookieHeader.
        assert_eq!(
            detect_format("__Host-MSAAUTH=one; __Host-MSAAUTHP=two"),
            Some(CookieFormat::CookieHeader)
        );
    }

    /// `CookieParser.AUTH_COOKIE_NAMES`: all seven names authenticate,
    /// matched case-insensitively.
    #[test]
    fn validate_auth_cookies_accepts_the_mod_name_set_case_insensitively() {
        for name in [
            "__Host-MSAAUTHP",
            "__HOST-MSAAUTH",
            "MSAAuthP",
            "msaauth",
            "MSPAuth",
            "mspprof",
            "WLSSID",
        ] {
            let header = format!("{name}=value");
            let parsed = parse_cookie_header(&header)
                .unwrap_or_else(|error| panic!("{name} should authenticate: {error}"));
            assert_eq!(parsed.cookies.len(), 1, "{name}");
            assert!(parsed.refresh_token.is_empty(), "{name}");
        }
        // A name outside the set still fails.
        assert!(parse_cookie_header("ordinary=value").is_err());
    }

    /// `CookieParser.extractEmbeddedRefresh`: a refresh token embedded in a
    /// cookie value is attached, and rescues a file with no auth cookie name.
    #[test]
    fn validate_auth_cookies_extracts_embedded_refresh_tokens() {
        let token = format!("M.C{}", "x".repeat(41));
        // No auth cookie name, but the value embeds a refresh token.
        let parsed = parse_cookie_header(&format!("session=prefix{token} suffix"))
            .expect("embedded refresh token authenticates");
        assert_eq!(parsed.refresh_token, token);
        assert_eq!(parsed.cookies.len(), 1);
        // An auth cookie plus an embedded token keeps both.
        let parsed = parse_cookie_header(&format!("__Host-MSAAUTH=one; session={token}"))
            .expect("auth cookie with embedded token");
        assert_eq!(parsed.refresh_token, token);
        // Too short to be a refresh token: still rejected.
        assert!(parse_cookie_header("session=M.Cshort").is_err());
        // No auth cookie and no embedded token: rejected.
        assert!(parse_cookie_header("session=plain-value").is_err());
    }

    /// `Debug` is the logging path: cookie values and tokens must never
    /// appear in it, while non-sensitive metadata stays visible.
    #[test]
    fn debug_output_redacts_cookie_values_and_tokens() {
        let entry = CookieEntry {
            domain: "login.live.com".to_owned(),
            path: "/".to_owned(),
            secure: true,
            name: "__Host-MSAAUTHP".to_owned(),
            value: "SECRET-COOKIE-VALUE".to_owned(),
        };
        let entry_debug = format!("{entry:?}");
        assert!(
            !entry_debug.contains("SECRET-COOKIE-VALUE"),
            "cookie value leaked: {entry_debug}"
        );
        assert!(entry_debug.contains("login.live.com"));
        assert!(entry_debug.contains("__Host-MSAAUTHP"));

        let mut cookies = BTreeMap::new();
        cookies.insert(cookie_key("login.live.com", "__Host-MSAAUTHP"), entry);
        let parsed = ParsedCookies {
            cookies,
            refresh_token: "SECRET-REFRESH-TOKEN".to_owned(),
            access_token: "SECRET-ACCESS-TOKEN".to_owned(),
        };
        let debug = format!("{parsed:?}");
        for leaked in [
            "SECRET-COOKIE-VALUE",
            "SECRET-REFRESH-TOKEN",
            "SECRET-ACCESS-TOKEN",
            "refresh_token",
            "access_token",
        ] {
            assert!(
                !debug.contains(leaked),
                "{leaked} leaked into Debug: {debug}"
            );
        }
        assert!(debug.contains("login.live.com"), "domain missing: {debug}");
    }
}
