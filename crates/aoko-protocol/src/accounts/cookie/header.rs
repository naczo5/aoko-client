//! Semicolon-separated cookie header parsing (`name=value; name2=value2`).

use std::collections::BTreeMap;

use super::{cookie_key, normalize_input, validate_auth_cookies, CookieEntry, ParsedCookies};

/// Domain cookie-header imports are filed under, matching the C# parser.
const COOKIE_HEADER_DOMAIN: &str = "login.live.com";

/// Parses a semicolon-separated cookie header (`name=value; name2=value2`).
///
/// Entries are filed under `login.live.com` with path `/` and `secure` set,
/// matching the C# parser.
pub fn parse_cookie_header(text: &str) -> Result<ParsedCookies, String> {
    let normalized = normalize_input(text);
    let mut cookies = BTreeMap::new();
    for segment in normalized.trim().split(';') {
        let segment = segment.trim();
        if segment.is_empty() {
            continue;
        }
        let Some(eq) = segment.find('=') else {
            continue;
        };
        if eq == 0 {
            continue;
        }
        let name = segment[..eq].trim();
        let value = segment[eq + 1..].trim();
        if name.is_empty() {
            continue;
        }
        cookies.insert(
            cookie_key(COOKIE_HEADER_DOMAIN, name),
            CookieEntry {
                domain: COOKIE_HEADER_DOMAIN.to_owned(),
                path: "/".to_owned(),
                secure: true,
                name: name.to_owned(),
                value: value.to_owned(),
            },
        );
    }
    validate_auth_cookies(cookies)
}

/// `CookieParser.looksLikeCookieHeader`: without a `;`, EVERY line must be a
/// blank, a comment, or a `name=value` entry (`allMatch`, not `anyMatch`).
pub(super) fn looks_like_cookie_header(text: &str) -> bool {
    if text.contains('\t') || !text.contains('=') {
        return false;
    }
    if text.contains(';') {
        return true;
    }
    text.split('\n').all(|line| {
        let line = line.trim();
        line.is_empty() || line.starts_with('#') || line.contains('=')
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_cookie_header() {
        let parsed = parse_cookie_header("__Host-MSAAUTH=one; __Host-MSAAUTHP=two; other=three")
            .expect("cookie header");
        assert_eq!(parsed.cookies.len(), 3);
        let entry = &parsed.cookies[&cookie_key("login.live.com", "__Host-MSAAUTH")];
        assert_eq!(entry.value, "one");
        assert_eq!(entry.domain, "login.live.com");
        assert_eq!(entry.path, "/");
        assert!(entry.secure);
        assert!(parsed.refresh_token.is_empty());
    }

    #[test]
    fn cookie_header_rejects_missing_auth_cookie() {
        assert!(parse_cookie_header("ordinary=value; second=value").is_err());
        assert!(parse_cookie_header("").is_err());
        assert!(parse_cookie_header("no-equals-sign").is_err());
    }

    /// Without a `;`, the mod requires ALL lines to look like header entries
    /// (`allMatch`): one unrelated line disqualifies the text.
    #[test]
    fn looks_like_cookie_header_requires_all_lines_to_match() {
        assert!(looks_like_cookie_header("__Host-MSAAUTH=one"));
        assert!(looks_like_cookie_header("# comment\n__Host-MSAAUTH=one\n"));
        assert!(!looks_like_cookie_header(
            "__Host-MSAAUTH=one\nnot a header line"
        ));
        // The `;` short-circuit still applies.
        assert!(looks_like_cookie_header("__Host-MSAAUTH=one; x=y\njunk"));
        // Tab-separated text is never a cookie header.
        assert!(!looks_like_cookie_header("a=b\tc=d"));
    }
}
