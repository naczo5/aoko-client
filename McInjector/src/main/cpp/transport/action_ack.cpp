// transport/action_ack.cpp
// Shared LastActionState implementation.

#include "transport/action_ack.h"

namespace lc {
namespace transport {

LastActionState::LastActionState() : _requestId(0) {}

void LastActionState::Set(int requestId, const char* result) {
    if (requestId <= 0) return;
    LockGuard lk(_mutex);
    // A delayed older packet must not overwrite the newest acknowledgement.
    if (requestId < _requestId) return;
    _requestId = requestId;
    _result = result ? result : "";
}

void LastActionState::Reset() {
    LockGuard lk(_mutex);
    _requestId = 0;
    _result.clear();
}

std::string LastActionState::LastActionJson() const {
    LockGuard lk(const_cast<Mutex&>(_mutex));
    std::string out = "\"lastActionId\":" + std::to_string(_requestId);
    out += ",\"lastActionResult\":\"" + _result + "\"";
    return out;
}

} // namespace transport
} // namespace lc
