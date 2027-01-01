//! Minecraft access token (MCA JWT) detection in free-form text.

use crate::accounts::jwt;

/// Extracts a Minecraft access token (MCA JWT) from free-form text.
///
/// Finds JWT-shaped candidates (three base64url parts, header starting `eyJ`)
/// anywhere in the text — so `Bearer …` prefixes and JSON wrappers work — and
/// returns the first whose payload carries a Minecraft profile: a `profiles.mc`
/// string or a `pfd` array entry with `type` = `"mc"`. Tab-separated input is
/// always a cookie file, never a token.
#[must_use]
pub fn try_extract_mca_token(text: &str) -> Option<String> {
    if text.trim().is_empty() || text.contains('\t') {
        return None;
    }
    jwt::find_candidates(text)
        .into_iter()
        .find(|candidate| is_minecraft_access_token(candidate))
        .map(str::to_owned)
}

/// Whether `token` is a Minecraft access token: three parts, a decodable JSON
/// payload, and a Minecraft profile claim. Unlike the C# parser this does not
/// also require an `xuid`/`xid` claim; the mc profile is the signal.
fn is_minecraft_access_token(token: &str) -> bool {
    if token.split('.').count() != 3 {
        return false;
    }
    let Some(payload) = jwt::decode_payload(token) else {
        return false;
    };
    has_mc_profile(&payload)
}

/// The Minecraft profile claim: a non-empty `profiles.mc` string, or a `pfd`
/// array entry whose `type` is `"mc"`.
fn has_mc_profile(payload: &serde_json::Value) -> bool {
    let profiles_mc = payload
        .get("profiles")
        .and_then(|profiles| profiles.get("mc"))
        .and_then(|mc| mc.as_str())
        .is_some_and(|mc| !mc.trim().is_empty());
    if profiles_mc {
        return true;
    }
    payload
        .get("pfd")
        .and_then(|pfd| pfd.as_array())
        .is_some_and(|entries| {
            entries.iter().any(|entry| {
                entry
                    .get("type")
                    .and_then(|kind| kind.as_str())
                    .is_some_and(|kind| kind.eq_ignore_ascii_case("mc"))
            })
        })
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The FakeMcaJwt vector from the lunar-cookies test suite: payload with
    /// `xuid`, `profiles.mc`, `pfd` and `exp` claims.
    const MCA_TOKEN: &str = "eyJraWQiOiIwNDkxODEiLCJhbGciOiJSUzI1NiJ9.eyJ4dWlkIjoiMjUzMzI3NDkwOTA4NjQ3MCIsImFnZyI6IkFkdWx0Iiwic3ViIjoiZGEzMDdlYmMtNTU2Zi00YjNhLWIxY2EtODY0ZmZkZWRlNGI2IiwiYXV0aCI6IlhCT1giLCJucyI6ImRlZmF1bHQiLCJyb2xlcyI6W10sImlzcyI6ImF1dGhlbnRpY2F0aW9uIiwiZmxhZ3MiOlsibXVsdGlwbGF5ZXIiXSwicHJvZmlsZXMiOnsibWMiOiJjODEyYTU2NC1hOWRhLTQzN2YtYTMzYy1hMzI3NjBlMzE1NmYifSwicGxhdGZvcm0iOiJQQ19MQVVOQ0hFUiIsInRpZCI6IkU5OUIwIiwicGZkIjpbeyJ0eXBlIjoibWMiLCJpZCI6ImM4MTJhNTY0LWE5ZGEtNDM3Zi1hMzNjLWEzMjc2MGUzMTU2ZiIsIm5hbWUiOiJTdjJWb2lkN3ZoIn1dLCJ4aWQiOiIyNTMzMjc0OTA5MDg2NDcwIiwibmJmIjoxNzkwODMxMTA1LCJleHAiOjE3OTA5MTc1MDUsImlhdCI6MTc5MDgzMTEwNSwiYWlkIjoiMDAwMDAwMDAtMDAwMC0wMDAwLTAwMDAtMDAwMDQwMmI1MzI4In0.sig";

    #[test]
    fn extracts_mca_token_from_bare_bearer_and_json_wrappers() {
        assert_eq!(try_extract_mca_token(MCA_TOKEN).as_deref(), Some(MCA_TOKEN));
        let bearer = format!("Bearer {MCA_TOKEN}");
        assert_eq!(try_extract_mca_token(&bearer).as_deref(), Some(MCA_TOKEN));
        let wrapped = format!("{{\"mcToken\":\"{MCA_TOKEN}\"}}");
        assert_eq!(try_extract_mca_token(&wrapped).as_deref(), Some(MCA_TOKEN));
    }

    #[test]
    fn mca_detection_checks_the_payload_claims() {
        // `pfd` type=mc without profiles.mc also counts.
        const PFD_TOKEN: &str = "eyJhbGciOiJub25lIn0.eyJwZmQiOlt7InR5cGUiOiJtYyIsImlkIjoiYzgxMmE1NjQtYTlkYS00MzdmLWEzM2MtYTMyNzYwZTMxNTZmIiwibmFtZSI6IlN2MlZvaWQ3dmgifV0sImV4cCI6MTc5MDkxNzUwNX0.sig";
        assert_eq!(try_extract_mca_token(PFD_TOKEN).as_deref(), Some(PFD_TOKEN));

        // The lunar-cookies rejection vector: xuid + exp, no mc profile.
        const NO_PROFILE: &str =
            "eyJhbGciOiJub25lIn0.eyJ4dWlkIjoiMjUzNTQ0Mzk5NTU5MTg5NiIsImV4cCI6MTc4Njk2OTEyOX0.sig";
        assert!(try_extract_mca_token(NO_PROFILE).is_none());
        // Payload that is not JSON.
        assert!(try_extract_mca_token("eyJhbGciOiJub25lIn0.bm90IGpzb24.sig").is_none());
        assert!(try_extract_mca_token("not a token").is_none());
        // Tab-separated input is a cookie file, never a token.
        assert!(try_extract_mca_token(&format!("{MCA_TOKEN}\tx")).is_none());
    }
}
