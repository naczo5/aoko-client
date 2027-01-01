#pragma once
// jni_core/text.h
// Name, JSON and JNI-string helpers shared by bridge.cpp (1.8.9) and
// bridge_261.cpp (1.21 / 26.x).
//
// Every helper here is a pure function over plain values: no bridge global, no
// socket, no renderer state. Utf8FromJString is the only JNI call and it reads
// one string and releases it immediately.

#include <jni.h>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>

namespace lc {

// Collapse whitespace runs to one space, drop control bytes and trim the tail:
// the shape a player-list line is compared in.
inline std::string NormalizeNameSpaces(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    bool wasSpace = false;
    for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = (unsigned char)in[i];
        if (c < 32) continue;
        bool isSpace = std::isspace(c) != 0;
        if (isSpace) {
            if (!wasSpace && !out.empty()) out.push_back(' ');
        } else {
            out.push_back((char)c);
        }
        wasSpace = isSpace;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// A bare account name: 3..16 alphanumerics or underscore, nothing else.
inline bool IsLikelyProfileName(const std::string& name) {
    if (name.size() < 3 || name.size() > 16) return false;
    for (char ch : name) {
        unsigned char c = (unsigned char)ch;
        if (std::isalnum(c) || c == '_') continue;
        return false;
    }
    return true;
}

// JSON has no NaN/Infinity literal; substitute the fallback so the payload the
// loader parses stays well formed.
inline double JsonFiniteNumber(double value, double fallback) {
    return std::isfinite(value) ? value : fallback;
}

// TrueType/OpenType headers: 00 01 00 00, "OTTO", "true", "ttcf"
inline bool IsLikelyFontBinary(const std::string& path) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f.good()) return false;
    unsigned char hdr[4] = {0};
    f.read((char*)hdr, 4);
    if (f.gcount() < 4) return false;
    if (hdr[0] == 0x00 && hdr[1] == 0x01 && hdr[2] == 0x00 && hdr[3] == 0x00) return true;
    if (hdr[0] == 'O' && hdr[1] == 'T' && hdr[2] == 'T' && hdr[3] == 'O') return true;
    if (hdr[0] == 't' && hdr[1] == 'r' && hdr[2] == 'u' && hdr[3] == 'e') return true;
    if (hdr[0] == 't' && hdr[1] == 't' && hdr[2] == 'c' && hdr[3] == 'f') return true;
    return false;
}

// UTF-8 read of one Java string, released before returning.
inline std::string Utf8FromJString(JNIEnv* env, jstring js) {
    if (!env || !js) return "";
    const char* c = env->GetStringUTFChars(js, nullptr);
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(js, c);
    return out;
}

// FNV-1a over the stable display name: the id the fight-status overlay compares
// across polls. 0 is reserved as "no id", so it maps to 1.
inline std::uint64_t StableFightStatusId(const std::string& name) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (unsigned char ch : name) {
        hash ^= (std::uint64_t)ch;
        hash *= 1099511628211ULL;
    }
    return hash == 0 ? 1 : hash;
}

} // namespace lc
