//! Offline-mode ("cracked") account derivation.
//!
//! Ported from lunar-cookies `Core/OfflineAccount.cs`. The UUID follows
//! Minecraft's standard offline convention — a v3 (MD5) UUID over the bytes of
//! `"OfflinePlayer:" + name` — so offline servers and plugins that derive UUIDs
//! the same way recognise the account. The access token is the conventional
//! [`OFFLINE_TOKEN`] placeholder; offline-mode servers never validate it.

/// `StoredAccount.source` value for offline entries.
pub const SOURCE_NAME: &str = "offline";

/// Placeholder access token an offline account carries.
pub const OFFLINE_TOKEN: &str = "0";

/// The rejection message [`try_create`] returns for an invalid username.
pub const INVALID_NAME_MESSAGE: &str =
    "Usernames must be 3-16 characters using only letters, numbers, and underscores.";

/// Whether `name` is a valid Minecraft username: 3-16 characters of
/// `[A-Za-z0-9_]`, after trimming.
#[must_use]
pub fn is_valid_name(name: &str) -> bool {
    let name = name.trim();
    (3..=16).contains(&name.len())
        && name
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || byte == b'_')
}

/// Derives the offline UUID for `name`: MD5 of `"OfflinePlayer:" + name` with
/// the version-3 and RFC 4122 variant bits set, returned in dashed `8-4-4-4-12`
/// lowercase hex form.
#[must_use]
pub fn compute_offline_uuid(name: &str) -> String {
    let digest = md5::compute(format!("OfflinePlayer:{name}"));
    let mut bytes = digest.0;
    bytes[6] = (bytes[6] & 0x0F) | 0x30; // version 3 (name-based, MD5)
    bytes[8] = (bytes[8] & 0x3F) | 0x80; // RFC 4122 variant
    format_dashed(&bytes)
}

/// Validates `raw_name` and returns `(name, uuid)` for a new offline account.
///
/// The name is trimmed; the uuid is the [`compute_offline_uuid`] result with
/// the dashes removed, matching `OfflineAccount.TryCreate` (the store keeps
/// the Guid "N" form).
pub fn try_create(raw_name: &str) -> Result<(String, String), String> {
    let name = raw_name.trim();
    if !is_valid_name(name) {
        return Err(INVALID_NAME_MESSAGE.to_owned());
    }
    Ok((name.to_owned(), compute_offline_uuid(name).replace('-', "")))
}

/// Formats the 16 digest bytes as a dashed lowercase hex UUID.
fn format_dashed(bytes: &[u8; 16]) -> String {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let mut out = String::with_capacity(36);
    for (index, byte) in bytes.iter().enumerate() {
        if matches!(index, 4 | 6 | 8 | 10) {
            out.push('-');
        }
        out.push(HEX[usize::from(byte >> 4)] as char);
        out.push(HEX[usize::from(byte & 0x0F)] as char);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Known-answer vectors: the same MD5 + version/variant bit construction
    /// Java's `UUID.nameUUIDFromBytes` produces. The first two are the vectors
    /// the lunar-cookies test suite asserts.
    #[test]
    fn offline_uuid_matches_known_vectors() {
        assert_eq!(
            compute_offline_uuid("Notch"),
            "b50ad385-829d-3141-a216-7e7d7539ba7f"
        );
        assert_eq!(
            compute_offline_uuid("Player_1"),
            "914e9094-dd43-376a-a052-b63bf94389aa"
        );
        assert_eq!(
            compute_offline_uuid("Steve"),
            "5627dd98-e6be-3c21-b8a8-e92344183641"
        );
    }

    #[test]
    fn offline_uuid_carries_version_3_and_the_rfc_4122_variant() {
        let uuid = compute_offline_uuid("Notch");
        assert_eq!(uuid.len(), 36);
        let groups: Vec<&str> = uuid.split('-').collect();
        assert_eq!(groups.len(), 5);
        // Third group opens with the version nibble, fourth with the variant.
        assert!(groups[2].starts_with('3'));
        assert!(matches!(groups[3].as_bytes()[0], b'8' | b'9' | b'a' | b'b'));
    }

    #[test]
    fn validates_usernames() {
        for good in ["abc", "Notch", "A_Z_9", "abcdefghijklmnop", "  padded  "] {
            assert!(is_valid_name(good), "{good:?} should be valid");
        }
        for bad in [
            "",
            "  ",
            "ab",
            "abcdefghijklmnopq",
            "thisusernameiswaytoolong",
            "bad name",
            "bad-name",
            "pl@yer",
        ] {
            assert!(!is_valid_name(bad), "{bad:?} should be rejected");
        }
    }

    #[test]
    fn try_create_trims_the_name_and_strips_dashes() {
        let (name, uuid) = try_create(" Notch ").expect("a valid name");
        assert_eq!(name, "Notch");
        assert_eq!(uuid, "b50ad385829d3141a2167e7d7539ba7f");
        assert_eq!(uuid, compute_offline_uuid("Notch").replace('-', ""));
    }

    #[test]
    fn try_create_rejects_invalid_names() {
        for bad in ["", "ab", "bad name", "thisusernameiswaytoolong"] {
            assert_eq!(try_create(bad), Err(INVALID_NAME_MESSAGE.to_owned()));
        }
    }
}
