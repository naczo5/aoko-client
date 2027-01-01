//! Unified import detection: record splitting, token extraction, and record
//! classification. Ported from the IAS mod (Account-Switcher-with-Cookies):
//! `TokenImporter`, `CookieParser.splitRecords`, `detectType`, `isImportFile`.

use super::cookie::normalize_input;

/// The detected type of an import record.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ImportType {
    /// Browser cookie export (Netscape or header format).
    Cookie,
    /// Minecraft access token (JWT, starts with `eyJ`).
    AccessToken,
    /// Microsoft refresh token (`M.C…`, `M.…`, `0.…` or long opaque string).
    RefreshToken,
    /// Format not recognised.
    Unknown,
}

/// Splits multi-account import text into records. Port of
/// `CookieParser.splitRecords`: normalise, then split before each `Source:`
/// line, else each `# Netscape HTTP Cookie File` header, else `---` lines.
#[must_use]
pub fn split_records(text: &str) -> Vec<String> {
    let normalized = normalize_input(text);
    let trimmed = normalized.trim();
    if trimmed.is_empty() {
        return Vec::new();
    }
    // First rule yielding more than one part wins; all splits are pure.
    for parts in [
        split_on_lines(trimmed, is_source_header, false),
        split_on_lines(trimmed, is_netscape_header, false),
        split_on_lines(trimmed, is_dash_separator, true),
    ] {
        if parts.len() > 1 {
            return parts;
        }
    }
    vec![trimmed.to_owned()]
}

/// Extracts normalized tokens from raw text. Port of
/// `TokenImporter.extractValues`: `"mcToken": "…"` JSON fields first, then
/// non-blank lines or the whole text, deduplicated in first-seen order.
#[must_use]
pub fn extract_tokens(text: &str) -> Vec<String> {
    let text = text.trim();
    if text.is_empty() {
        return Vec::new();
    }
    let mut tokens = Vec::new();
    for value in mc_token_json_values(text) {
        add_if_token(&mut tokens, value);
    }
    if !tokens.is_empty() {
        return tokens;
    }
    let lines: Vec<&str> = text
        .split(['\n', '\r'])
        .map(str::trim)
        .filter(|line| !line.is_empty())
        .collect();
    if lines.len() > 1 {
        for line in lines {
            add_if_token(&mut tokens, line);
        }
    } else {
        add_if_token(&mut tokens, text);
    }
    tokens
}

/// Normalizes a raw token string. Port of `TokenImporter.normalizeToken`:
/// strips whitespace, double quotes, CR/LF, `MCToken `/`Bearer ` and
/// `username:` prefixes.
#[must_use]
pub fn normalize_token(raw: &str) -> String {
    let unquoted = unwrap_quotes(raw).replace(['\r', '\n'], "");
    let value = unquoted.trim();
    let value = remove_prefix_ci(value, "MCToken ");
    let value = remove_prefix_ci(value, "Bearer ");
    let value = strip_username_prefix(value);
    unwrap_quotes(value).trim().to_owned()
}

/// Whether a string looks like a usable import token, not a cookie TSV row
/// or header. Port of `TokenImporter.looksLikeImportToken`.
#[must_use]
pub fn looks_like_import_token(token: &str) -> bool {
    if token.trim().is_empty() || token.contains('\t') || token.starts_with('#') {
        return false;
    }
    let lower = token.to_lowercase();
    if ["thanks for choosing", "netscape", "http cookie file"]
        .into_iter()
        .any(|phrase| lower.contains(phrase))
    {
        return false;
    }
    if looks_like_mca_token(token) {
        return true;
    }
    if token.starts_with("M.C") || token.starts_with("M.") || token.starts_with("0.") {
        return token.len() > 40;
    }
    token.len() >= 80 && is_token_charset(token)
}

/// Whether a token is a Minecraft access token: an `eyJ` header then two
/// dots, each segment non-empty. Port of
/// `TokenImporter.looksLikeMinecraftAccessToken` (a shape check only).
#[must_use]
pub fn looks_like_mca_token(token: &str) -> bool {
    if !token.starts_with("eyJ") {
        return false;
    }
    let Some(first_dot) = token.find('.') else {
        return false;
    };
    first_dot > 3 && token[first_dot + 1..].find('.').is_some_and(|rel| rel > 0)
}

/// Detects the import type of a record. Port of `CookiePopupScreen.detectType`
/// (which returns translation keys; this returns the [`ImportType`] they map
/// to).
#[must_use]
pub fn detect_import_type(record: &str) -> ImportType {
    let lower = record.to_lowercase();
    // Cookie markers, exactly as `CookiePopupScreen.detectType` checks them.
    if [
        "__host-msaauth",
        "mspauth=",
        "\tmspauth\t",
        "\tmspauthp\t",
        "mspprof=",
    ]
    .into_iter()
    .any(|marker| lower.contains(marker))
    {
        return ImportType::Cookie;
    }
    let tokens = extract_tokens(record);
    if tokens.len() == 1 {
        let token = &tokens[0];
        if looks_like_mca_token(token) {
            return ImportType::AccessToken;
        }
        if token.starts_with("M.") || token.starts_with("0.") || token.len() > 40 {
            return ImportType::RefreshToken;
        }
    }
    ImportType::Unknown
}

/// Whether a file name is accepted for bulk import: `.txt`, `.json`,
/// `.cookies` or `.cookie` (any case), excluding `README.txt`. Port of
/// `IAS.isImportFile`; takes a name, not a path, so the check stays pure.
#[must_use]
pub fn is_import_file(name: &str) -> bool {
    if name.eq_ignore_ascii_case("README.txt") {
        return false;
    }
    let lower = name.to_lowercase();
    [".txt", ".json", ".cookies", ".cookie"]
        .into_iter()
        .any(|ext| lower.ends_with(ext))
}

/// `(?m)^Source\s*:` — a `Source:` metadata line (checker exports).
fn is_source_header(line: &str) -> bool {
    let Some(rest) = line.strip_prefix("Source") else {
        return false;
    };
    rest.trim_start_matches([' ', '\t', '\x0B', '\x0C', '\r'])
        .starts_with(':')
}

/// `(?m)^# Netscape HTTP Cookie File` — literal prefix at a line start.
fn is_netscape_header(line: &str) -> bool {
    line.starts_with("# Netscape HTTP Cookie File")
}

/// `(?m)^-{3,}\s*$` — three or more dashes and nothing else on the line.
fn is_dash_separator(line: &str) -> bool {
    let line = line.trim_end_matches([' ', '\t', '\x0B', '\x0C', '\r']);
    line.len() >= 3 && line.bytes().all(|byte| byte == b'-')
}

/// Splits `text` at each line matching `is_match`, returning non-blank
/// stripped parts. `consume` false: lookahead split (line starts the next
/// part); `consume` true: the matching line is dropped.
fn split_on_lines(text: &str, is_match: impl Fn(&str) -> bool, consume: bool) -> Vec<String> {
    let mut parts = Vec::new();
    let mut start = 0;
    let mut offset = 0;
    for line in text.split('\n') {
        let line_end = offset + line.len();
        if is_match(line) && (consume || offset > start) {
            parts.push(&text[start..offset]);
            start = if consume {
                (line_end + 1).min(text.len())
            } else {
                offset
            };
        }
        offset = line_end + 1;
    }
    parts.push(&text[start..]);
    parts
        .into_iter()
        .map(str::trim)
        .filter(|part| !part.is_empty())
        .map(str::to_owned)
        .collect()
}

/// Pushes the normalized `raw` onto `tokens` if it is a new import token.
fn add_if_token(tokens: &mut Vec<String>, raw: &str) {
    let token = normalize_token(raw);
    if looks_like_import_token(&token) && !tokens.contains(&token) {
        tokens.push(token);
    }
}

/// Finds `"mcToken": "…"` JSON values, matching `"mcToken"\s*:\s*"([^"]+)"`.
fn mc_token_json_values(text: &str) -> Vec<&str> {
    const KEY: &str = "\"mcToken\"";
    let mut values = Vec::new();
    let mut from = 0;
    while from < text.len() {
        let Some(rel) = text[from..].find(KEY) else {
            break;
        };
        let key_start = from + rel;
        if let Some((value, end)) = parse_mc_token_field(text, key_start + KEY.len()) {
            values.push(value);
            from = end;
        } else {
            from = key_start + 1; // failed match: resume one char later
        }
    }
    values
}

/// Matches `\s*:\s*"([^"]+)"` after a `"mcToken"` key; returns value + end.
fn parse_mc_token_field(text: &str, mut cursor: usize) -> Option<(&str, usize)> {
    let bytes = text.as_bytes();
    cursor = skip_java_whitespace(bytes, cursor);
    if bytes.get(cursor) != Some(&b':') {
        return None;
    }
    cursor = skip_java_whitespace(bytes, cursor + 1);
    if bytes.get(cursor) != Some(&b'"') {
        return None;
    }
    let value_start = cursor + 1;
    let rel_end = text[value_start..].find('"')?;
    if rel_end == 0 {
        return None;
    }
    let value_end = value_start + rel_end;
    Some((&text[value_start..value_end], value_end + 1))
}

/// Advances past Java regex `\s` bytes: `[ \t\n\x0B\f\r]`.
fn skip_java_whitespace(bytes: &[u8], mut cursor: usize) -> usize {
    while cursor < bytes.len()
        && matches!(bytes[cursor], b' ' | b'\t' | b'\n' | 0x0B | 0x0C | b'\r')
    {
        cursor += 1;
    }
    cursor
}

/// Trims `value` and removes one layer of surrounding double quotes
/// (`TokenImporter.unwrap`: double quotes only, single quotes are kept).
fn unwrap_quotes(value: &str) -> &str {
    let value = value.trim();
    let bytes = value.as_bytes();
    if bytes.len() >= 2 && bytes[0] == b'"' && bytes[bytes.len() - 1] == b'"' {
        return &value[1..value.len() - 1];
    }
    value
}

/// Trims `value` and removes `prefix` case-insensitively when present.
fn remove_prefix_ci<'a>(value: &'a str, prefix: &str) -> &'a str {
    let value = value.trim();
    match value.get(..prefix.len()) {
        Some(head) if head.eq_ignore_ascii_case(prefix) => value[prefix.len()..].trim(),
        _ => value,
    }
}

/// Strips a `username:` prefix when the tail looks like a token.
fn strip_username_prefix(value: &str) -> &str {
    let Some(colon) = value.find(':') else {
        return value;
    };
    if colon == 0 || colon >= value.len() - 1 {
        return value;
    }
    let prefix = &value[..colon];
    let rest = value[colon + 1..].trim();
    if rest.is_empty() {
        return value;
    }
    let email_or_name = prefix.contains('@') || prefix.len() <= 32;
    if email_or_name && looks_like_import_token(rest) {
        return rest;
    }
    if rest.starts_with("M.") || rest.starts_with("0.") || looks_like_mca_token(rest) {
        return rest;
    }
    value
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

    const MCA: &str = "eyJhbGciOiJub25lIn0.eyJzdWIiOiIxMjM0IiwibmFtZSI6IlN0ZXZlIn0.sig";
    const REFRESH: &str = "M.C0123456789abcdef0123456789abcdef0123456789abcdef";
    const ROW: &str = "login.live.com\tFALSE\t/\tTRUE\t1999999999\t__Host-MSAAUTH\tv";

    fn owned(parts: &[&str]) -> Vec<String> {
        parts.iter().map(|part| (*part).to_owned()).collect()
    }

    #[test]
    fn split_records_by_source_headers() {
        let one = format!("Source: one.txt\n{ROW}");
        let two = format!("Source: two.txt\n{ROW}");
        let text = format!("{one}\n{two}");
        assert_eq!(split_records(&text), owned(&[&one, &two]));
        // CRLF endings are normalised before splitting.
        let crlf = "Source:a\r\nx\r\nSource:b\r\ny";
        let expected = owned(&["Source:a\nx", "Source:b\ny"]);
        assert_eq!(split_records(crlf), expected);
    }

    #[test]
    fn split_records_by_netscape_headers() {
        let record = format!("# Netscape HTTP Cookie File\n{ROW}");
        let text = format!("{record}\n{record}");
        assert_eq!(split_records(&text), owned(&[&record, &record]));
    }

    #[test]
    fn split_records_dashes_and_single_input() {
        let text = "record one\n---\nrecord two\n-----   \nrecord three";
        let expected = owned(&["record one", "record two", "record three"]);
        assert_eq!(split_records(text), expected);
        // Edge separators leave no blank records, so nothing splits.
        assert_eq!(split_records("---\nonly\n---"), owned(&["---\nonly\n---"]));
        assert!(split_records("").is_empty());
        // A single header does not split anything; two dashes do not split.
        let single = "Source: only.txt\npayload";
        assert_eq!(split_records(single), owned(&[single]));
        assert_eq!(split_records("a\n--\nb"), owned(&["a\n--\nb"]));
    }

    #[test]
    fn extract_tokens_from_json_and_lines() {
        // `"mcToken"` JSON fields first; values normalised, duplicates collapse.
        let text = format!("{{\"mcToken\":\"{MCA}\", \"mcToken\": \"{REFRESH}\"}}");
        assert_eq!(extract_tokens(&text), owned(&[MCA, REFRESH]));
        let bearer = format!("{{\"mcToken\": \"Bearer {MCA}\"}}{{\"mcToken\":\"{MCA}\"}}");
        assert_eq!(extract_tokens(&bearer), owned(&[MCA]));
        assert!(extract_tokens("{\"mcToken\": \"short\"}").is_empty());
        // Multi-line: non-blank lines are candidates; rows and comments are not.
        let lines = format!("# Netscape HTTP Cookie File\n{ROW}\n{MCA}\n{REFRESH}");
        assert_eq!(extract_tokens(&lines), owned(&[MCA, REFRESH]));
        // CRLF endings split like the mod's String.lines().
        let crlf = format!("{MCA}\r\n{REFRESH}");
        assert_eq!(extract_tokens(&crlf), owned(&[MCA, REFRESH]));
        // Single line: the whole text is the candidate.
        assert_eq!(extract_tokens(MCA), owned(&[MCA]));
        assert!(extract_tokens("not a token").is_empty());
    }

    #[test]
    fn normalize_token_strips_prefixes_quotes_and_line_breaks() {
        assert_eq!(normalize_token("  Bearer abc  "), "abc");
        assert_eq!(normalize_token("bearer abc"), "abc");
        assert_eq!(normalize_token("MCToken abc"), "abc");
        assert_eq!(normalize_token("mctoken abc"), "abc");
        assert_eq!(normalize_token("\"abc\""), "abc");
        // Single quotes are kept: the mod unwraps double quotes only.
        assert_eq!(normalize_token("'abc'"), "'abc'");
        assert_eq!(normalize_token("abc\r\ndef"), "abcdef");
        // Username prefixes strip only when the tail is token-shaped, so URLs survive.
        let email = format!("user@example.com:{REFRESH}");
        assert_eq!(normalize_token(&email), REFRESH);
        assert_eq!(normalize_token(&format!("Steve:{REFRESH}")), REFRESH);
        assert_eq!(normalize_token(&format!("Steve:{MCA}")), MCA);
        assert_eq!(normalize_token("http://example.com"), "http://example.com");
    }

    #[test]
    fn looks_like_import_token_accepts_and_rejects() {
        assert!(looks_like_import_token(MCA));
        assert!(looks_like_import_token(REFRESH));
        assert!(looks_like_import_token(&format!("M.{}", "x".repeat(50))));
        assert!(looks_like_import_token(&format!("0.{}", "x".repeat(50))));
        assert!(looks_like_import_token(&"a1".repeat(40)));
        assert!(looks_like_import_token(&"._-+=/*!$".repeat(12)));
        assert!(!looks_like_import_token(""));
        assert!(!looks_like_import_token("a\tb"), "cookie TSV row");
        assert!(!looks_like_import_token("# Netscape HTTP Cookie File"));
        assert!(!looks_like_import_token("Thanks for choosing IAS"));
        // Prefix shapes under the 40-char bar.
        assert!(!looks_like_import_token(&format!("M.C{}", "x".repeat(30))));
        // Long but outside the charset, or under the 80-char bar.
        assert!(!looks_like_import_token(&format!("{}^", "a".repeat(80))));
        assert!(!looks_like_import_token(&"a".repeat(79)));
        // JWT shape violations: empty segment, empty payload, one dot only.
        assert!(!looks_like_import_token("eyJ.aaa.bbb"));
        assert!(!looks_like_import_token("eyJaaa..ccc"));
        assert!(!looks_like_import_token("eyJaaa.bbb"));
        assert!(!looks_like_mca_token("xeyJaaa.bbb.ccc"));
        assert!(looks_like_mca_token("eyJaaa.bbb.ccc.ddd"));
    }

    #[test]
    fn detect_type_classifies_cookie_records() {
        assert_eq!(detect_import_type(ROW), ImportType::Cookie);
        let header = "__Host-MSAAUTH=x; MSPAuth=y";
        assert_eq!(detect_import_type(header), ImportType::Cookie);
        assert_eq!(detect_import_type("MSPProf=x"), ImportType::Cookie);
        // Tab-surrounded mspauth/mspauthp cookie rows.
        let mspauth = "x\tmspauth\ty";
        let mspauthp = "x\tmspauthp\ty";
        assert_eq!(detect_import_type(mspauth), ImportType::Cookie);
        assert_eq!(detect_import_type(mspauthp), ImportType::Cookie);
        // A bare `mspauthp` word is not a marker: the mod checks the
        // tab-delimited `\tmspauthp\t` row form only.
        assert_eq!(detect_import_type("mspauthp"), ImportType::Unknown);
    }

    #[test]
    fn detect_type_classifies_token_and_unknown_records() {
        assert_eq!(detect_import_type(MCA), ImportType::AccessToken);
        let bearer = format!("Bearer {MCA}");
        assert_eq!(detect_import_type(&bearer), ImportType::AccessToken);
        assert_eq!(detect_import_type(REFRESH), ImportType::RefreshToken);
        let zero = format!("0.{}", "y".repeat(50));
        assert_eq!(detect_import_type(&zero), ImportType::RefreshToken);
        // Long opaque string: over 40 chars once extracted (80 to extract).
        let opaque = "a".repeat(80);
        assert_eq!(detect_import_type(&opaque), ImportType::RefreshToken);
        assert_eq!(detect_import_type("hello world"), ImportType::Unknown);
        assert_eq!(detect_import_type("M.Cshort"), ImportType::Unknown);
        // Several distinct tokens in one record is not a single-token import.
        let other = "eyJhbGciOiJub25lIn0.eyJzdWIiOiI1Njc4In0.sig";
        let multi = format!("{MCA}\n{other}");
        assert_eq!(detect_import_type(&multi), ImportType::Unknown);
    }

    #[test]
    fn import_file_names_match_the_mod_filter() {
        for accepted in ["accounts.txt", "tokens.JSON", "a.cookies", "b.cookie"] {
            assert!(is_import_file(accepted), "{accepted} should be accepted");
        }
        for rejected in ["README.txt", "readme.TXT", "notes.md", "tokens.json.bak"] {
            assert!(!is_import_file(rejected), "{rejected} should be rejected");
        }
    }
}
