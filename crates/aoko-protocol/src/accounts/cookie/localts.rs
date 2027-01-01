//! Localts token file parsing: a JSON `refreshToken` field, a
//! `username:M.C…` / `key=M.C…` line, or a bare `M.C…` token.

use super::{looks_like_refresh_token, normalize_input, ParsedCookies};
use std::collections::BTreeMap;

/// Prefix of a Localts/MSA refresh token (`M.C…`).
const MSA_TOKEN_PREFIX: &str = "M.C";

/// Parses a Localts token file.
///
/// The result carries no cookies; the token lands in `refresh_token`. Returns
/// an error when no valid `M.C…` session token is present.
pub fn parse_localts(text: &str) -> Result<ParsedCookies, String> {
    let normalized = normalize_input(text);
    match extract_localts_token(normalized.trim()) {
        Some(token) if !token.trim().is_empty() => Ok(ParsedCookies {
            cookies: BTreeMap::new(),
            refresh_token: token,
            access_token: String::new(),
        }),
        _ => Err(
            "Localts input is missing a valid MSA session token (M.C... or username:M.C...)."
                .to_owned(),
        ),
    }
}

pub(super) fn looks_like_localts(text: &str) -> bool {
    if extract_json_refresh_token(text).is_some() {
        return true;
    }
    for line in text.split('\n') {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        if contains_localts(line) || is_localts_refresh_token(line) {
            return true;
        }
        if line.contains('\t') {
            continue;
        }
        if let Some(sep) = line.find(':') {
            if sep > 0 && is_localts_refresh_token(line[sep + 1..].trim()) {
                return true;
            }
        }
        // `CookieParser.looksLikeLocalts` accepts `key=value` lines whose
        // value is a refresh token (e.g. `refreshToken=M.C…`).
        if let Some(eq) = line.find('=') {
            if eq > 0 {
                let value = line[eq + 1..].trim();
                if is_localts_refresh_token(value) || looks_like_refresh_token(value) {
                    return true;
                }
            }
        }
    }
    false
}

/// Finds the `M.C…` refresh token in Localts input, or `None`.
fn extract_localts_token(text: &str) -> Option<String> {
    // JSON export: read the field directly so quotes and braces never leak
    // into the token.
    if let Some(token) = extract_json_refresh_token(text) {
        return Some(token);
    }
    for line in text.split('\n') {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') || contains_localts(line) {
            continue;
        }
        if let Some(value) = separated_token(line) {
            return Some(value.to_owned());
        }
    }
    // Bare token anywhere in the text: the `M.C` run up to the next whitespace.
    let start = text.find(MSA_TOKEN_PREFIX)?;
    let rest = &text[start..];
    let end = rest.find(['\n', '\r', ' ', '\t']).unwrap_or(rest.len());
    Some(rest[..end].to_owned())
}

/// The value after the first `:` or `=` separator, when it is an `M.C…` token.
fn separated_token(line: &str) -> Option<&str> {
    for sep in [line.find(':'), line.find('=')].into_iter().flatten() {
        if sep > 0 {
            let value = line[sep + 1..].trim();
            if is_localts_refresh_token(value) {
                return Some(value);
            }
        }
    }
    None
}

/// Reads `refreshToken` from a JSON export when it holds an `M.C…` token.
fn extract_json_refresh_token(text: &str) -> Option<String> {
    let value = serde_json::from_str::<serde_json::Value>(text).ok()?;
    let token = value.get("refreshToken")?.as_str()?.trim();
    if is_localts_refresh_token(token) {
        Some(token.to_owned())
    } else {
        None
    }
}

fn is_localts_refresh_token(value: &str) -> bool {
    value.starts_with(MSA_TOKEN_PREFIX)
}

/// Case-insensitive `contains("Localts")`, as the C# detection uses.
fn contains_localts(text: &str) -> bool {
    text.to_ascii_lowercase().contains("localts")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_localts_labeled_and_bare_tokens() {
        let labeled = parse_localts("0123456789abcdef0123456789ab\nexample:M.Csynthetic-token")
            .expect("labeled token");
        assert_eq!(labeled.refresh_token, "M.Csynthetic-token");
        assert!(labeled.cookies.is_empty());

        let bare = parse_localts("M.Csynthetic-token").expect("bare token");
        assert_eq!(bare.refresh_token, "M.Csynthetic-token");
    }

    #[test]
    fn parses_localts_json_refresh_token() {
        let parsed =
            parse_localts("{\"refreshToken\": \"M.Csynthetic-token\"}").expect("json localts");
        assert_eq!(parsed.refresh_token, "M.Csynthetic-token");
        assert!(parsed.cookies.is_empty());
    }

    #[test]
    fn localts_rejects_input_without_a_token() {
        assert!(parse_localts("{}").is_err());
        assert!(parse_localts("{\"refreshToken\": 42}").is_err());
        assert!(parse_localts("no token here").is_err());
    }

    /// The mod's `=` branch in `looksLikeLocalts`: a `key=value` line whose
    /// value is a refresh token counts as Localts.
    #[test]
    fn looks_like_localts_accepts_key_value_refresh_tokens() {
        assert!(looks_like_localts("refreshToken=M.Csynthetic-token"));
        // Long opaque token values count too (`looksLikeRefreshToken`).
        let opaque = format!("key={}", "a".repeat(80));
        assert!(looks_like_localts(&opaque));
        // A key=value line without a token value is not Localts.
        assert!(!looks_like_localts("refreshToken=not-a-token"));
        assert!(!looks_like_localts(
            "__Host-MSAAUTH=one; __Host-MSAAUTHP=two"
        ));
    }
}
