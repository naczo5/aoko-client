//! Minecraft version detection from launcher command lines.
//!
//! Ported one-for-one from `Aoko/Core/ProcessCommandLine.cs` (`TryParseVersion`)
//! and `Aoko/Core/GameStateClient.cs` (`NormalizeDetectedVersion`,
//! `ResolveBridgeDllName`). The C# used compiled `Regex` instances; the rules
//! are re-expressed as hand-written scanners so this crate needs no regex
//! engine and allocates nothing on the hot path.
//!
//! The five probes run in the same order as the C# and the first hit wins,
//! which is what makes `--version` beat a jar path on a conflicting line.

/// A version this host knows how to name. Returned by reference so detection
/// never allocates.
pub type KnownVersion = &'static str;

/// `GameStateClient.NormalizeDetectedVersion`.
///
/// Maps arbitrary text onto one of five canonical labels, or `None`.
/// Token boundaries matter: `2.26.0` (a log4j version) must not match `26.2`.
#[must_use]
pub fn normalize_detected_version(raw: &str) -> Option<KnownVersion> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }

    // `ToLowerInvariant` only affects the ASCII comparisons below; the needles
    // are all ASCII, so an ASCII-lowercase copy is enough and stays `Cow`-free
    // by comparing case-insensitively in place.
    let value = trimmed;

    if contains_version_token(value, "26.4") {
        return Some("26.4");
    }
    if contains_version_token(value, "26.3") {
        return Some("26.3");
    }
    if contains_version_token(value, "26.2") {
        return Some("26.2");
    }
    if contains_version_token(value, "26.1")
        || value.eq_ignore_ascii_case("26")
        || value.eq_ignore_ascii_case("minecraft 26")
        || starts_with_ignore_ascii_case(value, "26.")
    {
        return Some("26.1");
    }
    if contains_version_token(value, "1.21") || value.eq_ignore_ascii_case("1.21") {
        return Some("1.21");
    }
    if contains_version_token(value, "1.8.9")
        || value.eq_ignore_ascii_case("1.8")
        || starts_with_ignore_ascii_case(value, "1.8.")
    {
        return Some("1.8.9");
    }

    None
}

/// `GameStateClient.ResolveBridgeDllName`: 26.x and 1.21.x share the modern
/// bridge, everything else gets the legacy one.
///
/// **Deliberate deviation: this trims before matching, the managed host did
/// not.** `ResolveBridgeDllName` tested `resolvedVersion.StartsWith("26.", ...)`
/// on whatever string it was handed, so `" 26.3 "` - a launcher value with
/// padding - fell through to `bridge.dll` there. Trimming means a padded `26.*`
/// or `1.21*` still selects `bridge_261.dll`, which is the bridge that matches
/// the JVM actually running; the managed answer loaded the legacy DLL into a
/// 26.x game. The empty and whitespace-only cases agree either way, because the
/// managed function tested `string.IsNullOrWhiteSpace` first, so this is the one
/// behaviour that differs.
///
/// Source: `GameStateClient.cs`, `ResolveBridgeDllName`, read with
/// `git show 42d4072^:Aoko/Core/GameStateClient.cs` - the managed host is out of
/// the tree, so the citation is the record.
#[must_use]
pub fn resolve_bridge_dll_name(resolved_version: &str) -> &'static str {
    let version = resolved_version.trim();
    if version.is_empty() {
        return "bridge.dll";
    }
    if starts_with_ignore_ascii_case(version, "26.")
        || starts_with_ignore_ascii_case(version, "1.21")
    {
        "bridge_261.dll"
    } else {
        "bridge.dll"
    }
}

/// `ProcessCommandLine.TryParseVersion`.
///
/// Reads a JVM command line for a Minecraft version marker produced by any
/// launcher: an explicit `--version` argument, a client jar path, a Fabric
/// intermediary jar, the official `versions/<v>/` layout or OneLauncher's
/// suffixed `versions/<v>-<loader>/` one, or a Lunar natives marker (`v26_2`).
///
/// **A probe that finds a marker it cannot name does not end the search.** Any
/// launcher may put its own label in `--version` (`--version custom`), and a line
/// that carries one still names a version in its classpath. Each probe is
/// therefore `find a marker, then normalize it`, and a marker that normalizes to
/// `None` falls through to the next probe; only a probe that *does* name a
/// version ends the search. Returning at the first probe, as this did, reported
/// no version for a line whose classpath named the client jar the whole time.
#[must_use]
pub fn try_parse_version(command_line: &str) -> Option<KnownVersion> {
    if command_line.trim().is_empty() {
        return None;
    }

    version_argument(command_line)
        .and_then(normalize_detected_version)
        .or_else(|| client_jar_version(command_line).and_then(normalize_detected_version))
        .or_else(|| intermediary_version(command_line).and_then(normalize_detected_version))
        .or_else(|| versions_dir_version(command_line).and_then(normalize_detected_version))
        .or_else(|| natives_marker(command_line).and_then(normalize_natives_marker))
}

/// `--version(?:=|\s+)([A-Za-z0-9_.-]+)`, case-insensitive.
fn version_argument(command_line: &str) -> Option<&str> {
    let bytes = command_line.as_bytes();
    let needle = b"--version";
    let mut search = 0usize;

    while let Some(offset) = find_ascii_ignore_case(&bytes[search..], needle) {
        let after = search + offset + needle.len();
        let mut cursor = after;

        if bytes.get(cursor) == Some(&b'=') {
            cursor += 1;
        } else {
            let whitespace_start = cursor;
            while let Some(byte) = bytes.get(cursor) {
                if byte.is_ascii_whitespace() {
                    cursor += 1;
                } else {
                    break;
                }
            }
            if cursor == whitespace_start {
                search = after;
                continue;
            }
        }

        let value_start = cursor;
        while let Some(byte) = bytes.get(cursor) {
            if is_word_byte(*byte) || *byte == b'.' || *byte == b'-' {
                cursor += 1;
            } else {
                break;
            }
        }

        if cursor > value_start {
            return command_line.get(value_start..cursor);
        }
        search = after;
    }

    None
}

/// `minecraft-(\d+(?:\.\d+)+)-client\.jar`, case-insensitive.
fn client_jar_version(command_line: &str) -> Option<&str> {
    let bytes = command_line.as_bytes();
    let needle = b"minecraft-";
    let mut search = 0usize;

    while let Some(offset) = find_ascii_ignore_case(&bytes[search..], needle) {
        let after = search + offset + needle.len();
        if let Some(version) = dotted_digits(&bytes[after..]) {
            let tail = after + version.len();
            if starts_with_ascii_ignore_case(&bytes[tail..], b"-client.jar") {
                return command_line.get(after..tail);
            }
        }
        search = after;
    }

    None
}

/// `intermediary[/-](\d+(?:\.\d+)+)`, case-insensitive.
fn intermediary_version(command_line: &str) -> Option<&str> {
    let bytes = command_line.as_bytes();
    let needle = b"intermediary";
    let mut search = 0usize;

    while let Some(offset) = find_ascii_ignore_case(&bytes[search..], needle) {
        let after = search + offset + needle.len();
        match bytes.get(after) {
            Some(&separator) if separator == b'/' || separator == b'-' => {
                if let Some(version) = dotted_digits(&bytes[after + 1..]) {
                    return command_line.get(after + 1..after + 1 + version.len());
                }
            }
            _ => {}
        }
        search = after;
    }

    None
}

/// `[\\/]versions[\\/](\d+(?:\.\d+)+)[\\/]` — and the suffixed form
/// `[\\/]versions[\\/](\d+(?:\.\d+)+)-<suffix>[\\/]`, case-insensitive.
///
/// OneLauncher names its version directories `<mc version>-<loader id>`
/// (`versions/1.8.9-ornithe-0.19.5/`), and the official launcher's Forge
/// installs read the same way (`versions/1.8.9-forge-11.15.1.2318-1.8.9/`), so
/// a directory whose name starts with a dotted version and a `-` is still a
/// version directory: the dotted head is the game version. This probe is
/// additive — a plain `<mc>/` segment keeps the first branch, and anything else
/// after the dotted head (`versions/26.30x`, `versions/1.8.9-`) is rejected
/// exactly as before.
fn versions_dir_version(command_line: &str) -> Option<&str> {
    let bytes = command_line.as_bytes();
    let needle = b"versions";
    let mut search = 0usize;

    while let Some(offset) = find_ascii_ignore_case(&bytes[search..], needle) {
        if offset == 0 {
            search = search + offset + needle.len();
            continue;
        }
        let after = search + offset + needle.len();
        let before = search + offset - 1;
        let separator_before = bytes.get(before).is_some_and(|b| *b == b'/' || *b == b'\\');
        let separator_after = bytes.get(after).is_some_and(|b| *b == b'/' || *b == b'\\');

        if separator_before && separator_after {
            if let Some(version) = dotted_digits(&bytes[after + 1..]) {
                let end = after + 1 + version.len();
                match bytes.get(end) {
                    // `<mc>/`: the whole segment is the version.
                    Some(&b'/') | Some(&b'\\') => {
                        return command_line.get(after + 1..end);
                    }
                    // `<mc>-<suffix>/`: the dotted head is the version.
                    Some(&b'-') if directory_with_suffix(&bytes[end + 1..]) => {
                        return command_line.get(after + 1..end);
                    }
                    _ => {}
                }
            }
        }
        search = after;
    }

    None
}

/// Whether a `<mc version>-<suffix>` segment's suffix is a non-empty directory
/// name, i.e. the segment is `versions/1.8.9-ornithe-0.19.5/` and not a bare
/// `versions/1.8.9-`.
fn directory_with_suffix(bytes: &[u8]) -> bool {
    bytes
        .iter()
        .position(|byte| *byte == b'/' || *byte == b'\\')
        .is_some_and(|suffix| suffix > 0)
}

/// `[vV](26_\d+(?:_\d+)?|1_21(?:_\d+)?|1_8(?:_\d+)?)\b`.
///
/// Lunar ships natives as `v26_2`, `v1_21_11`, `v1_8`. Alternation order is
/// preserved: `1_21` is tried before `1_8` so `v1_21_11` resolves to `1.21.11`
/// rather than stopping at `1_8`... which it cannot, but the order also decides
/// `v1_21` versus a hypothetical `v1_2`.
fn natives_marker(command_line: &str) -> Option<&str> {
    let bytes = command_line.as_bytes();
    // `26_` requires at least one digit after it (`26_\d+`); `1_21` and `1_8`
    // take an optional `_\d+` suffix instead.
    let alternatives: [(&[u8], bool); 3] = [(b"26_", true), (b"1_21", false), (b"1_8", false)];
    let mut index = 0usize;

    while let Some(byte) = bytes.get(index) {
        if *byte == b'v' || *byte == b'V' {
            for (prefix, needs_digits) in alternatives {
                if let Some(length) =
                    match_natives_alternative(&bytes[index + 1..], prefix, needs_digits)
                {
                    let end = index + 1 + length;
                    let boundary = bytes.get(end).is_none_or(|b| !is_word_byte(*b));
                    if boundary {
                        return command_line.get(index + 1..end);
                    }
                }
            }
        }
        index += 1;
    }

    None
}

fn match_natives_alternative(rest: &[u8], prefix: &[u8], needs_digits: bool) -> Option<usize> {
    if !starts_with_ascii(rest, prefix) {
        return None;
    }
    let mut cursor = prefix.len();
    let first_digits = count_digits(&rest[cursor..]);
    if needs_digits && first_digits == 0 {
        return None;
    }
    cursor += first_digits;
    if rest.get(cursor) == Some(&b'_') {
        let extra = count_digits(&rest[cursor + 1..]);
        if extra > 0 {
            cursor += 1 + extra;
        }
    }
    Some(cursor)
}

/// `raw.Replace('_', '.')` followed by `NormalizeDetectedVersion`, without the
/// intermediate allocation for the common markers.
fn normalize_natives_marker(marker: &str) -> Option<KnownVersion> {
    let mut buffer = [0u8; 16];
    let bytes = marker.as_bytes();
    if bytes.len() > buffer.len() {
        return None;
    }
    for (slot, byte) in buffer.iter_mut().zip(bytes) {
        *slot = if *byte == b'_' { b'.' } else { *byte };
    }
    let normalized = std::str::from_utf8(&buffer[..bytes.len()]).ok()?;
    normalize_detected_version(normalized)
}

/// `(?<![\d.])needle(?![\d])`, case-insensitive over ASCII.
fn contains_version_token(value: &str, needle: &str) -> bool {
    let bytes = value.as_bytes();
    let needle_bytes = needle.as_bytes();
    let mut search = 0usize;

    while let Some(offset) = find_ascii_ignore_case(&bytes[search..], needle_bytes) {
        let start = search + offset;
        let end = start + needle_bytes.len();
        let before_ok = start == 0
            || bytes
                .get(start - 1)
                .is_none_or(|b| !b.is_ascii_digit() && *b != b'.');
        let after_ok = bytes.get(end).is_none_or(|b| !b.is_ascii_digit());
        if before_ok && after_ok {
            return true;
        }
        search = start + 1;
        while search < bytes.len() && !value.is_char_boundary(search) {
            search += 1;
        }
        if search >= bytes.len() {
            break;
        }
    }

    false
}

/// `\d+(?:\.\d+)+` at the head of `bytes`.
fn dotted_digits(bytes: &[u8]) -> Option<&str> {
    let mut cursor = count_digits(bytes);
    if cursor == 0 {
        return None;
    }
    let mut groups = 0usize;
    loop {
        if bytes.get(cursor) != Some(&b'.') {
            break;
        }
        let digits = count_digits(&bytes[cursor + 1..]);
        if digits == 0 {
            break;
        }
        cursor += 1 + digits;
        groups += 1;
    }
    if groups == 0 {
        return None;
    }
    std::str::from_utf8(&bytes[..cursor]).ok()
}

fn count_digits(bytes: &[u8]) -> usize {
    bytes.iter().take_while(|b| b.is_ascii_digit()).count()
}

/// ASCII-only approximation of .NET's `\w`, which for these needles is
/// `[A-Za-z0-9_]`.
fn is_word_byte(byte: u8) -> bool {
    byte.is_ascii_alphanumeric() || byte == b'_'
}

fn starts_with_ascii(haystack: &[u8], needle: &[u8]) -> bool {
    haystack.len() >= needle.len() && &haystack[..needle.len()] == needle
}

fn starts_with_ascii_ignore_case(haystack: &[u8], needle: &[u8]) -> bool {
    haystack.len() >= needle.len()
        && haystack[..needle.len()]
            .iter()
            .zip(needle)
            .all(|(a, b)| a.eq_ignore_ascii_case(b))
}

/// ASCII case-insensitive `starts_with` over the value's *bytes*.
///
/// Counted in bytes, never in characters: every needle here is ASCII, so a match occupies
/// exactly `prefix.len()` bytes, and slicing the `&str` at that index panics whenever the
/// value starts with a multi-byte character — `"🎮 Minecraft 1.21.4"` is four bytes of title
/// before the `M`, so `&value[..3]` is not a char boundary. A window title is arbitrary
/// user text, and this crate is built with `panic = "abort"`, so that panic ended the whole
/// release app. The bytes comparison is the same test with no index that can be invalid.
fn starts_with_ignore_ascii_case(value: &str, prefix: &str) -> bool {
    value
        .as_bytes()
        .get(..prefix.len())
        .is_some_and(|head| head.eq_ignore_ascii_case(prefix.as_bytes()))
}

/// ASCII case-insensitive `find`, returning a byte offset that respects `
/// haystack` being UTF-8 because the needle is ASCII.
fn find_ascii_ignore_case(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() || haystack.len() < needle.len() {
        return None;
    }
    let limit = haystack.len() - needle.len();
    for start in 0..=limit {
        if haystack[start..start + needle.len()]
            .iter()
            .zip(needle)
            .all(|(a, b)| a.eq_ignore_ascii_case(b))
        {
            return Some(start);
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn normalize_detected_version_matches_the_managed_table() {
        // Cases lifted verbatim from `GameStateClientSeamTests` plus the
        // whitespace and mixed-case handling the C# gets from `Trim`/`ToLower`.
        let cases = [
            ("26.1", Some("26.1")),
            ("26.2", Some("26.2")),
            ("26.3", Some("26.3")),
            ("26.4", Some("26.4")),
            ("26.4.1", Some("26.4")),
            ("Minecraft 26.4.1", Some("26.4")),
            ("26.3.1", Some("26.3")),
            ("26.1.2", Some("26.1")),
            ("26", Some("26.1")),
            ("minecraft 26", Some("26.1")),
            ("1.21.4", Some("1.21")),
            ("1.8.9", Some("1.8.9")),
            ("1.8.8", Some("1.8.9")),
            ("2.26.0", None),
            ("unknown", None),
            ("", None),
        ];
        for (input, expected) in cases {
            assert_eq!(
                normalize_detected_version(input),
                expected,
                "normalize_detected_version({input:?})"
            );
        }
    }

    #[test]
    fn normalize_detected_version_ignores_surrounding_whitespace_and_case() {
        assert_eq!(
            normalize_detected_version("  LUNAR CLIENT 26.2 "),
            Some("26.2")
        );
        assert_eq!(normalize_detected_version("   "), None);
    }

    /// Multi-byte text in front of a version used to abort the process.
    ///
    /// A window title is arbitrary user text, and the `26.` and `1.8.` prefix tests used to
    /// slice the value at `prefix.len()` — a *byte* index. `"🎮 Minecraft 1.21.4"` puts four
    /// bytes of emoji before the title, so byte 3 is inside the character and `&value[..3]`
    /// panicked; with `panic = "abort"` in the release profile that ended the whole app. The
    /// inputs below are the titles a user actually has open, and every one of them has to
    /// answer rather than panic.
    #[test]
    fn multi_byte_titles_neither_panic_nor_lose_the_version_token() {
        let cases = [
            ("🎮 Minecraft 1.21.4", Some("1.21")),
            ("🎮 Minecraft 1.21.4 - Singleplayer", Some("1.21")),
            ("🎮 Minecraft 26.2", Some("26.2")),
            ("🎮 Minecraft 26.4.1", Some("26.4")),
            ("🎮 Minecraft 1.8.9", Some("1.8.9")),
            ("✨ 26.3 OneClient", Some("26.3")),
            ("✨ 26.3", Some("26.3")),
            ("🎮 1.21.4", Some("1.21")),
            // Leading characters of other widths — a four-byte modifier, a two-byte `é`, and
            // an ASCII byte followed by a four-byte emoji — because the prefix test is a byte
            // index and a value can be unsafe at any of them.
            ("🏻 1.8.9", Some("1.8.9")),
            ("é 1.8.9", Some("1.8.9")),
            ("a🎮 1.8.9", Some("1.8.9")),
            // A `1.8.` head that is *not* a version token: this is the only shape that
            // evaluates the four-byte prefix test with no match before it.
            ("a🎮 1.8.", None),
            ("🎮 1.8.", None),
            // Nothing to find, and every byte index still has to be safe.
            ("🔥", None),
            ("🎮", None),
            ("🎮 Minecraft", None),
            ("🎮🔥✨", None),
        ];
        for (input, expected) in cases {
            assert_eq!(
                normalize_detected_version(input),
                expected,
                "normalize_detected_version({input:?})"
            );
        }
    }

    /// The same byte-index hazard on the other prefix test, and what the rule answers.
    ///
    /// `resolve_bridge_dll_name` is the managed `StartsWith("26.")` / `StartsWith("1.21")`
    /// over the resolved version, so a decorated title answers `bridge.dll` — the historical
    /// behaviour, unchanged. What changed is that it *answers*: the slice that decided it
    /// used to be the `&value[..3]` above, which aborted on the emoji.
    #[test]
    fn multi_byte_titles_do_not_panic_the_bridge_library_choice() {
        let cases = [
            ("🎮 Minecraft 1.21.4", "bridge.dll"),
            ("✨ 26.3 OneClient", "bridge.dll"),
            ("🎮 26.3", "bridge.dll"),
            ("é 1.21.4", "bridge.dll"),
            ("🔥", "bridge.dll"),
            // The prefixed spellings the function is actually handed still select the modern
            // bridge, so the fix did not widen or narrow the rule.
            ("26.3", "bridge_261.dll"),
            ("1.21.4", "bridge_261.dll"),
        ];
        for (version, expected) in cases {
            assert_eq!(
                resolve_bridge_dll_name(version),
                expected,
                "resolve_bridge_dll_name({version:?})"
            );
        }
    }

    /// A command line carrying multi-byte text, through all five probes at once.
    ///
    /// Each probe is also a byte scanner, so a title with an emoji in it must not stop any of
    /// them from finding the version the classpath or the natives path names.
    #[test]
    fn try_parse_version_reads_a_command_line_carrying_multi_byte_text() {
        assert_eq!(
            try_parse_version(
                "javaw.exe -Dwindow.title=\"🎮 Minecraft\" -cp C:/libs/minecraft-1.21.4-client.jar \
                 net.minecraft.client.main.Main"
            ),
            Some("1.21")
        );
        assert_eq!(
            try_parse_version("javaw.exe -Dwindow.title=\"✨ OneClient\" --version 26.3"),
            Some("26.3")
        );
        assert_eq!(
            try_parse_version(
                "javaw.exe -cp C:\\🎮\\.lunarclient\\natives\\v26_2\\natives org.example.Main"
            ),
            Some("26.2")
        );
        assert_eq!(
            try_parse_version("javaw.exe -Dname=\"🔥\" -cp C:/versions/1.8.9/1.8.9.jar Main"),
            Some("1.8.9")
        );
        // No version at all, and no panic looking for one.
        assert_eq!(try_parse_version("javaw.exe -Dname=\"🔥🎮\" Main"), None);
    }

    #[test]
    fn normalize_detected_version_does_not_match_inside_a_longer_number() {
        // `126.30` contains `26.3` as a substring but not as a token.
        assert_eq!(normalize_detected_version("126.30"), None);
        assert_eq!(normalize_detected_version("126.4"), None);
        assert_eq!(normalize_detected_version("2.26.4"), None);
        // Parity quirk preserved from the C#: `26.30` fails the `26.3` token test
        // (trailing digit) and then falls through `StartsWith("26.")` to `26.1`.
        assert_eq!(normalize_detected_version("26.30"), Some("26.1"));
    }

    #[test]
    fn resolve_bridge_dll_name_maps_modern_versions_to_261() {
        let cases = [
            ("26.3", "bridge_261.dll"),
            ("26.2", "bridge_261.dll"),
            ("26.1", "bridge_261.dll"),
            ("1.21", "bridge_261.dll"),
            ("1.8.9", "bridge.dll"),
            // The recorded deviation: managed matched the untrimmed string and
            // answered `bridge.dll` for both of these.
            (" 26.3 ", "bridge_261.dll"),
            (" 1.21.4 ", "bridge_261.dll"),
            ("auto", "bridge.dll"),
            ("", "bridge.dll"),
            ("   ", "bridge.dll"),
        ];
        for (version, expected) in cases {
            assert_eq!(
                resolve_bridge_dll_name(version),
                expected,
                "resolve_bridge_dll_name({version:?})"
            );
        }
    }

    #[test]
    fn try_parse_version_reads_launcher_command_lines() {
        // Exactly `GameStateClientSeamTests.TryParseVersion_ReadsLauncherCommandLines`.
        let cases: [(&str, Option<&str>); 6] = [
            (
                r"C:\Prism\javaw.exe -cp C:/libs/net/fabricmc/intermediary/26.2/intermediary-26.2.jar;C:/libs/com/mojang/minecraft/26.2/minecraft-26.2-client.jar org.prismlauncher.EntryPoint",
                Some("26.2"),
            ),
            (
                r"C:\libs\log4j-core-2.26.0.jar;C:\libs\minecraft-1.8.9-client.jar net.minecraft.client.main.Main",
                Some("1.8.9"),
            ),
            (
                r"javaw.exe com.moonsworth.lunar.genesis.Genesis --version 26.2 --launcherVersion 3.0",
                Some("26.2"),
            ),
            (
                r"javaw.exe com.moonsworth.lunar.genesis.Genesis --version 26.3 --launcherVersion 3.0",
                Some("26.3"),
            ),
            (
                r"javaw.exe -cp C:/versions/1.21.4/client.jar net.minecraft.client.main.Main --version 1.21.4",
                Some("1.21"),
            ),
            (
                r"javaw.exe -cp C:/libs/log4j-api-2.26.0.jar;C:/libs/log4j-core-2.26.0.jar org.example.Main",
                None,
            ),
        ];
        for (command_line, expected) in cases {
            assert_eq!(
                try_parse_version(command_line),
                expected,
                "try_parse_version({command_line:?})"
            );
        }
    }

    #[test]
    fn try_parse_version_reads_the_equals_form_of_the_version_argument() {
        assert_eq!(
            try_parse_version("java --version=1.8.9 net.minecraft.Main"),
            Some("1.8.9")
        );
        assert_eq!(
            try_parse_version("java --version  26.2 net.minecraft.Main"),
            Some("26.2")
        );
    }

    #[test]
    fn try_parse_version_reads_official_versions_directory() {
        assert_eq!(
            try_parse_version(
                r"javaw.exe -cp C:\Users\me\AppData\Roaming\.minecraft\versions\1.8.9\1.8.9.jar net.minecraft.Main"
            ),
            Some("1.8.9")
        );
    }

    #[test]
    fn try_parse_version_reads_lunar_natives_markers() {
        assert_eq!(
            try_parse_version(
                r"javaw.exe -cp C:\Users\me\.lunarclient\offline\multiver\natives\v26_2\..."
            ),
            Some("26.2")
        );
        assert_eq!(
            try_parse_version(
                r"javaw.exe -Djava.library.path=C:\x\.lunarclient\natives\v1_8\natives"
            ),
            Some("1.8.9")
        );
        assert_eq!(
            try_parse_version(r"javaw.exe -Djava.library.path=C:\x\natives\v1_21_11\natives"),
            Some("1.21")
        );
    }

    // OneLauncher (OneClient) launches: a vanilla cluster reads through the
    // official `versions/<v>/` branch, and a modded one names its version
    // directory `<mc version>-<loader id>`, which the dotted head answers for.
    #[test]
    fn try_parse_version_reads_onelauncher_version_directories() {
        let cases = [
            (
                r"javaw.exe -cp C:\Users\Test\AppData\Roaming\Polyfrost\OneClient\metadata\versions\1.8.9\1.8.9.jar net.minecraft.client.main.Main",
                Some("1.8.9"),
            ),
            (
                r"javaw.exe -XX:ErrorFile=C:\Users\Test\AppData\Roaming\Polyfrost\OneClient\clusters\Hub\crash-reports\hs_err_pid%p.log -cp C:\Users\Test\AppData\Roaming\Polyfrost\OneClient\metadata\versions\26.3-fabric-loader-0.16.14\26.3-fabric-loader-0.16.14.jar net.fabricmc.loader.impl.launch.knot.KnotClient",
                Some("26.3"),
            ),
            (
                r"java -Dfabric.modsFolder=/home/me/.local/share/Polyfrost/OneClient/clusters/SkyBlock/mods -cp /home/me/.local/share/Polyfrost/OneClient/metadata/versions/1.8.9-ornithe-0.19.5/1.8.9-ornithe-0.19.5.jar net.ornithemc.loader.impl.launch.knot.KnotClient",
                Some("1.8.9"),
            ),
            // Forge and NeoForge carry no intermediary, so the suffixed
            // directory is the only evidence the classpath holds.
            (
                r"javaw.exe -cp C:\Users\Test\AppData\Roaming\Polyfrost\OneClient\metadata\versions\1.21.4-forge-52.0.24\1.21.4-forge-52.0.24.jar cpw.mods.bootstraplauncher.BootstrapLauncher",
                Some("1.21"),
            ),
        ];
        for (command_line, expected) in cases {
            assert_eq!(
                try_parse_version(command_line),
                expected,
                "try_parse_version({command_line:?})"
            );
        }
    }

    #[test]
    fn try_parse_version_rejects_lookalike_version_directories() {
        // Not a version directory: nothing dotted after `versions/`, and a
        // dotted head that is not a version.
        assert_eq!(
            try_parse_version(
                r"javaw.exe -cp C:\x\metadata\versions\fabric-loader-0.16.14\fabric-loader-0.16.14.jar net.fabricmc.loader.impl.launch.knot.KnotClient"
            ),
            None
        );
        // A jar named after the version sitting directly in `versions/` is not
        // a version directory, and neither is a suffix with no directory
        // separator after it.
        assert_eq!(
            try_parse_version(r"javaw.exe -cp C:\x\metadata\versions\26.3.jar"),
            None
        );
        assert_eq!(
            try_parse_version(r"javaw.exe -cp C:\x\versions\1.8.9-"),
            None
        );
        assert_eq!(
            try_parse_version(r"javaw.exe -cp C:\x\versions\1.8.9-X"),
            None
        );
    }

    #[test]
    fn try_parse_version_returns_none_for_empty_input() {
        assert_eq!(try_parse_version(""), None);
        assert_eq!(try_parse_version("   "), None);
    }

    #[test]
    fn version_argument_wins_over_a_jar_path() {
        // `--version` is probed first, so a conflicting jar path loses.
        assert_eq!(
            try_parse_version("java -cp minecraft-1.8.9-client.jar --version 26.2"),
            Some("26.2")
        );
    }

    /// A `--version` label this host cannot name does not end the search.
    ///
    /// `--version` is the first probe, and it used to *return* whatever it found — so a
    /// launcher label in that slot (`--version custom`) short-circuited every later probe and
    /// the line reported no version even though its classpath named the client jar. It falls
    /// through now: the jar probe answers, with the canonical label the table gives `1.21.4`.
    #[test]
    fn an_unrecognized_version_label_falls_through_to_the_next_probe() {
        assert_eq!(
            try_parse_version("javaw.exe --version custom -cp C:/libs/minecraft-1.21.4-client.jar net.minecraft.client.main.Main"),
            Some("1.21")
        );
        // The equals form, and a label that is a number the table does not know (`2.26.0` is
        // log4j): both fall through to the versions directory.
        assert_eq!(
            try_parse_version("javaw.exe --version=custom -cp C:/x/versions/26.3/26.3.jar Main"),
            Some("26.3")
        );
        assert_eq!(
            try_parse_version("javaw.exe --version 2.26.0 -cp C:/x/versions/1.8.9/1.8.9.jar Main"),
            Some("1.8.9")
        );
        // Nothing later to find: an unnamed label on its own is still no version.
        assert_eq!(try_parse_version("javaw.exe --version custom"), None);
        // And a label that does normalize still wins over the jar, unchanged.
        assert_eq!(
            try_parse_version("javaw.exe --version 26.2 -cp minecraft-1.8.9-client.jar Main"),
            Some("26.2")
        );
    }
}
