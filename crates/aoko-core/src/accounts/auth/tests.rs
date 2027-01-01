//! Tests for the shared auth types and helpers in `auth/mod.rs`.

use super::*;

#[test]
fn error_display_is_descriptive() {
    assert_eq!(
        AuthError::Http("Microsoft token exchange: connection refused".to_owned()).to_string(),
        "HTTP request failed: Microsoft token exchange: connection refused"
    );
    assert_eq!(
        AuthError::Api {
            service: "Xbox XSTS authorization".to_owned(),
            status: 401,
            message: "request failed".to_owned(),
        }
        .to_string(),
        "Xbox XSTS authorization: request failed (HTTP 401)"
    );
    assert_eq!(
        AuthError::InvalidToken("the access token is empty".to_owned()).to_string(),
        "invalid token: the access token is empty"
    );
    assert_eq!(AuthError::Expired.to_string(), "the token has expired");
    assert_eq!(
        AuthError::NoProfile.to_string(),
        "the account has no Minecraft profile"
    );
    assert_eq!(
        AuthError::Parse("bad JSON".to_owned()).to_string(),
        "parse failed: bad JSON"
    );
}

/// The endpoint constants are the contract with Microsoft; pin them.
#[test]
fn endpoint_urls_are_https_and_exact() {
    for url in [
        MSA_TOKEN_URL,
        DEVICE_CODE_URL,
        XBL_AUTH_URL,
        XSTS_AUTH_URL,
        MCA_LOGIN_URL,
        PROFILE_URL,
        SISU_AUTH_URL,
    ] {
        assert!(url.starts_with("https://"), "{url} must be https");
    }
    assert_eq!(MSA_TOKEN_URL, "https://login.live.com/oauth20_token.srf");
    assert_eq!(
        DEVICE_CODE_URL,
        "https://login.live.com/oauth20_connect.srf"
    );
    assert_eq!(
        XBL_AUTH_URL,
        "https://user.auth.xboxlive.com/user/authenticate"
    );
    assert_eq!(
        XSTS_AUTH_URL,
        "https://xsts.auth.xboxlive.com/xsts/authorize"
    );
    assert_eq!(
        MCA_LOGIN_URL,
        "https://api.minecraftservices.com/authentication/login_with_xbox"
    );
    assert_eq!(
        PROFILE_URL,
        "https://api.minecraftservices.com/minecraft/profile"
    );
    assert!(SISU_AUTH_URL.starts_with("https://sisu.xboxlive.com/connect/XboxLive/?"));
    assert!(SISU_AUTH_URL.contains("cobrandId=8058f65d-ce06-4c30-9559-473c9275a65d"));
    assert!(SISU_AUTH_URL.contains("aid=1142970254"));
    assert_eq!(CLIENT_ID, "00000000402b5328");
    assert_eq!(SCOPE, "service::user.auth.xboxlive.com::MBI_SSL");
}

#[test]
fn form_encoding_follows_urlencoded_rules() {
    assert_eq!(form_component("abcXYZ019*-._"), "abcXYZ019*-._");
    assert_eq!(form_component("a b"), "a+b");
    assert_eq!(
        form_component("service::user.auth.xboxlive.com::MBI_SSL"),
        "service%3A%3Auser.auth.xboxlive.com%3A%3AMBI_SSL"
    );
    assert_eq!(
        form_component("https://login.live.com/oauth20_desktop.srf"),
        "https%3A%2F%2Flogin.live.com%2Foauth20_desktop.srf"
    );
    assert_eq!(form_component("M.C+token="), "M.C%2Btoken%3D");
    // UTF-8 bytes are percent-encoded individually.
    assert_eq!(form_component("é"), "%C3%A9");
    assert_eq!(form_body(&[("a", "1"), ("b", "x y")]), "a=1&b=x+y");
    assert_eq!(form_body(&[]), "");
}

/// The `jwt.rs` test vector: payload `{"sub":"1234","name":"Steve","exp":1790917505}`.
const TOKEN: &str =
    "eyJhbGciOiJub25lIn0.eyJzdWIiOiIxMjM0IiwibmFtZSI6IlN0ZXZlIiwiZXhwIjoxNzkwOTE3NTA1fQ.sig";
const TOKEN_EXP: i64 = 1_790_917_505;

#[test]
fn expiry_check_uses_the_exp_claim_with_leeway() {
    assert!(throw_if_expired_at(TOKEN, TOKEN_EXP).is_ok());
    assert!(throw_if_expired_at(TOKEN, TOKEN_EXP + EXPIRY_LEEWAY_SECS).is_ok());
    assert!(matches!(
        throw_if_expired_at(TOKEN, TOKEN_EXP + EXPIRY_LEEWAY_SECS + 1),
        Err(AuthError::Expired)
    ));
    // No readable expiry: the profile lookup decides, as in the C# port.
    assert!(throw_if_expired_at("not-a-jwt", i64::MAX).is_ok());
}

#[test]
fn oauth_error_code_reads_only_the_error_field() {
    let response = ureq::Response::new(400, "Bad Request", "{\"error\":\"authorization_pending\"}")
        .expect("response");
    assert_eq!(
        oauth_error_code(response).as_deref(),
        Some("authorization_pending")
    );

    let not_json = ureq::Response::new(500, "Server Error", "oops").expect("response");
    assert_eq!(oauth_error_code(not_json), None);

    let no_error = ureq::Response::new(400, "Bad Request", "{\"other\":1}").expect("response");
    assert_eq!(oauth_error_code(no_error), None);
}

#[test]
fn required_str_reports_the_missing_field() {
    let json = serde_json::json!({"name": "Steve"});
    assert_eq!(required_str(&json, "svc", "name").expect("name"), "Steve");
    assert!(matches!(
        required_str(&json, "svc", "id"),
        Err(AuthError::Parse(message)) if message.contains("`id`")
    ));
}

#[test]
fn debug_forms_redact_the_tokens() {
    let profile = MinecraftProfile {
        name: "Steve".to_owned(),
        uuid: "b50ad385829d3141a2167e7d7539ba7f".to_owned(),
        access_token: "secret-access-token".to_owned(),
        refresh_token: Some("secret-refresh-token".to_owned()),
    };
    let debug = format!("{profile:?}");
    assert!(debug.contains("Steve"), "the name is not secret: {debug}");
    assert!(debug.contains("<redacted>"), "{debug}");
    for secret in ["secret-access-token", "secret-refresh-token"] {
        assert!(!debug.contains(secret), "{secret} leaked into {debug}");
    }

    let session = DeviceCodeSession {
        device_code: "secret-device-code".to_owned(),
        user_code: "ABCD-EFGH".to_owned(),
        verification_uri: "https://www.microsoft.com/link".to_owned(),
        expires_in: 900,
        interval: 5,
    };
    let debug = format!("{session:?}");
    assert!(
        debug.contains("ABCD-EFGH"),
        "the user code is meant to be shown: {debug}"
    );
    assert!(!debug.contains("secret-device-code"), "{debug}");
}

/// A token whose `exp` is a huge float (`1e300`): `read_expiry` saturates the
/// float-to-int cast at `i64::MAX`, which must not overflow the leeway add.
const HUGE_EXP_TOKEN: &str = "eyJhbGciOiJub25lIn0.eyJleHAiOjFlMzAwfQ.sig";
/// A token whose `exp` is exactly `i64::MAX`.
const MAX_EXP_TOKEN: &str = "eyJhbGciOiJub25lIn0.eyJleHAiOjkyMjMzNzIwMzY4NTQ3NzU4MDd9.sig";

#[test]
fn a_huge_exp_claim_saturates_instead_of_overflowing() {
    assert_eq!(jwt::read_expiry(HUGE_EXP_TOKEN), Some(i64::MAX));
    assert_eq!(jwt::read_expiry(MAX_EXP_TOKEN), Some(i64::MAX));
    // Neither may panic on the leeway addition, and neither counts as expired.
    assert!(throw_if_expired_at(HUGE_EXP_TOKEN, i64::MAX).is_ok());
    assert!(throw_if_expired_at(MAX_EXP_TOKEN, i64::MAX).is_ok());
    assert!(throw_if_expired_at(MAX_EXP_TOKEN, 0).is_ok());
}
