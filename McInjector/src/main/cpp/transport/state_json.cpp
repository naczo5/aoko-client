// transport/state_json.cpp
// Shared JSON escaping and state-object field writer.

#include "transport/state_json.h"

#include <cstdio>

namespace lc {
namespace transport {

void AppendJsonEscapedString(std::string& out, const std::string& value) {
    for (char c : value) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char escaped[8];
                snprintf(escaped, sizeof(escaped), "\\u%04x",
                         (unsigned)(unsigned char)c);
                out += escaped;
            } else {
                out += c;
            }
            break;
        }
    }
}

std::string JsonEscape(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8);
    AppendJsonEscapedString(out, value);
    return out;
}

JsonObjectWriter::JsonObjectWriter() : _out("{"), _hasMembers(false) {}

void JsonObjectWriter::BeginMember(const char* key) {
    if (_hasMembers) _out += ',';
    _hasMembers = true;
    _out += '"';
    _out += key;
    _out += "\":";
}

void JsonObjectWriter::Bool(const char* key, bool value) {
    BeginMember(key);
    _out += value ? "true" : "false";
}

void JsonObjectWriter::String(const char* key, const std::string& value) {
    BeginMember(key);
    _out += '"';
    AppendJsonEscapedString(_out, value);
    _out += '"';
}

void JsonObjectWriter::Int(const char* key, int value) {
    BeginMember(key);
    _out += std::to_string(value);
}

void JsonObjectWriter::UInt64(const char* key, unsigned long long value) {
    BeginMember(key);
    _out += std::to_string(value);
}

void JsonObjectWriter::Raw(const char* key, const std::string& rawJson) {
    BeginMember(key);
    _out += rawJson;
}

void JsonObjectWriter::RawMembers(const std::string& rawMembers) {
    if (rawMembers.empty()) return;
    if (_hasMembers) _out += ',';
    _hasMembers = true;
    _out += rawMembers;
}

std::string JsonObjectWriter::FinishLine() {
    _out += "}\n";
    return _out;
}

} // namespace transport
} // namespace lc
