//! The MSA → XBL → XSTS → MCA chain and the Localts refresh token flow.
//!
//! Ported from `CookieAuth.MsaToMcaAsync` / `ProfileFromRefreshTokenAsync`
//! and the IAS `MSAuth` equivalents. The RPS ticket prefix is `t=` for
//! Localts/Minecraft-launcher tokens and `d=` for device code tokens.

use serde_json::{json, Value};

use super::{
    form_body, map_http_error, oauth_error_code, post_json, read_json, required_str, AuthClient,
    AuthError, MinecraftProfile, CLIENT_ID, MCA_LOGIN_URL, MCA_SERVICE, MSA_SERVICE, MSA_TOKEN_URL,
    REDIRECT_URI, SCOPE, XBL_AUTH_URL, XBL_SERVICE, XSTS_AUTH_URL, XSTS_SERVICE,
};

/// The RPS ticket prefix for Localts / Minecraft launcher tokens.
const TICKET_PREFIX_LOCALTS: &str = "t=";

/// The RPS ticket prefix for device code tokens.
pub(super) const TICKET_PREFIX_DEVICE_CODE: &str = "d=";

impl AuthClient {
    /// Refreshes an MSA refresh token (a Localts import) to a new MCA token
    /// and profile. The rotated refresh token in the response is kept when
    /// present, so the saved account stays refreshable.
    ///
    /// # Errors
    /// [`AuthError::InvalidToken`] when Microsoft rejects the refresh token,
    /// plus the chain errors (see [`AuthClient::fetch_profile`]).
    pub fn refresh_profile(&self, refresh_token: &str) -> Result<MinecraftProfile, AuthError> {
        let refresh_token = refresh_token.trim();
        if refresh_token.is_empty() {
            return Err(AuthError::InvalidToken(
                "the refresh token is empty".to_owned(),
            ));
        }
        let response = self
            .agent
            .post(MSA_TOKEN_URL)
            .set("Accept", "application/json")
            .set("Content-Type", "application/x-www-form-urlencoded")
            .send_string(&localts_refresh_body(refresh_token));
        let response = match response {
            Ok(response) => response,
            Err(ureq::Error::Status(status, response)) => {
                if oauth_error_code(response).as_deref() == Some("invalid_grant") {
                    return Err(AuthError::InvalidToken(
                        "the refresh token was rejected; it may be expired or revoked".to_owned(),
                    ));
                }
                return Err(AuthError::Api {
                    service: MSA_SERVICE.to_owned(),
                    status,
                    message: "request failed".to_owned(),
                });
            }
            Err(error) => return Err(map_http_error(MSA_SERVICE, error)),
        };
        let json = read_json(response, MSA_SERVICE)?;
        let msa = required_str(&json, MSA_SERVICE, "access_token")?.to_owned();
        let rotated = json
            .get("refresh_token")
            .and_then(Value::as_str)
            .unwrap_or(refresh_token)
            .to_owned();
        self.profile_from_msa(&msa, TICKET_PREFIX_LOCALTS, Some(rotated))
    }

    /// Runs MSA → XBL → XSTS → MCA → profile for an MSA access token.
    pub(super) fn profile_from_msa(
        &self,
        msa_token: &str,
        ticket_prefix: &str,
        refresh_token: Option<String>,
    ) -> Result<MinecraftProfile, AuthError> {
        let xbl = self.msa_to_xbl(msa_token, ticket_prefix)?;
        let (xsts, uhs) = self.xbl_to_xsts(&xbl)?;
        let mca = self.xsts_to_mca(&xsts, &uhs)?;
        let (name, uuid) = self.fetch_profile(&mca)?;
        Ok(MinecraftProfile {
            name,
            uuid,
            access_token: mca,
            refresh_token,
        })
    }

    /// Exchanges an MSA access token for an XBL token.
    fn msa_to_xbl(&self, msa_token: &str, ticket_prefix: &str) -> Result<String, AuthError> {
        let json = post_json(
            &self.agent,
            XBL_SERVICE,
            XBL_AUTH_URL,
            xbl_request_body(msa_token, ticket_prefix),
        )?;
        Ok(required_str(&json, XBL_SERVICE, "Token")?.to_owned())
    }

    /// Exchanges an XBL token for an XSTS token and its user hash (uhs).
    fn xbl_to_xsts(&self, xbl_token: &str) -> Result<(String, String), AuthError> {
        let response = self
            .agent
            .post(XSTS_AUTH_URL)
            .set("Accept", "application/json")
            .send_json(xsts_request_body(xbl_token));
        let response = match response {
            Ok(response) => response,
            Err(ureq::Error::Status(401, response)) => return Err(xsts_unauthorized(response)),
            Err(error) => return Err(map_http_error(XSTS_SERVICE, error)),
        };
        let json = read_json(response, XSTS_SERVICE)?;
        let token = required_str(&json, XSTS_SERVICE, "Token")?.to_owned();
        let uhs = json
            .get("DisplayClaims")
            .and_then(|claims| claims.get("xui"))
            .and_then(|xui| xui.get(0))
            .and_then(|entry| entry.get("uhs"))
            .and_then(Value::as_str)
            .ok_or_else(|| {
                AuthError::Parse(format!(
                    "{XSTS_SERVICE} response is missing `DisplayClaims.xui[0].uhs`"
                ))
            })?
            .to_owned();
        Ok((token, uhs))
    }

    /// Exchanges an XSTS token and user hash for an MCA access token.
    pub(super) fn xsts_to_mca(&self, xsts_token: &str, uhs: &str) -> Result<String, AuthError> {
        let json = post_json(
            &self.agent,
            MCA_SERVICE,
            MCA_LOGIN_URL,
            mca_request_body(xsts_token, uhs),
        )?;
        Ok(required_str(&json, MCA_SERVICE, "access_token")?.to_owned())
    }
}

/// Maps an XSTS 401 to a descriptive error, reading the `XErr` code when the
/// body carries one (the IAS `xblToXsts` special cases).
fn xsts_unauthorized(response: ureq::Response) -> AuthError {
    let xerr = read_json(response, XSTS_SERVICE)
        .ok()
        .and_then(|json| json.get("XErr").and_then(Value::as_u64));
    AuthError::Api {
        service: XSTS_SERVICE.to_owned(),
        status: 401,
        message: xsts_error_message(xerr).to_owned(),
    }
}

/// The user-facing reason for an XSTS 401, by `XErr` code.
fn xsts_error_message(xerr: Option<u64>) -> &'static str {
    match xerr {
        Some(2148916233) => "the Microsoft account has no Xbox profile linked",
        Some(2148916235) => "Xbox Live is not available for this account's region",
        Some(2148916236..=2148916238) => "the account requires adult verification on Xbox Live",
        _ => "the account may not have an Xbox/Minecraft profile linked",
    }
}

/// The XBL authenticate request body (`CookieAuth.MsaToMcaAsync`'s xblPayload).
fn xbl_request_body(msa_token: &str, ticket_prefix: &str) -> Value {
    json!({
        "Properties": {
            "AuthMethod": "RPS",
            "SiteName": "user.auth.xboxlive.com",
            "RpsTicket": format!("{ticket_prefix}{msa_token}"),
        },
        "RelyingParty": "http://auth.xboxlive.com",
        "TokenType": "JWT",
    })
}

/// The XSTS authorize request body.
fn xsts_request_body(xbl_token: &str) -> Value {
    json!({
        "Properties": {
            "SandboxId": "RETAIL",
            "UserTokens": [xbl_token],
        },
        "RelyingParty": "rp://api.minecraftservices.com/",
        "TokenType": "JWT",
    })
}

/// The Minecraft `login_with_xbox` request body.
fn mca_request_body(xsts_token: &str, uhs: &str) -> Value {
    json!({ "identityToken": format!("XBL3.0 x={uhs};{xsts_token}") })
}

/// The Localts refresh grant form body (`CookieAuth.LocaltsRefreshToMsaAsync`).
fn localts_refresh_body(refresh_token: &str) -> String {
    form_body(&[
        ("client_id", CLIENT_ID),
        ("refresh_token", refresh_token),
        ("grant_type", "refresh_token"),
        ("redirect_uri", REDIRECT_URI),
        ("scope", SCOPE),
    ])
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn xbl_body_carries_the_rps_ticket_with_its_prefix() {
        assert_eq!(
            xbl_request_body("msa-token", "t="),
            json!({
                "Properties": {
                    "AuthMethod": "RPS",
                    "SiteName": "user.auth.xboxlive.com",
                    "RpsTicket": "t=msa-token",
                },
                "RelyingParty": "http://auth.xboxlive.com",
                "TokenType": "JWT",
            })
        );
        assert_eq!(
            xbl_request_body("msa-token", "d=")["Properties"]["RpsTicket"],
            "d=msa-token"
        );
    }

    #[test]
    fn xsts_body_wraps_the_xbl_token() {
        assert_eq!(
            xsts_request_body("xbl-token"),
            json!({
                "Properties": {
                    "SandboxId": "RETAIL",
                    "UserTokens": ["xbl-token"],
                },
                "RelyingParty": "rp://api.minecraftservices.com/",
                "TokenType": "JWT",
            })
        );
    }

    #[test]
    fn mca_body_builds_the_identity_token() {
        assert_eq!(
            mca_request_body("xsts-token", "user-hash"),
            json!({ "identityToken": "XBL3.0 x=user-hash;xsts-token" })
        );
    }

    #[test]
    fn localts_refresh_body_is_a_urlencoded_form() {
        assert_eq!(
            localts_refresh_body("M.Cabc+def="),
            concat!(
                "client_id=00000000402b5328",
                "&refresh_token=M.Cabc%2Bdef%3D",
                "&grant_type=refresh_token",
                "&redirect_uri=https%3A%2F%2Flogin.live.com%2Foauth20_desktop.srf",
                "&scope=service%3A%3Auser.auth.xboxlive.com%3A%3AMBI_SSL"
            )
        );
    }

    #[test]
    fn xsts_401_messages_cover_the_known_xerr_codes() {
        assert_eq!(
            xsts_error_message(Some(2148916233)),
            "the Microsoft account has no Xbox profile linked"
        );
        assert_eq!(
            xsts_error_message(Some(2148916235)),
            "Xbox Live is not available for this account's region"
        );
        for code in [2148916236_u64, 2148916237, 2148916238] {
            assert_eq!(
                xsts_error_message(Some(code)),
                "the account requires adult verification on Xbox Live"
            );
        }
        assert_eq!(
            xsts_error_message(Some(1)),
            "the account may not have an Xbox/Minecraft profile linked"
        );
        assert_eq!(
            xsts_error_message(None),
            "the account may not have an Xbox/Minecraft profile linked"
        );
    }

    #[test]
    fn xsts_unauthorized_reads_xerr_from_the_body() {
        let response =
            ureq::Response::new(401, "Unauthorized", "{\"XErr\":2148916233}").expect("response");
        assert!(matches!(
            xsts_unauthorized(response),
            AuthError::Api { status: 401, ref message, .. }
                if message == "the Microsoft account has no Xbox profile linked"
        ));

        let garbled = ureq::Response::new(401, "Unauthorized", "not json").expect("response");
        assert!(matches!(
            xsts_unauthorized(garbled),
            AuthError::Api { status: 401, ref message, .. }
                if message == "the account may not have an Xbox/Minecraft profile linked"
        ));
    }
}
