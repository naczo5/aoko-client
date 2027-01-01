#pragma once
// transport/state_json.h
// Safe JSON string escaping and object field helpers shared by both bridges.
// Field selection and partial/full state rules stay in each bridge.

#include <string>

namespace lc {
namespace transport {

// Escapes quotes, backslashes and every control byte below 0x20 so a value can
// never end the newline-delimited JSON frame early.
void AppendJsonEscapedString(std::string& out, const std::string& value);
std::string JsonEscape(const std::string& value);

class JsonObjectWriter {
public:
    JsonObjectWriter();

    void Bool(const char* key, bool value);
    void String(const char* key, const std::string& value);
    void Int(const char* key, int value);
    void UInt64(const char* key, unsigned long long value);
    void Raw(const char* key, const std::string& rawJson);
    // Appends one or more already-encoded members (for LastActionJson()).
    void RawMembers(const std::string& rawMembers);

    std::string FinishLine();

private:
    void BeginMember(const char* key);

    std::string _out;
    bool _hasMembers;
};

} // namespace transport
} // namespace lc
