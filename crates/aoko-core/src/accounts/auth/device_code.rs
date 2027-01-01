//! The Microsoft OAuth device code flow.
//!
//! Uses the Minecraft launcher client id against the login.live.com OAuth20
//! endpoints: [`AuthClient::start_device_code`] requests the codes,
//! [`AuthClient::poll_device_code`] polls once per call (the caller sleeps
//! [`DeviceCodeSession::interval`] seconds between polls). A completed poll
//! runs the MSA → MCA chain with the `d=` ticket prefix.

use serde_json::Value;

use super::msa::TICKET_PREFIX_DEVICE_CODE;
use super::{
    form_body, map_http_error, oauth_error_code, post_form, read_json, required_str, AuthClient,
    AuthError, DeviceCodeSession, MinecraftProfile, CLIENT_ID, DEVICE_CODE_SERVICE,
    DEVICE_CODE_URL, MSA_TOKEN_URL, SCOPE,
};

/// The device code grant type.
const DEVICE_CODE_GRANT: &str = "urn:ietf:params:oauth:grant-type:device_code";

/// Fallback lifetimes when the start response omits them (the live response
/// carries 900 and 5).
const DEFAULT_EXPIRES_IN: u64 = 900;
const DEFAULT_INTERVAL: u64 = 5;

impl AuthClient {
    /// Starts the device code flow. Display [`DeviceCodeSession::user_code`]
    /// and [`DeviceCodeSession::verification_uri`] to the user, then poll.
    ///
    /// # Errors
    /// [`AuthError::Http`], [`AuthError::Api`] or [`AuthError::Parse`] when
    /// the endpoint fails or answers an unexpected shape.
    pub fn start_device_code(&self) -> Result<DeviceCodeSession, AuthError> {
        let json = post_form(
            &self.agent,
            DEVICE_CODE_SERVICE,
            DEVICE_CODE_URL,
            &device_code_start_body(),
        )?;
        Ok(DeviceCodeSession {
            device_code: required_str(&json, DEVICE_CODE_SERVICE, "device_code")?.to_owned(),
            user_code: required_str(&json, DEVICE_CODE_SERVICE, "user_code")?.to_owned(),
            verification_uri: required_str(&json, DEVICE_CODE_SERVICE, "verification_uri")?
                .to_owned(),
            expires_in: json
                .get("expires_in")
                .and_then(Value::as_u64)
                .unwrap_or(DEFAULT_EXPIRES_IN),
            interval: json
                .get("interval")
                .and_then(Value::as_u64)
                .unwrap_or(DEFAULT_INTERVAL),
        })
    }

    /// Polls the device code flow once. `Ok(None)` means still pending (or
    /// asked to slow down); `Ok(Some(profile))` means the user completed the
    /// login and the MSA → MCA chain succeeded.
    ///
    /// # Errors
    /// [`AuthError::Expired`] when the codes expired, [`AuthError::Api`] when
    /// the user declined or the endpoint failed.
    pub fn poll_device_code(
        &self,
        session: &DeviceCodeSession,
    ) -> Result<Option<MinecraftProfile>, AuthError> {
        let response = self
            .agent
            .post(MSA_TOKEN_URL)
            .set("Accept", "application/json")
            .set("Content-Type", "application/x-www-form-urlencoded")
            .send_string(&device_code_poll_body(&session.device_code));
        let response = match response {
            Ok(response) => response,
            Err(ureq::Error::Status(status, response)) => {
                return match oauth_error_code(response).as_deref() {
                    Some("authorization_pending" | "slow_down") => Ok(None),
                    Some("expired_token") => Err(AuthError::Expired),
                    Some("authorization_declined") => Err(AuthError::Api {
                        service: DEVICE_CODE_SERVICE.to_owned(),
                        status,
                        message: "the user declined the device code login".to_owned(),
                    }),
                    _ => Err(AuthError::Api {
                        service: DEVICE_CODE_SERVICE.to_owned(),
                        status,
                        message: "request failed".to_owned(),
                    }),
                };
            }
            Err(error) => return Err(map_http_error(DEVICE_CODE_SERVICE, error)),
        };
        let json = read_json(response, DEVICE_CODE_SERVICE)?;
        let msa = required_str(&json, DEVICE_CODE_SERVICE, "access_token")?.to_owned();
        let refresh = json
            .get("refresh_token")
            .and_then(Value::as_str)
            .map(str::to_owned);
        let profile = self.profile_from_msa(&msa, TICKET_PREFIX_DEVICE_CODE, refresh)?;
        Ok(Some(profile))
    }
}

/// The device code request form body.
fn device_code_start_body() -> String {
    form_body(&[
        ("client_id", CLIENT_ID),
        ("scope", SCOPE),
        ("response_type", "device_code"),
    ])
}

/// The device code poll form body.
fn device_code_poll_body(device_code: &str) -> String {
    form_body(&[
        ("client_id", CLIENT_ID),
        ("device_code", device_code),
        ("grant_type", DEVICE_CODE_GRANT),
    ])
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn start_body_requests_a_device_code_for_the_launcher_client() {
        assert_eq!(
            device_code_start_body(),
            concat!(
                "client_id=00000000402b5328",
                "&scope=service%3A%3Auser.auth.xboxlive.com%3A%3AMBI_SSL",
                "&response_type=device_code"
            )
        );
    }

    #[test]
    fn poll_body_carries_the_device_code_and_grant_type() {
        assert_eq!(
            device_code_poll_body("DEVICE-CODE"),
            concat!(
                "client_id=00000000402b5328",
                "&device_code=DEVICE-CODE",
                "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code"
            )
        );
        // The device code is percent-encoded like any other value.
        assert!(device_code_poll_body("CO DE+").contains("&device_code=CO+DE%2B&"));
    }
}
