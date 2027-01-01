#pragma once
// transport/action_ack.h
// Last moduleAction acknowledgement shared by both bridges. requestId lets the
// loader distinguish a delivered action from one lost on the socket.

#include "win_sync.h"

#include <string>

namespace lc {
namespace transport {

class LastActionState {
public:
    LastActionState();

    void Set(int requestId, const char* result);
    void Reset();
    std::string LastActionJson() const;

private:
    mutable Mutex _mutex;
    int _requestId;
    std::string _result;
};

} // namespace transport
} // namespace lc
