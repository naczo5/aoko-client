//! Netscape cookie export parsing, including the space-separated variant
//! `CookieParser.NormalizeInput` converts to tab-separated form.

use std::collections::BTreeMap;

use super::{
    cookie_key, first_content_line, is_comment_line, normalize_input, strip_http_only_prefix,
    validate_auth_cookies, CookieEntry, ParsedCookies,
};

/// Parses a Netscape cookie export.
///
/// Lines starting with `#` are comments, except the `#HttpOnly_` prefix, which
/// marks an HTTP-only cookie. Space-separated lines are converted to
/// tab-separated first, as `CookieParser.FromText` does. Lines with fewer than
/// six tab-separated fields are skipped, as `CookieParser.fromNetscape` does.
/// Returns an error when no usable cookie remains or no auth cookie / embedded
/// refresh token is present (`validate_auth_cookies`); the error never
/// echoes line content, which can carry token fragments.
pub fn parse_netscape(text: &str) -> Result<ParsedCookies, String> {
    let normalized = normalize_input(text);
    let mut cookies = BTreeMap::new();
    for line in normalized.split('\n') {
        let line = line.trim();
        if line.is_empty() || is_comment_line(line) {
            continue;
        }
        let line = strip_http_only_prefix(line);
        let parts: Vec<&str> = line.split('\t').collect();
        if parts.len() < 6 {
            continue;
        }
        let value = if parts.len() == 6 {
            String::new()
        } else {
            parts[6..].join("\t")
        };
        cookies.insert(
            cookie_key(parts[0], parts[5]),
            CookieEntry {
                domain: parts[0].to_owned(),
                path: parts[2].to_owned(),
                secure: parts[3].eq_ignore_ascii_case("TRUE"),
                name: parts[5].to_owned(),
                value,
            },
        );
    }
    validate_auth_cookies(cookies)
}

pub(super) fn looks_like_netscape(text: &str) -> bool {
    first_content_line(text)
        .is_some_and(|line| strip_http_only_prefix(line).split('\t').count() >= 6)
}

pub(super) fn looks_like_space_separated_netscape(text: &str) -> bool {
    first_content_line(text)
        .is_some_and(|line| split_space_netscape(strip_http_only_prefix(line)).is_some())
}

/// Rewrites space-separated Netscape lines as tab-separated; other lines pass
/// through unchanged.
pub(super) fn convert_space_separated_netscape(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for line in text.split('\n') {
        let stripped = line.trim();
        if stripped.is_empty() || is_comment_line(stripped) {
            out.push_str(line);
        } else if let Some((fields, value)) = split_space_netscape(strip_http_only_prefix(stripped))
        {
            out.push_str(&fields.join("\t"));
            if let Some(value) = value {
                out.push('\t');
                out.push_str(value);
            }
        } else {
            out.push_str(line);
        }
        out.push('\n');
    }
    out
}

/// Matches one space-separated Netscape line: domain, flag, path, secure flag,
/// expiry, name, then an optional value that may contain spaces. This is the
/// C# `SpaceNetscapeLine` regex without a regex dependency.
fn split_space_netscape(line: &str) -> Option<([&str; 6], Option<&str>)> {
    let mut fields = [""; 6];
    let mut rest = line;
    for slot in &mut fields {
        rest = rest.trim_start();
        let end = rest.find(char::is_whitespace).unwrap_or(rest.len());
        if end == 0 {
            return None;
        }
        *slot = &rest[..end];
        rest = &rest[end..];
    }
    if !is_true_false(fields[1]) || !is_true_false(fields[3]) {
        return None;
    }
    if fields[4].is_empty() || !fields[4].bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let value = rest.trim_start();
    Some((fields, (!value.is_empty()).then_some(value)))
}

fn is_true_false(field: &str) -> bool {
    field.eq_ignore_ascii_case("TRUE") || field.eq_ignore_ascii_case("FALSE")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_seven_field_netscape_export() {
        let parsed = parse_netscape(
            ".login.live.com\tTRUE\t/\tTRUE\t1999999999\tJSH\tvalue\n\
             login.live.com\tFALSE\t/\tTRUE\t1999999999\t__Host-MSAAUTHP\tauth-value\n",
        )
        .expect("netscape export");
        assert_eq!(parsed.cookies.len(), 2);
        let auth = &parsed.cookies[&cookie_key("login.live.com", "__Host-MSAAUTHP")];
        assert_eq!(auth.value, "auth-value");
        assert!(auth.secure);
        assert_eq!(auth.pair(), "__Host-MSAAUTHP=auth-value");
        assert!(parsed.refresh_token.is_empty());
        assert!(parsed.access_token.is_empty());
    }

    #[test]
    fn parses_http_only_prefixed_netscape_line() {
        let parsed = parse_netscape(
            "# Netscape HTTP Cookie File\n\
             #HttpOnly_login.live.com\tFALSE\t/\tTRUE\t1999999999\t__Host-MSAAUTHP\tauth-value\n",
        )
        .expect("http-only netscape");
        assert_eq!(parsed.cookies.len(), 1);
        let entry = parsed.cookies.values().next().expect("one cookie");
        assert_eq!(entry.domain, "login.live.com");
    }

    #[test]
    fn parses_space_separated_netscape_export() {
        let parsed =
            parse_netscape("login.live.com FALSE / TRUE 1999999999 __Host-MSAAUTH auth-value")
                .expect("space-separated netscape");
        assert_eq!(parsed.cookies.len(), 1);
        let entry = parsed.cookies.values().next().expect("one cookie");
        assert_eq!(entry.name, "__Host-MSAAUTH");
        assert_eq!(entry.value, "auth-value");
        assert!(entry.secure);
    }

    /// `CookieParser.extractEmbeddedRefresh` via the Netscape path: a file
    /// with no auth-cookie name is accepted when a value embeds a refresh
    /// token, which lands in `refresh_token`.
    #[test]
    fn parses_netscape_with_embedded_refresh_token() {
        let token = format!("M.C{}", "x".repeat(41));
        let line = format!(".live.com\tTRUE\t/\tTRUE\t1999999999\tsession\t{token}\n");
        let parsed = parse_netscape(&line).expect("embedded refresh token");
        assert_eq!(parsed.cookies.len(), 1);
        assert_eq!(parsed.refresh_token, token);
        assert!(parsed.access_token.is_empty());
    }

    #[test]
    fn netscape_skips_lines_with_fewer_than_six_fields() {
        // Short lines are skipped (`CookieParser.fromNetscape` continues),
        // not fatal: the valid auth line still parses.
        let parsed = parse_netscape(
            "bad-line-secret-token-fragment\n\
             login.live.com\tFALSE\t/\tTRUE\t1999999999\n\
             login.live.com\tFALSE\t/\tTRUE\t1999999999\t__Host-MSAAUTHP\tauth-value\n",
        )
        .expect("short lines are skipped");
        assert_eq!(parsed.cookies.len(), 1);
        let auth = &parsed.cookies[&cookie_key("login.live.com", "__Host-MSAAUTHP")];
        assert_eq!(auth.value, "auth-value");
    }

    #[test]
    fn netscape_rejects_missing_auth_cookie() {
        // Only short lines: nothing usable remains.
        assert!(parse_netscape("login.live.com\tFALSE\t/\tTRUE\t1999999999").is_err());
        // A valid line, but no auth cookie and no embedded refresh token.
        assert!(
            parse_netscape(".login.live.com\tTRUE\t/\tTRUE\t1999999999\tJSH\tvalue\n").is_err()
        );
        assert!(parse_netscape("").is_err());
    }

    /// Parse errors must never echo line content: the raw line can carry
    /// token fragments and must not reach an error message.
    #[test]
    fn error_never_reports_line_content() {
        let err = parse_netscape("bad-line-secret-token-fragment")
            .expect_err("the only line has a single field, so no cookies remain");
        assert!(
            !err.contains("secret-token-fragment"),
            "line content leaked: {err}"
        );
        assert!(!err.contains("bad-line"), "line content leaked: {err}");
    }
}
