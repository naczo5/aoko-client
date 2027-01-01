//! Minimal JWT inspection helpers for Minecraft access tokens.
//!
//! Ported from the claim readers in lunar-cookies `Core/CookieParser.cs` and
//! `Core/LunarAccountManager.cs`. Decoding only: signature verification stays
//! out of the protocol crate, because the import flow — not the token bytes —
//! establishes where a token came from.

/// Decodes the payload (middle section) of a JWT as JSON.
///
/// Accepts base64url with or without padding. Returns `None` when the token
/// has no middle section, the section is not base64url, or the decoded bytes
/// are not JSON.
#[must_use]
pub fn decode_payload(token: &str) -> Option<serde_json::Value> {
    let section = token.split('.').nth(1)?;
    let bytes = decode_base64url(section)?;
    serde_json::from_slice(&bytes).ok()
}

/// Reads a string claim from the token payload, e.g. `xuid` or `name`.
#[must_use]
pub fn read_string_claim(token: &str, claim: &str) -> Option<String> {
    decode_payload(token)?
        .get(claim)?
        .as_str()
        .map(str::to_owned)
}

/// Reads the `exp` claim as a unix timestamp (seconds).
///
/// Numeric claims are read directly; string claims (e.g. `"exp":
/// "1790917505"`) are parsed after trimming whitespace, matching the C#
/// reader. Returns `None` when the claim is absent or neither numeric nor a
/// parseable integer string.
#[must_use]
pub fn read_expiry(token: &str) -> Option<i64> {
    let payload = decode_payload(token)?;
    let exp = payload.get("exp")?;
    exp.as_i64()
        .or_else(|| exp.as_f64().map(|value| value as i64))
        .or_else(|| {
            exp.as_str()
                .and_then(|value| value.trim().parse::<i64>().ok())
        })
}

/// Finds JWT-shaped candidates in free-form text: `eyJ` followed by three
/// base64url parts separated by dots. This mirrors the C# parser's candidate
/// regex and is what lets `Bearer …` prefixes and JSON wrappers work.
pub(crate) fn find_candidates(text: &str) -> Vec<&str> {
    let bytes = text.as_bytes();
    let mut candidates = Vec::new();
    let mut index = 0;
    while index + 3 <= bytes.len() {
        if &bytes[index..index + 3] == b"eyJ" {
            if let Some(end) = candidate_end(text, index) {
                candidates.push(&text[index..end]);
                index = end;
                continue;
            }
        }
        index += 1;
    }
    candidates
}

/// The end of a JWT candidate starting at `start`, if the text there matches
/// `eyJ[A-Za-z0-9_-]*\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+`.
fn candidate_end(text: &str, start: usize) -> Option<usize> {
    let bytes = text.as_bytes();
    // Header: `eyJ` plus any further base64url chars (possibly none).
    let mut cursor = start + 3;
    while cursor < bytes.len() && is_base64url_byte(bytes[cursor]) {
        cursor += 1;
    }
    // Payload and signature: one or more base64url chars each, dot-separated.
    for _ in 0..2 {
        if cursor >= bytes.len() || bytes[cursor] != b'.' {
            return None;
        }
        cursor += 1;
        let group_start = cursor;
        while cursor < bytes.len() && is_base64url_byte(bytes[cursor]) {
            cursor += 1;
        }
        if cursor == group_start {
            return None;
        }
    }
    Some(cursor)
}

fn is_base64url_byte(byte: u8) -> bool {
    byte.is_ascii_alphanumeric() || byte == b'-' || byte == b'_'
}

/// Decodes base64url (RFC 4648 section 5; `+`/`/` also tolerated) into bytes.
///
/// `=` padding terminates the input; any other non-alphabet byte fails the
/// whole decode. Leftover bits that do not fill a byte are dropped, matching
/// the C# `DecodeBase64Url` padding behaviour.
fn decode_base64url(value: &str) -> Option<Vec<u8>> {
    let mut output = Vec::with_capacity(value.len() * 3 / 4);
    let mut accumulator: u32 = 0;
    let mut bits: u32 = 0;
    for byte in value.bytes() {
        let sextet = match byte {
            b'A'..=b'Z' => byte - b'A',
            b'a'..=b'z' => byte - b'a' + 26,
            b'0'..=b'9' => byte - b'0' + 52,
            b'-' | b'+' => 62,
            b'_' | b'/' => 63,
            b'=' => break,
            _ => return None,
        };
        accumulator = (accumulator << 6) | u32::from(sextet);
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            output.push((accumulator >> bits) as u8);
            accumulator &= (1 << bits) - 1;
        }
    }
    Some(output)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Header `{"alg":"none"}`, payload
    /// `{"sub":"1234","name":"Steve","exp":1790917505}`, placeholder signature.
    const TOKEN: &str =
        "eyJhbGciOiJub25lIn0.eyJzdWIiOiIxMjM0IiwibmFtZSI6IlN0ZXZlIiwiZXhwIjoxNzkwOTE3NTA1fQ.sig";

    #[test]
    fn decodes_the_payload_section() {
        let payload = decode_payload(TOKEN).expect("a valid JWT payload");
        assert_eq!(payload["sub"], "1234");
        assert_eq!(payload["name"], "Steve");
        assert_eq!(payload["exp"], 1_790_917_505_i64);
    }

    #[test]
    fn reads_string_claims_and_expiry() {
        assert_eq!(read_string_claim(TOKEN, "name").as_deref(), Some("Steve"));
        assert_eq!(read_string_claim(TOKEN, "sub").as_deref(), Some("1234"));
        assert!(read_string_claim(TOKEN, "missing").is_none());
        // A numeric claim is not a string claim.
        assert!(read_string_claim(TOKEN, "exp").is_none());
        assert_eq!(read_expiry(TOKEN), Some(1_790_917_505));
    }

    /// The C# reference accepts string `exp` claims, e.g. `"exp":
    /// "1790917505"`, so the reader must parse them too.
    #[test]
    fn reads_string_exp_claims() {
        // Payload `{"exp":"1790917505"}`.
        const STRING_EXP: &str = "eyJhbGciOiJub25lIn0.eyJleHAiOiIxNzkwOTE3NTA1In0.sig";
        assert_eq!(read_expiry(STRING_EXP), Some(1_790_917_505));

        // Payload `{"exp":" 1790917505 "}`: surrounding whitespace is tolerated.
        const PADDED_EXP: &str = "eyJhbGciOiJub25lIn0.eyJleHAiOiIgMTc5MDkxNzUwNSAifQ.sig";
        assert_eq!(read_expiry(PADDED_EXP), Some(1_790_917_505));

        // Payload `{"exp":"soon"}`: a non-numeric string is still rejected.
        const BAD_EXP: &str = "eyJhbGciOiJub25lIn0.eyJleHAiOiJzb29uIn0.sig";
        assert_eq!(read_expiry(BAD_EXP), None);
    }

    #[test]
    fn tolerates_base64url_padding() {
        // Payload `{"a":1}`, padded.
        let payload = decode_payload("h.eyJhIjoxfQ==.s").expect("padded payload");
        assert_eq!(payload["a"], 1);
    }

    #[test]
    fn rejects_malformed_tokens() {
        assert!(decode_payload("not-a-jwt").is_none());
        assert!(decode_payload("a.!$$.c").is_none());
        // `bm90IGpzb24` decodes to "not json".
        assert!(decode_payload("a.bm90IGpzb24.c").is_none());
        assert!(read_expiry("not-a-jwt").is_none());
        assert!(read_string_claim("not-a-jwt", "name").is_none());
    }

    #[test]
    fn finds_candidates_inside_wrappers() {
        assert_eq!(find_candidates(TOKEN), vec![TOKEN]);
        let bearer = format!("Bearer {TOKEN}");
        assert_eq!(find_candidates(&bearer), vec![TOKEN]);
        let wrapped = format!("{{\"mcToken\":\"{TOKEN}\"}}");
        assert_eq!(find_candidates(&wrapped), vec![TOKEN]);
        assert!(find_candidates("no token here").is_empty());
        // A dot with no payload group is not a candidate.
        assert!(find_candidates("eyJ.sig").is_empty());
    }
}
