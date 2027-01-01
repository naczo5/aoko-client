//! The cookie SISU flow: browser session cookies → MCA token.
//!
//! Ported from `CookieAuth.CookiesToMcaViaSisuAsync` and the IAS
//! `cookiesToMcaViaSisuLeaf`. The flow GETs the SISU entry URL and follows
//! redirects by hand (the agent runs with redirects disabled), because the
//! Xbox access token rides in a redirect `Location` query parameter. Cookies
//! are sent per hop, selected by domain; ureq is built without its
//! cookie-store feature, so `Set-Cookie` headers across hops are not
//! accumulated — the IAS leaf flow behaves the same way.
//!
//! The encoded token in the final URL is base64; its payload embeds the XSTS
//! token and user hash for `rp://api.minecraftservices.com/`, which are then
//! exchanged for an MCA token through the shared chain.

use aoko_protocol::accounts::cookie::ParsedCookies;

use super::{agent_builder, AuthClient, AuthError, SISU_AUTH_URL, SISU_SERVICE};

/// Safety cap on redirect hops, matching the IAS `MAX_SISU_REDIRECTS`.
const MAX_SISU_REDIRECTS: usize = 8;

/// Exchanges parsed login cookies for an MCA token via the SISU redirect
/// chain, handing the extracted XSTS credentials to the shared chain.
pub(super) fn cookies_to_mca_via_sisu(
    client: &AuthClient,
    cookies: &ParsedCookies,
) -> Result<String, AuthError> {
    if cookie_header_for(cookies, "login.live.com").is_empty() {
        return Err(AuthError::InvalidToken(
            "no usable Microsoft authentication cookies were found".to_owned(),
        ));
    }

    // Redirects are followed by hand: the token rides in a Location header.
    let agent = agent_builder().redirects(0).build();
    let mut url = SISU_AUTH_URL.to_owned();
    let mut encoded: Option<String> = None;
    for _ in 0..MAX_SISU_REDIRECTS {
        let host = host_of(&url).to_owned();
        let cookie_header = cookie_header_for(cookies, &host);
        let mut request = agent
            .get(&url)
            .set(
                "Accept",
                "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8",
            )
            .set("Accept-Language", "en-US,en;q=0.8");
        if !cookie_header.is_empty() {
            request = request.set("Cookie", &cookie_header);
        }
        // A transport error's message embeds the URL, which here can carry
        // the access token — report the kind only, never the URL.
        let response = request.call().map_err(|error| match error {
            ureq::Error::Status(status, _) => AuthError::Api {
                service: SISU_SERVICE.to_owned(),
                status,
                message: "the cookies were rejected; they may be expired".to_owned(),
            },
            ureq::Error::Transport(transport) => AuthError::Http(format!(
                "{SISU_SERVICE}: network error ({})",
                transport.kind()
            )),
        })?;
        let status = response.status();
        if !is_redirect(status) {
            return Err(AuthError::Api {
                service: SISU_SERVICE.to_owned(),
                status,
                message: "expected a redirect".to_owned(),
            });
        }
        let Some(location) = response.header("Location") else {
            return Err(AuthError::Api {
                service: SISU_SERVICE.to_owned(),
                status,
                message: "redirect is missing the Location header".to_owned(),
            });
        };
        url = resolve_url(&url, location).map_err(AuthError::Http)?;
        if let Some(token) = extract_sisu_access_token(&url) {
            encoded = Some(token);
            break;
        }
    }

    let encoded = encoded.ok_or_else(|| {
        AuthError::InvalidToken(
            "no Xbox access token was returned; the Microsoft cookies may be expired".to_owned(),
        )
    })?;
    let (uhs, xsts) = parse_sisu_payload(&encoded)?;
    client.xsts_to_mca(&xsts, &uhs)
}

/// Whether `status` is a redirect this flow follows.
fn is_redirect(status: u16) -> bool {
    matches!(status, 301 | 302 | 303 | 307 | 308)
}

/// The host part of an absolute URL. Ports and userinfo are stripped; IPv6
/// literals are not special-cased (the flow only visits Microsoft hosts).
fn host_of(url: &str) -> &str {
    let after_scheme = url.split_once("://").map_or(url, |(_, rest)| rest);
    let end = after_scheme
        .find(['/', '?', '#'])
        .unwrap_or(after_scheme.len());
    let authority = &after_scheme[..end];
    let host = authority
        .rsplit_once('@')
        .map_or(authority, |(_, host)| host);
    host.split(':').next().unwrap_or(host)
}

/// Whether a cookie `domain` (possibly with a leading dot) covers `host`.
fn domain_matches(domain: &str, host: &str) -> bool {
    let domain = domain.trim().trim_start_matches('.').to_ascii_lowercase();
    let host = host.trim().to_ascii_lowercase();
    !domain.is_empty()
        && !host.is_empty()
        && (host == domain || host.ends_with(&format!(".{domain}")))
}

/// Builds the `Cookie` header for one hop: every cookie whose domain covers
/// `host`, as `name=value` pairs joined with `"; "`.
fn cookie_header_for(cookies: &ParsedCookies, host: &str) -> String {
    cookies
        .cookies
        .values()
        .filter(|entry| domain_matches(&entry.domain, host))
        .map(|entry| entry.pair())
        .collect::<Vec<_>>()
        .join("; ")
}

/// Resolves a redirect `Location` against the current URL: absolute URLs pass
/// through, `//host/...` keeps the scheme, `/path` keeps the origin, and a
/// relative path replaces the last path segment. Query strings on the base
/// are not special-cased.
///
/// Only `https` survives. Every hop carries the Microsoft cookies for its host,
/// so a `http://` Location would put them on the wire in the clear; the downgrade
/// is refused instead. The error never names the URL: a SISU `Location` can carry
/// the access token.
fn resolve_url(base: &str, location: &str) -> Result<String, String> {
    let location = location.trim();
    let (scheme, after_scheme) = base
        .split_once("://")
        .map_or(("https", base), |(scheme, rest)| (scheme, rest));
    let resolved = if location.contains("://") {
        location.to_owned()
    } else if let Some(rest) = location.strip_prefix("//") {
        format!("{scheme}://{rest}")
    } else {
        let authority_end = after_scheme.find('/').unwrap_or(after_scheme.len());
        let origin = format!("{scheme}://{}", &after_scheme[..authority_end]);
        if let Some(path) = location.strip_prefix('/') {
            format!("{origin}/{path}")
        } else {
            let base_path = &after_scheme[authority_end..];
            let directory = base_path
                .rsplit_once('/')
                .map_or("", |(directory, _)| directory);
            format!("{origin}{directory}/{location}")
        }
    };
    if resolved
        .get(..8)
        .is_some_and(|prefix| prefix.eq_ignore_ascii_case("https://"))
    {
        Ok(resolved)
    } else {
        Err("a redirect tried to leave https, so the cookies were not sent".to_owned())
    }
}

/// Extracts and URL-decodes the `accessToken` query parameter from a SISU
/// redirect URL, cutting at `&` or `#`. `None` when the URL carries none.
fn extract_sisu_access_token(url: &str) -> Option<String> {
    let start = url.find("accessToken=")? + "accessToken=".len();
    let raw = &url[start..];
    let end = raw.find(['&', '#']).unwrap_or(raw.len());
    Some(percent_decode(&raw[..end]))
}

/// URL-decodes a query component: `+` becomes a space and `%XX` sequences
/// decode as UTF-8 bytes. Invalid sequences pass through literal, matching
/// `Uri.UnescapeDataString`'s leniency.
fn percent_decode(value: &str) -> String {
    let bytes = value.as_bytes();
    let mut decoded = Vec::with_capacity(bytes.len());
    let mut index = 0;
    while index < bytes.len() {
        match bytes[index] {
            b'+' => {
                decoded.push(b' ');
                index += 1;
            }
            b'%' => match (
                hex_value(bytes.get(index + 1)),
                hex_value(bytes.get(index + 2)),
            ) {
                (Some(high), Some(low)) => {
                    decoded.push((high << 4) | low);
                    index += 3;
                }
                _ => {
                    decoded.push(b'%');
                    index += 1;
                }
            },
            byte => {
                decoded.push(byte);
                index += 1;
            }
        }
    }
    String::from_utf8_lossy(&decoded).into_owned()
}

/// The nibble value of an ASCII hex digit.
fn hex_value(byte: Option<&u8>) -> Option<u8> {
    match *byte? {
        digit @ b'0'..=b'9' => Some(digit - b'0'),
        digit @ b'a'..=b'f' => Some(digit - b'a' + 10),
        digit @ b'A'..=b'F' => Some(digit - b'A' + 10),
        _ => None,
    }
}

/// Decodes standard base64 (the url-safe alphabet is also accepted), ignoring
/// whitespace and tolerating missing padding — .NET's
/// `Convert.FromBase64String` after `CookieAuth.PadBase64`.
fn decode_base64(value: &str) -> Option<Vec<u8>> {
    let mut output = Vec::with_capacity(value.len() * 3 / 4);
    let mut accumulator: u32 = 0;
    let mut bits: u32 = 0;
    for byte in value.bytes() {
        let sextet = match byte {
            b'A'..=b'Z' => byte - b'A',
            b'a'..=b'z' => byte - b'a' + 26,
            b'0'..=b'9' => byte - b'0' + 52,
            b'+' | b'-' => 62,
            b'/' | b'_' => 63,
            b'=' => break,
            b' ' | b'\t' | b'\r' | b'\n' => continue,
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

/// The error for a SISU payload that does not match the expected shape.
fn sisu_parse_error() -> AuthError {
    AuthError::Parse("unable to parse the SISU XSTS payload".to_owned())
}

/// Decodes the SISU `accessToken` parameter and extracts the XSTS user hash
/// and token from its payload: `(uhs, xsts)`.
fn parse_sisu_payload(encoded: &str) -> Result<(String, String), AuthError> {
    let bytes = decode_base64(encoded)
        .ok_or_else(|| AuthError::Parse("the SISU access token was not valid base64".to_owned()))?;
    let decoded = String::from_utf8_lossy(&bytes);
    extract_xsts_parts(&decoded)
}

/// Extracts `(uhs, xsts)` from a decoded SISU payload, following
/// `CookieAuth.CookiesToMcaViaSisuAsync`'s marker search: the XSTS response
/// for `rp://api.minecraftservices.com/` embeds `DisplayClaims.xui[0].uhs`
/// and `Token`.
fn extract_xsts_parts(decoded: &str) -> Result<(String, String), AuthError> {
    const RP_MARKER: &str = "\"rp://api.minecraftservices.com/\",";
    const UHS_MARKER: &str = "{\"DisplayClaims\":{\"xui\":[{\"uhs\":\"";
    const TOKEN_MARKER: &str = "\"Token\":\"";

    let rp = decoded.find(RP_MARKER).ok_or_else(sisu_parse_error)?;
    let slice = &decoded[rp..];
    let uhs_start = slice.find(UHS_MARKER).ok_or_else(sisu_parse_error)? + UHS_MARKER.len();
    let token_start = slice.find(TOKEN_MARKER).ok_or_else(sisu_parse_error)? + TOKEN_MARKER.len();
    let uhs = slice[uhs_start..].split('"').next().unwrap_or_default();
    let xsts = slice[token_start..].split('"').next().unwrap_or_default();
    if uhs.is_empty() || xsts.is_empty() {
        return Err(sisu_parse_error());
    }
    Ok((uhs.to_owned(), xsts.to_owned()))
}

#[cfg(test)]
mod tests {
    use super::*;
    use aoko_protocol::accounts::cookie::CookieEntry;
    use std::collections::BTreeMap;

    fn entry(domain: &str, name: &str, value: &str) -> CookieEntry {
        CookieEntry {
            domain: domain.to_owned(),
            path: "/".to_owned(),
            secure: true,
            name: name.to_owned(),
            value: value.to_owned(),
        }
    }

    fn parsed(entries: &[CookieEntry]) -> ParsedCookies {
        let mut cookies = BTreeMap::new();
        for entry in entries {
            cookies.insert(format!("{}\0{}", entry.domain, entry.name), entry.clone());
        }
        ParsedCookies {
            cookies,
            refresh_token: String::new(),
            access_token: String::new(),
        }
    }

    #[test]
    fn domain_matching_covers_subdomains_and_leading_dots() {
        assert!(domain_matches("login.live.com", "login.live.com"));
        assert!(domain_matches(".live.com", "login.live.com"));
        assert!(domain_matches("live.com", "LOGIN.LIVE.COM"));
        assert!(domain_matches("xboxlive.com", "sisu.xboxlive.com"));
        assert!(!domain_matches("live.com", "notlive.com"));
        assert!(!domain_matches("live.com", "live.com.evil.example"));
        assert!(!domain_matches("", "login.live.com"));
        assert!(!domain_matches("live.com", ""));
    }

    #[test]
    fn cookie_header_selects_by_host() {
        let cookies = parsed(&[
            entry("login.live.com", "__Host-MSAAUTHP", "p"),
            entry(".live.com", "MSPRequ", "q"),
            entry(".xboxlive.com", "XBL", "x"),
            entry("example.com", "other", "o"),
        ]);
        let login = cookie_header_for(&cookies, "login.live.com");
        assert!(login.contains("__Host-MSAAUTHP=p"), "{login}");
        assert!(login.contains("MSPRequ=q"), "{login}");
        assert!(!login.contains("XBL"), "{login}");
        assert!(!login.contains("other=o"), "{login}");
        assert_eq!(cookie_header_for(&cookies, "sisu.xboxlive.com"), "XBL=x");
        assert_eq!(cookie_header_for(&cookies, "example.com"), "other=o");
        assert_eq!(cookie_header_for(&cookies, "unrelated.dev"), "");
    }

    #[test]
    fn host_extraction_strips_scheme_port_and_path() {
        assert_eq!(host_of("https://login.live.com/path?x=1"), "login.live.com");
        assert_eq!(host_of("https://login.live.com:443/"), "login.live.com");
        assert_eq!(host_of("https://sisu.xboxlive.com"), "sisu.xboxlive.com");
        assert_eq!(host_of("login.live.com"), "login.live.com");
    }

    #[test]
    fn redirect_statuses_are_the_standard_set() {
        for status in [301, 302, 303, 307, 308] {
            assert!(is_redirect(status), "{status}");
        }
        for status in [200, 400, 401, 404, 500] {
            assert!(!is_redirect(status), "{status}");
        }
    }

    #[test]
    fn resolve_url_handles_every_location_shape() {
        let base = "https://sisu.xboxlive.com/connect/XboxLive/?state=login";
        assert_eq!(
            resolve_url(base, "https://login.live.com/ppsecure/post.srf?x=1").as_deref(),
            Ok("https://login.live.com/ppsecure/post.srf?x=1")
        );
        assert_eq!(
            resolve_url(base, "//login.live.com/x").as_deref(),
            Ok("https://login.live.com/x")
        );
        assert_eq!(
            resolve_url(base, "/next").as_deref(),
            Ok("https://sisu.xboxlive.com/next")
        );
        assert_eq!(
            resolve_url("https://host/a/b/c", "d").as_deref(),
            Ok("https://host/a/b/d")
        );
        assert_eq!(
            resolve_url("https://host", "d").as_deref(),
            Ok("https://host/d")
        );
        assert_eq!(
            resolve_url("https://host/", "d").as_deref(),
            Ok("https://host/d")
        );
    }

    /// A `Location` that leaves https is refused, and the refusal does not echo the
    /// URL it was given: that URL can carry the access token.
    #[test]
    fn resolve_url_refuses_a_plaintext_hop() {
        let base = "https://sisu.xboxlive.com/connect/XboxLive/?state=login";
        let refused = resolve_url(base, "http://login.live.com/x?accessToken=secret")
            .expect_err("http is refused");
        assert!(refused.contains("https"), "{refused}");
        assert!(!refused.contains("secret"), "{refused}");
        assert!(resolve_url(base, "//login.live.com/x").is_ok());
    }

    #[test]
    fn sisu_access_token_is_cut_and_url_decoded() {
        assert_eq!(
            extract_sisu_access_token("https://x/cb?accessToken=abc123&other=1").as_deref(),
            Some("abc123")
        );
        assert_eq!(
            extract_sisu_access_token("https://x/cb?accessToken=abc#frag").as_deref(),
            Some("abc")
        );
        assert_eq!(
            extract_sisu_access_token("https://x/cb?accessToken=a%2Bb%3D").as_deref(),
            Some("a+b=")
        );
        assert_eq!(
            extract_sisu_access_token("https://x/cb?accessToken=a+b").as_deref(),
            Some("a b")
        );
        assert_eq!(extract_sisu_access_token("https://x/cb?other=1"), None);
    }

    #[test]
    fn percent_decode_is_lenient() {
        assert_eq!(percent_decode("a%2Fb%3D"), "a/b=");
        assert_eq!(percent_decode("100%25"), "100%");
        assert_eq!(percent_decode("bad%"), "bad%");
        assert_eq!(percent_decode("bad%2"), "bad%2");
        assert_eq!(percent_decode("bad%zz"), "bad%zz");
        assert_eq!(percent_decode("%C3%A9"), "é");
    }

    #[test]
    fn base64_decoding_tolerates_padding_whitespace_and_url_safe_alphabet() {
        assert_eq!(
            decode_base64("aGVsbG8=").as_deref(),
            Some(b"hello".as_slice())
        );
        assert_eq!(
            decode_base64("aGVsbG8").as_deref(),
            Some(b"hello".as_slice())
        );
        assert_eq!(
            decode_base64("aGVs\nbG8=").as_deref(),
            Some(b"hello".as_slice())
        );
        // Url-safe alphabet: same bytes as "+/".
        assert_eq!(
            decode_base64("a-b_").as_deref(),
            decode_base64("a+b/").as_deref()
        );
        assert_eq!(decode_base64("!!"), None);
    }

    /// `extract_xsts_parts` on the decoded payload shape the SISU flow returns:
    /// the rp marker, then an object whose first field is `DisplayClaims`
    /// (the leading `{` in the uhs marker anchors that object start).
    #[test]
    fn xsts_parts_come_out_of_the_decoded_payload() {
        let decoded = "{\"IssueInstant\":\"2026-01-01T00:00:00Z\"}\"rp://api.minecraftservices.com/\",\
             {\"DisplayClaims\":{\"xui\":[{\"uhs\":\"user-hash\"}]},\"Token\":\"xsts-token-value\"}";
        assert_eq!(
            extract_xsts_parts(decoded).expect("parts"),
            ("user-hash".to_owned(), "xsts-token-value".to_owned())
        );

        assert!(extract_xsts_parts("{\"Token\":\"t\"}").is_err());
        assert!(
            extract_xsts_parts("\"rp://api.minecraftservices.com/\",{\"Token\":\"t\"}").is_err()
        );
        assert!(extract_xsts_parts(
            "\"rp://api.minecraftservices.com/\",{\"DisplayClaims\":{\"xui\":[{\"uhs\":\"u\"}]},\"Token\":\"\"}"
        )
        .is_err());
    }

    /// End to end through base64. The fixture is GNU base64 of
    /// `"rp://api.minecraftservices.com/",{"DisplayClaims":{"xui":[{"uhs":"U"}]},"Token":"T"}`.
    #[test]
    fn sisu_payload_round_trips_from_base64() {
        const ENCODED: &str = "InJwOi8vYXBpLm1pbmVjcmFmdHNlcnZpY2VzLmNvbS8iLHsiRGlzcGxheUNsYWltcyI6eyJ4dWkiOlt7InVocyI6IlUifV19LCJUb2tlbiI6IlQifQ==";
        assert_eq!(
            parse_sisu_payload(ENCODED).expect("payload"),
            ("U".to_owned(), "T".to_owned())
        );
        // Missing padding is tolerated, as PadBase64 produces.
        assert_eq!(
            parse_sisu_payload(ENCODED.trim_end_matches('=')).expect("payload"),
            ("U".to_owned(), "T".to_owned())
        );
        assert!(parse_sisu_payload("!!not-base64!!").is_err());
    }
}
