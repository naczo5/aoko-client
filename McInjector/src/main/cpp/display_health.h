#pragma once
// Display-only health extraction shared by Closest Player and Nametags.
//
// Servers can leave the entity health field at a placeholder (usually 20) while
// publishing the real public health either through the below-name scoreboard
// objective or through an explicit heart/HP label on the player's scoreboard
// team/display name. This header only parses and validates those values; the
// bridges keep the raw entity HP untouched for combat, trigger and state logic.

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aoko {
namespace display_health {

constexpr float kMaxHp = 40.0f;
constexpr float kMaxHearts = 20.0f; // 20 hearts == 40 HP, matching the HUD clamp
constexpr std::size_t kMaxTextBytes = 128;
constexpr std::size_t kRawTrustMaxPlayers = 256;
constexpr uint64_t kRawTrustPinnedUntrustedMs = 1000;
constexpr uint64_t kRawTrustPinnedMinSamples = 3;

enum ObjectiveKind {
    OBJECTIVE_NONE = 0,
    OBJECTIVE_HP,
    OBJECTIVE_HEARTS
};

struct Result {
    bool valid;
    float hp;
    Result() : valid(false), hp(0.0f) {}
    Result(bool v, float h) : valid(v), hp(h) {}
};

inline bool IsAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool IsHorizontalSpace(char c) {
    return c == ' ' || c == '\t';
}

inline bool IsAsciiAlpha(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

inline bool IsAsciiDigit(unsigned char c) {
    return c >= '0' && c <= '9';
}

inline bool IsAsciiAlnum(unsigned char c) {
    return IsAsciiAlpha(c) || IsAsciiDigit(c);
}

inline std::string TrimAscii(const std::string& s) {
    std::size_t begin = 0;
    std::size_t end = s.size();
    while (begin < end && IsAsciiSpace(s[begin])) ++begin;
    while (end > begin && IsAsciiSpace(s[end - 1])) --end;
    return s.substr(begin, end - begin);
}

// Strip Minecraft section-sign formatting codes. Strings arrive as Modified
// UTF-8, so U+00A7 may appear as the two-byte sequence C2 A7 or as raw A7.
inline std::string StripFormatting(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size();) {
        const unsigned char c = (unsigned char)raw[i];
        if (c == 0xC2 && i + 1 < raw.size() && (unsigned char)raw[i + 1] == 0xA7) {
            i += 2;
            if (i < raw.size()) ++i;
            continue;
        }
        // Preserve valid multi-byte UTF-8 sequences verbatim so a 0xA7
        // continuation byte (e.g. U+1F9E1 orange heart: F0 9F A7 A1) is not
        // mistaken for a raw single-byte section sign.
        if (c >= 0xC2 && c <= 0xDF && i + 1 < raw.size() &&
            ((unsigned char)raw[i + 1] & 0xC0) == 0x80) {
            out.append(raw, i, 2);
            i += 2;
            continue;
        }
        if (c >= 0xE0 && c <= 0xEF && i + 2 < raw.size() &&
            ((unsigned char)raw[i + 1] & 0xC0) == 0x80 &&
            ((unsigned char)raw[i + 2] & 0xC0) == 0x80) {
            out.append(raw, i, 3);
            i += 3;
            continue;
        }
        if (c >= 0xF0 && c <= 0xF4 && i + 3 < raw.size() &&
            ((unsigned char)raw[i + 1] & 0xC0) == 0x80 &&
            ((unsigned char)raw[i + 2] & 0xC0) == 0x80 &&
            ((unsigned char)raw[i + 3] & 0xC0) == 0x80) {
            out.append(raw, i, 4);
            i += 4;
            continue;
        }
        // Keep truncated UTF-8 lead bytes and any following continuation bytes
        // intact so a trailing 0xA7 continuation byte is not stripped.
        if (c >= 0xC2 && c <= 0xF4) {
            const std::size_t expected = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : 2;
            std::size_t end = i + 1;
            while (end < raw.size() && (end - i) < expected &&
                   ((unsigned char)raw[end] & 0xC0) == 0x80) {
                ++end;
            }
            out.append(raw, i, end - i);
            i = end;
            continue;
        }
        if (c == 0xA7) {
            ++i;
            if (i < raw.size()) ++i;
            continue;
        }
        out.push_back(raw[i]);
        ++i;
    }
    return out;
}

inline std::string LowerAscii(const std::string& s) {
    std::string out = s;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') {
            out[i] = (char)(out[i] - 'A' + 'a');
        }
    }
    return out;
}

// Filled heart glyphs: U+2764 HEAVY BLACK HEART, U+2665 BLACK HEART SUIT,
// U+2765 ROTATED HEAVY BLACK HEART, U+2763 HEAVY HEART EXCLAMATION MARK ORNAMENT,
// plus common heart emoji U+1F493-U+1F49F, U+1F5A4 BLACK HEART and U+1F9E1
// ORANGE HEART.
inline int HeartGlyphLength(const std::string& s, std::size_t pos) {
    if (pos + 2 < s.size()) {
        const unsigned char a = (unsigned char)s[pos];
        const unsigned char b = (unsigned char)s[pos + 1];
        const unsigned char c = (unsigned char)s[pos + 2];
        if (a == 0xE2 && b == 0x9D && (c == 0xA3 || c == 0xA4 || c == 0xA5)) return 3;
        if (a == 0xE2 && b == 0x99 && c == 0xA5) return 3;
    }
    if (pos + 3 < s.size()) {
        const unsigned char a = (unsigned char)s[pos];
        const unsigned char b = (unsigned char)s[pos + 1];
        const unsigned char c = (unsigned char)s[pos + 2];
        const unsigned char d = (unsigned char)s[pos + 3];
        if (a == 0xF0 && b == 0x9F && c == 0x92 && d >= 0x93 && d <= 0x9F) return 4;
        if (a == 0xF0 && b == 0x9F && c == 0x96 && d == 0xA4) return 4;
        if (a == 0xF0 && b == 0x9F && c == 0xA7 && d == 0xA1) return 4;
    }
    return 0;
}

// Empty / outline heart glyph: U+2661 WHITE HEART SUIT. Allowed as a label icon
// next to a number or in a heart bar without contributing filled HP.
inline int EmptyHeartGlyphLength(const std::string& s, std::size_t pos) {
    if (pos + 2 >= s.size()) return 0;
    if ((unsigned char)s[pos] == 0xE2 && (unsigned char)s[pos + 1] == 0x99 &&
        (unsigned char)s[pos + 2] == 0xA1) return 3;
    return 0;
}

inline int AnyHeartGlyphLength(const std::string& s, std::size_t pos) {
    const int filled = HeartGlyphLength(s, pos);
    return filled > 0 ? filled : EmptyHeartGlyphLength(s, pos);
}

// U+FE0F variation selector that can trail an emoji heart.
inline int VariationSelectorLength(const std::string& s, std::size_t pos) {
    if (pos + 2 >= s.size()) return 0;
    if ((unsigned char)s[pos] == 0xEF && (unsigned char)s[pos + 1] == 0xB8 &&
        (unsigned char)s[pos + 2] == 0x8F) return 3;
    return 0;
}

inline bool ParseNumberForward(const std::string& s, std::size_t pos,
                               std::size_t* endOut, float* valueOut) {
    if (!endOut || !valueOut || pos >= s.size() || !IsAsciiDigit((unsigned char)s[pos])) return false;
    std::size_t i = pos;
    int integerPart = 0;
    int integerDigits = 0;
    while (i < s.size() && IsAsciiDigit((unsigned char)s[i])) {
        if (++integerDigits > 4) return false;
        integerPart = integerPart * 10 + (s[i] - '0');
        ++i;
    }
    int fractionPart = 0;
    int fractionScale = 1;
    int fractionDigits = 0;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && IsAsciiDigit((unsigned char)s[i])) {
            if (++fractionDigits > 2) return false;
            fractionPart = fractionPart * 10 + (s[i] - '0');
            fractionScale *= 10;
            ++i;
        }
        if (fractionDigits == 0) return false;
    }
    *endOut = i;
    *valueOut = (float)integerPart + (float)fractionPart / (float)fractionScale;
    return true;
}

inline bool ParseNumberBackward(const std::string& s, std::size_t end,
                                std::size_t* startOut, float* valueOut) {
    if (!startOut || !valueOut || end == 0 || end > s.size()) return false;
    std::size_t digitsStart = end;
    int digitCount = 0;
    while (digitsStart > 0 && IsAsciiDigit((unsigned char)s[digitsStart - 1])) {
        --digitsStart;
        if (++digitCount > 6) return false;
    }
    if (digitCount == 0) return false;
    std::size_t start = digitsStart;
    if (digitsStart > 0 && s[digitsStart - 1] == '.') {
        if (digitCount > 2) return false;
        start = digitsStart - 1;
        int integerDigits = 0;
        while (start > 0 && IsAsciiDigit((unsigned char)s[start - 1])) {
            --start;
            if (++integerDigits > 4) return false;
        }
        if (integerDigits == 0) return false;
    } else if (digitCount > 4) {
        return false;
    }
    std::size_t parsedEnd = 0;
    float value = 0.0f;
    if (!ParseNumberForward(s, start, &parsedEnd, &value) || parsedEnd != end) return false;
    *startOut = start;
    *valueOut = value;
    return true;
}

inline bool NumberBoundaryAfter(const std::string& s, std::size_t pos) {
    if (pos >= s.size()) return true;
    const unsigned char c = (unsigned char)s[pos];
    return !IsAsciiAlpha(c) && c != '_' && c != '.';
}

inline bool NumberBoundaryBefore(const std::string& s, std::size_t pos) {
    if (pos == 0) return true;
    const unsigned char c = (unsigned char)s[pos - 1];
    return !IsAsciiAlpha(c) && !IsAsciiDigit(c) && c != '_' && c != '.';
}

enum FractionStatus {
    FRACTION_NONE = 0,
    FRACTION_VALID,
    FRACTION_INVALID
};

// If a parsed number sits on the right side of a "current/max" fraction (such
// as "7/20 ❤", "24/20 ❤", or "7.5 / 20 HP"), extract the current value on the
// left side. Rejects non-Minecraft scales such as "5/100 ❤" or out-of-range
// numerators instead of silently falling back to the denominator.
inline FractionStatus ParseCurrentBeforeSlash(const std::string& s, std::size_t maxNumStart,
                                              float maxVal, float maxAllowed,
                                              float* currentOut) {
    if (!currentOut || maxNumStart == 0) return FRACTION_NONE;
    std::size_t slash = maxNumStart;
    while (slash > 0 && IsHorizontalSpace(s[slash - 1])) --slash;
    if (slash == 0 || s[slash - 1] != '/') return FRACTION_NONE;
    --slash;
    while (slash > 0 && IsHorizontalSpace(s[slash - 1])) --slash;
    std::size_t curStart = 0;
    float curVal = 0.0f;
    if (slash == 0 || !IsAsciiDigit((unsigned char)s[slash - 1])) return FRACTION_NONE;
    if (!ParseNumberBackward(s, slash, &curStart, &curVal)) return FRACTION_INVALID;
    if (!NumberBoundaryBefore(s, curStart)) return FRACTION_INVALID;
    if (!(maxVal > 0.0f) || maxVal > maxAllowed || curVal < 0.0f || curVal > maxAllowed) {
        return FRACTION_INVALID;
    }
    *currentOut = curVal;
    return FRACTION_VALID;
}

// Parse explicit health text: "HP 12", "HP: 7.5", "12 HP", "health 9",
// "6 hearts", "❤ 6", "6❤", "7/20 ❤", or a run of 2-20 heart glyphs. A number
// attached to a heart icon is an HP-valued display label (the ACTest nametag
// format); the word "heart(s)" and a repeated glyph run are explicit heart
// counts. Only numbers tied directly to an explicit label are read; unrelated
// numbers are ignored.
inline Result ParseExplicitHealthText(const std::string& raw) {
    if (raw.empty() || raw.size() > 512) return Result();
    std::string text = TrimAscii(StripFormatting(raw));
    if (text.empty() || text.size() > kMaxTextBytes) return Result();
    std::string lower = LowerAscii(text);

    bool sawExplicit = false;
    bool invalid = false;
    bool haveAgreed = false;
    float agreedHp = 0.0f;
    auto addCandidate = [&](float hp, bool valid) {
        sawExplicit = true;
        if (!valid || !std::isfinite(hp) || hp < 0.0f || hp > kMaxHp) {
            invalid = true;
            return;
        }
        if (!haveAgreed) {
            haveAgreed = true;
            agreedHp = hp;
        } else if (std::fabs(agreedHp - hp) > 0.01f) {
            invalid = true;
        }
    };

    for (std::size_t i = 0; i < text.size();) {
        int glyphLen = AnyHeartGlyphLength(text, i);
        if (glyphLen > 0) {
            const std::size_t runStart = i;
            std::size_t runEnd = i;
            int filledCount = 0;
            int totalGlyphCount = 0;
            while (runEnd < text.size()) {
                int filled = HeartGlyphLength(text, runEnd);
                int g = filled > 0 ? filled : EmptyHeartGlyphLength(text, runEnd);
                if (g > 0) {
                    if (filled > 0) ++filledCount;
                    ++totalGlyphCount;
                    runEnd += g;
                    int vs = VariationSelectorLength(text, runEnd);
                    if (vs > 0) runEnd += vs;
                    continue;
                }
                if (IsHorizontalSpace(text[runEnd])) {
                    std::size_t peek = runEnd;
                    while (peek < text.size() && IsHorizontalSpace(text[peek])) ++peek;
                    if (AnyHeartGlyphLength(text, peek) > 0) {
                        runEnd = peek;
                        continue;
                    }
                }
                break;
            }

            bool foundNumber = false;
            // Number immediately before the heart run: "6❤", "7/20 ❤"
            {
                std::size_t before = runStart;
                while (before > 0 && IsHorizontalSpace(text[before - 1])) --before;
                std::size_t numStart = 0;
                float num = 0.0f;
                if (before > 0 && IsAsciiDigit((unsigned char)text[before - 1]) &&
                    ParseNumberBackward(text, before, &numStart, &num) &&
                    NumberBoundaryBefore(text, numStart)) {
                    foundNumber = true;
                    float fracCur = 0.0f;
                    const FractionStatus fs = ParseCurrentBeforeSlash(
                        text, numStart, num, kMaxHp, &fracCur);
                    if (fs == FRACTION_VALID) {
                        addCandidate(fracCur, fracCur <= kMaxHp);
                    } else if (fs == FRACTION_INVALID) {
                        addCandidate(0.0f, false);
                    } else {
                        addCandidate(num, num <= kMaxHp);
                    }
                }
            }
            // Number immediately after the heart run: "❤ 6", "❤6"
            {
                std::size_t after = runEnd;
                while (after < text.size() && IsHorizontalSpace(text[after])) ++after;
                std::size_t numEnd = 0;
                float num = 0.0f;
                if (after < text.size() && IsAsciiDigit((unsigned char)text[after]) &&
                    ParseNumberForward(text, after, &numEnd, &num) &&
                    NumberBoundaryAfter(text, numEnd)) {
                    foundNumber = true;
                    addCandidate(num, num <= kMaxHp);
                }
            }
            if (!foundNumber && totalGlyphCount >= 2) {
                addCandidate((float)filledCount * 2.0f,
                             (float)filledCount <= kMaxHearts && (float)totalGlyphCount <= kMaxHearts);
            }
            i = runEnd;
            continue;
        }

        // Case-insensitive keyword scan at word boundaries.
        auto matchKeyword = [&](const char* word, std::size_t* endOut) -> bool {
            const std::size_t len = std::char_traits<char>::length(word);
            if (i + len > lower.size()) return false;
            for (std::size_t k = 0; k < len; ++k) {
                if (lower[i + k] != word[k]) return false;
            }
            if (i > 0) {
                const unsigned char prev = (unsigned char)lower[i - 1];
                if (IsAsciiAlpha(prev) || prev == '_') return false;
            }
            const std::size_t end = i + len;
            if (end < lower.size()) {
                const unsigned char next = (unsigned char)lower[end];
                if (IsAsciiAlpha(next) || next == '_') return false;
            }
            *endOut = end;
            return true;
        };

        std::size_t keywordEnd = 0;
        bool isHeartWord = false;
        bool matched = false;
        if (matchKeyword("hp", &keywordEnd)) {
            matched = true;
        } else if (matchKeyword("health", &keywordEnd)) {
            matched = true;
        } else if (matchKeyword("hearts", &keywordEnd)) {
            matched = true;
            isHeartWord = true;
        } else if (matchKeyword("heart", &keywordEnd)) {
            matched = true;
            isHeartWord = true;
        }
        if (!matched) {
            ++i;
            continue;
        }

        bool foundNumber = false;
        // Number after keyword, allowing horizontal spaces and one ':'/'=' separator.
        {
            std::size_t after = keywordEnd;
            while (after < text.size() && IsHorizontalSpace(text[after])) ++after;
            if (after < text.size() && (text[after] == ':' || text[after] == '=')) {
                ++after;
                while (after < text.size() && IsHorizontalSpace(text[after])) ++after;
            }
            std::size_t numEnd = 0;
            float num = 0.0f;
            if (after < text.size() && IsAsciiDigit((unsigned char)text[after]) &&
                ParseNumberForward(text, after, &numEnd, &num) &&
                NumberBoundaryAfter(text, numEnd)) {
                foundNumber = true;
                if (isHeartWord) addCandidate(num * 2.0f, num <= kMaxHearts);
                else addCandidate(num, num <= kMaxHp);
            }
        }
        // Number before keyword: "12 HP", "6 hearts", "20HP", "7/20 HP".
        {
            std::size_t before = i;
            while (before > 0 && IsHorizontalSpace(text[before - 1])) --before;
            if (before > 0 && (text[before - 1] == ':' || text[before - 1] == '=')) {
                --before;
                while (before > 0 && IsHorizontalSpace(text[before - 1])) --before;
            }
            std::size_t numStart = 0;
            float num = 0.0f;
            if (before > 0 && IsAsciiDigit((unsigned char)text[before - 1]) &&
                ParseNumberBackward(text, before, &numStart, &num) &&
                NumberBoundaryBefore(text, numStart)) {
                foundNumber = true;
                float fracCur = 0.0f;
                const float maxAllowed = isHeartWord ? kMaxHearts : kMaxHp;
                const FractionStatus fs = ParseCurrentBeforeSlash(
                    text, numStart, num, maxAllowed, &fracCur);
                if (fs == FRACTION_VALID) {
                    if (isHeartWord) addCandidate(fracCur * 2.0f, fracCur <= kMaxHearts);
                    else addCandidate(fracCur, fracCur <= kMaxHp);
                } else if (fs == FRACTION_INVALID) {
                    addCandidate(0.0f, false);
                } else {
                    if (isHeartWord) addCandidate(num * 2.0f, num <= kMaxHearts);
                    else addCandidate(num, num <= kMaxHp);
                }
            }
        }
        // Keyword plus a malformed/out-of-range attached number is an explicit
        // label that failed validation, not unrelated text.
        if (!foundNumber) {
            std::size_t after = keywordEnd;
            while (after < text.size() && IsHorizontalSpace(text[after])) ++after;
            if (after < text.size() && (text[after] == ':' || text[after] == '=')) {
                ++after;
                while (after < text.size() && IsHorizontalSpace(text[after])) ++after;
            }
            if (after < text.size() && IsAsciiDigit((unsigned char)text[after])) {
                addCandidate(0.0f, false);
            } else {
                std::size_t before = i;
                while (before > 0 && IsHorizontalSpace(text[before - 1])) --before;
                if (before > 0 && IsAsciiDigit((unsigned char)text[before - 1])) {
                    addCandidate(0.0f, false);
                }
            }
        }
        i = keywordEnd;
    }

    if (invalid || !sawExplicit || !haveAgreed) return Result();
    return Result(true, agreedHp);
}

inline void StripPlayerNameTokens(std::string& decoration, const std::string& rawName) {
    std::string name = TrimAscii(StripFormatting(rawName));
    if (name.empty()) return;
    std::size_t pos = decoration.find(name);
    int removals = 0;
    while (pos != std::string::npos && removals < 8) {
        decoration.erase(pos, name.size());
        ++removals;
        pos = decoration.find(name, pos);
    }
}

// Remove the player's own name and any custom nickname from their decorated
// display text so only team prefix/suffix labels are parsed. Without the custom
// nickname, a name like "❤ 5" would be read as a health label.
inline Result ParsePlayerLabelHealth(const std::string& displayText,
                                     const std::string& playerName,
                                     const std::string& customName = std::string()) {
    if (displayText.empty() || displayText.size() > 512) return Result();
    std::string decoration = TrimAscii(StripFormatting(displayText));
    StripPlayerNameTokens(decoration, playerName);
    StripPlayerNameTokens(decoration, customName);
    decoration = TrimAscii(decoration);
    if (decoration.empty()) return Result();
    return ParseExplicitHealthText(decoration);
}

// Parse text from a passenger or overhead hologram entity (ArmorStand /
// TextDisplay). Parses each newline-delimited line independently so unrelated
// lines (e.g. Elo or level above/below health) never merge across newlines,
// and strips the player's own name from each line.
inline Result ParseHologramHealthText(const std::string& raw,
                                      const std::string& playerName = std::string()) {
    if (raw.empty() || raw.size() > 512) return Result();
    std::string stripped = StripFormatting(raw);
    bool haveAgreed = false;
    float agreedHp = 0.0f;
    std::size_t pos = 0;
    while (pos <= stripped.size()) {
        std::size_t nl = stripped.find('\n', pos);
        std::size_t end = (nl == std::string::npos) ? stripped.size() : nl;
        std::string line = TrimAscii(stripped.substr(pos, end - pos));
        if (!playerName.empty()) StripPlayerNameTokens(line, playerName);
        line = TrimAscii(line);
        if (!line.empty()) {
            const Result r = ParseExplicitHealthText(line);
            if (r.valid) {
                if (!haveAgreed) {
                    haveAgreed = true;
                    agreedHp = r.hp;
                } else if (std::fabs(agreedHp - r.hp) > 0.01f) {
                    return Result();
                }
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return haveAgreed ? Result(true, agreedHp) : Result();
}

// Classify an objective display name as an explicit HP/heart unit label.
// The score is carried separately, so a label containing digits is rejected.
inline ObjectiveKind ClassifyObjectiveLabel(const std::string& rawDisplayName) {
    if (rawDisplayName.empty() || rawDisplayName.size() > 512) return OBJECTIVE_NONE;
    std::string text = TrimAscii(StripFormatting(rawDisplayName));
    if (text.empty() || text.size() > 64) return OBJECTIVE_NONE;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (IsAsciiDigit((unsigned char)text[i])) return OBJECTIVE_NONE;
    }
    std::string compact;
    compact.reserve(text.size());
    bool sawHeart = false;
    for (std::size_t i = 0; i < text.size();) {
        int g = AnyHeartGlyphLength(text, i);
        if (g > 0) {
            sawHeart = true;
            i += g;
            int vs = VariationSelectorLength(text, i);
            if (vs > 0) i += vs;
            continue;
        }
        const unsigned char c = (unsigned char)text[i];
        if (IsAsciiSpace((char)c) || c == ':' || c == '=' || c == '-' || c == '_' ||
            c == '[' || c == ']' || c == '(' || c == ')' || c == '|' || c == '/' ||
            c == '{' || c == '}') {
            ++i;
            continue;
        }
        if (IsAsciiAlpha(c)) {
            compact.push_back((char)((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
            ++i;
            continue;
        }
        // Any other symbol (currency, punctuation, CJK marker) makes the label
        // ambiguous; refuse to guess.
        return OBJECTIVE_NONE;
    }
    // An explicit text unit wins even when paired with a heart icon: "❤ HP" /
    // "Health ♥" stay HP-valued and "❤ hearts" stays a heart count. A
    // glyph-only objective uses the same HP-valued icon convention as a
    // numeric nametag label. Anything else ("❤ Kills") stays ambiguous.
    if (!compact.empty()) {
        if (compact == "hp" || compact == "health") return OBJECTIVE_HP;
        if (compact == "heart" || compact == "hearts") return OBJECTIVE_HEARTS;
        return OBJECTIVE_NONE;
    }
    if (sawHeart) return OBJECTIVE_HP;
    return OBJECTIVE_NONE;
}

// True when an objective display label carries no letters or digits (empty,
// whitespace, or decorative punctuation only), so falling back to the
// internal objective name cannot override an explicit non-health title like
// "Kills" or "Balance".
inline bool IsDecorativeObjectiveLabel(const std::string& rawDisplayName) {
    if (rawDisplayName.size() > 512) return false;
    const std::string text = TrimAscii(StripFormatting(rawDisplayName));
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (IsAsciiAlnum((unsigned char)text[i])) return false;
    }
    return true;
}

// Objective internal name (e.g. "health", "hp", "hearts", "heart") used as a
// fallback when the display label and criteria are not explicit.
inline ObjectiveKind ClassifyObjectiveInternalName(const std::string& rawName) {
    std::string name = TrimAscii(LowerAscii(StripFormatting(rawName)));
    std::size_t colon = name.find(':');
    if (colon != std::string::npos) name = name.substr(colon + 1);
    if (name.empty() || name.size() > 64) return OBJECTIVE_NONE;
    if (name == "health" || name == "hp") return OBJECTIVE_HP;
    if (name == "heart" || name == "hearts") return OBJECTIVE_HEARTS;
    return OBJECTIVE_NONE;
}

inline ObjectiveKind ClassifyHealthObjective(const std::string& criteriaName,
                                             const std::string& displayName,
                                             const std::string& objectiveName = "") {
    std::string criteria = TrimAscii(LowerAscii(StripFormatting(criteriaName)));
    std::size_t colon = criteria.find(':');
    if (colon != std::string::npos) criteria = criteria.substr(colon + 1);
    if (criteria == "health") return OBJECTIVE_HP;
    const ObjectiveKind displayKind = ClassifyObjectiveLabel(displayName);
    if (displayKind != OBJECTIVE_NONE) return displayKind;
    if (!IsDecorativeObjectiveLabel(displayName)) return OBJECTIVE_NONE;
    return ClassifyObjectiveInternalName(objectiveName);
}

inline Result ScoreToHealth(ObjectiveKind kind, int score) {
    if (score < 0) return Result();
    if (kind == OBJECTIVE_HP) {
        if ((float)score > kMaxHp) return Result();
        return Result(true, (float)score);
    }
    if (kind == OBJECTIVE_HEARTS) {
        if ((float)score > kMaxHearts) return Result();
        return Result(true, (float)score * 2.0f);
    }
    return Result();
}

inline Result ResolveObjectiveHealth(const std::string& criteriaName,
                                     const std::string& displayName,
                                     int score,
                                     const std::string& objectiveName = "") {
    return ScoreToHealth(ClassifyHealthObjective(criteriaName, displayName, objectiveName),
                         score);
}

// Tracks whether raw entity HP is trustworthy as a display-health fallback.
// Some servers pin the raw entity health field to 1.0 while publishing the real
// health through the scoreboard. Evidence is sticky for the current world
// until reset() is called on a world change / leaving the world.
class RawHealthTrust {
public:
    RawHealthTrust() : worldSpoofed_(false), playerCount_(0) {}

    // Observe one sample for a player. hasDisplayHp/displayHp carry any
    // explicit objective or label health resolved separately.
    void observe(uint64_t playerKey, float rawHp, bool hasDisplayHp, float displayHp,
                 uint64_t nowMs) {
        if (!std::isfinite(rawHp)) {
            PlayerState* existing = FindPlayer(playerKey);
            if (existing) ResetPinned(*existing);
            return;
        }
        PlayerState& state = FindOrCreate(playerKey, nowMs);
        state.lastSeenMs = nowMs;
        if (hasDisplayHp && std::isfinite(displayHp)) {
            // Only a clear upward disagreement (raw pinned near 0-1 while the
            // display reports >= 2.5 HP) proves the raw field lies. Death
            // transitions (raw 1 -> display 0) and half-heart rounding
            // (raw 1 -> display 2) must not mark the whole world spoofed.
            if (rawHp <= 1.0f && displayHp >= 2.5f && (displayHp - rawHp) >= 1.5f) {
                worldSpoofed_ = true;
            }
            ResetPinned(state);
            return;
        }
        if (!hasDisplayHp && rawHp > 0.0f && rawHp <= 1.0f) {
            if (!state.pinned || nowMs < state.firstPinnedMs) {
                state.pinned = true;
                state.firstPinnedMs = nowMs;
                state.pinnedSamples = 1;
            } else {
                ++state.pinnedSamples;
            }
            state.lastPinnedMs = nowMs;
            return;
        }
        // Raw HP moved off the 1.0 pin (including death at 0): clear the timer
        // so a normal player passing through 1 HP is not falsely suppressed.
        ResetPinned(state);
    }

    // True when rawHp may be used as the display fallback for this player.
    bool rawTrusted(uint64_t playerKey, float rawHp) const {
        if (!std::isfinite(rawHp)) return false;
        if (rawHp > 1.5f) return true;
        if (worldSpoofed_) return false;
        const PlayerState* state = FindPlayer(playerKey);
        if (!state || !state->pinned) return true;
        if (state->pinnedSamples < kRawTrustPinnedMinSamples) return true;
        if (state->lastPinnedMs < state->firstPinnedMs) return true;
        if (state->lastPinnedMs - state->firstPinnedMs < kRawTrustPinnedUntrustedMs) {
            return true;
        }
        return !(rawHp > 0.0f && rawHp <= 1.0f);
    }

    bool worldSpoofed() const { return worldSpoofed_; }

    std::size_t trackedPlayerCount() const { return playerCount_; }

    // Clear all per-world spoof evidence on world transition / left-world.
    void reset() {
        worldSpoofed_ = false;
        playerCount_ = 0;
    }

private:
    struct PlayerState {
        uint64_t key;
        bool pinned;
        uint64_t firstPinnedMs;
        uint64_t lastPinnedMs;
        uint64_t pinnedSamples;
        uint64_t lastSeenMs;
        PlayerState()
            : key(0), pinned(false), firstPinnedMs(0), lastPinnedMs(0), pinnedSamples(0),
              lastSeenMs(0) {}
    };

    static void ResetPinned(PlayerState& state) {
        state.pinned = false;
        state.firstPinnedMs = 0;
        state.lastPinnedMs = 0;
        state.pinnedSamples = 0;
    }

    PlayerState* FindPlayer(uint64_t key) {
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (players_[i].key == key) return &players_[i];
        }
        return nullptr;
    }

    const PlayerState* FindPlayer(uint64_t key) const {
        for (std::size_t i = 0; i < playerCount_; ++i) {
            if (players_[i].key == key) return &players_[i];
        }
        return nullptr;
    }

    PlayerState& FindOrCreate(uint64_t key, uint64_t nowMs) {
        PlayerState* existing = FindPlayer(key);
        if (existing) return *existing;
        std::size_t index = playerCount_;
        if (playerCount_ >= kRawTrustMaxPlayers) {
            // Evict the least recently observed player to stay bounded.
            index = 0;
            for (std::size_t i = 1; i < playerCount_; ++i) {
                if (players_[i].lastSeenMs < players_[index].lastSeenMs) index = i;
            }
        } else {
            ++playerCount_;
        }
        PlayerState& state = players_[index];
        state = PlayerState();
        state.key = key;
        state.lastSeenMs = nowMs;
        return state;
    }

    bool worldSpoofed_;
    std::size_t playerCount_;
    PlayerState players_[kRawTrustMaxPlayers];
};

// Precedence for display health: structured scoreboard value, explicit
// player-bound label, then the original JNI entity health (when trusted).
inline Result ChooseDisplayHealth(const Result& objective, const Result& label,
                                  bool rawValid, float rawHealth,
                                  bool rawTrusted = true) {
    if (objective.valid) return objective;
    if (label.valid) return label;
    if (rawTrusted && rawValid && std::isfinite(rawHealth) && rawHealth >= 0.0f) {
        return Result(true, rawHealth);
    }
    return Result();
}

} // namespace display_health
} // namespace aoko
