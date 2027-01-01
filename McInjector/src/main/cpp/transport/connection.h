#pragma once
// transport/connection.h
// Newline-framed receive path and commandResult reply drain shared by both
// bridges. Each line is handed to the callback as soon as its framing segment is
// observed, so tracker replies (oversize commands) and normal command replies
// stay in wire FIFO order across mixed recv chunks.

#include "bridge_transport.h"
#include "bounded_newline_buffer.h"
#include "jni_core/account_command_router.h"

#include <cstddef>
#include <string>
#include <vector>

namespace lc {
namespace transport {

enum ReceiveStatus {
    kReceiveData,
    kReceiveClosed,
    kReceiveWouldBlock,
    kReceiveError
};

typedef int (*SendLineFn)(SOCKET, const std::string&);
typedef void (*LineHandlerFn)(const std::string& line, void* context);

class ConnectionFramer {
public:
    // recvChunkBytes matches the bridge's stack buffer (2048 legacy, 4096
    // modern); the actual recv call uses one byte less, as before.
    explicit ConnectionFramer(std::size_t recvChunkBytes);

    ReceiveStatus Receive(SOCKET sock, LineHandlerFn onLine, void* context,
                          TransportLogFn log);

    // Feed an already-read chunk line-by-line through the tracker and frame
    // buffer, invoking onLine in wire order.
    void ObserveChunk(const char* data, std::size_t length,
                      LineHandlerFn onLine, void* context, TransportLogFn log);

private:
    std::size_t _recvBytes;
    std::vector<char> _chunk;
    BoundedNewlineBuffer _buffer;
    AccountCommandRouter::InboundCommandTracker _tracker;
    std::vector<std::string> _lines;
};

// Drains queued commandResult lines in FIFO order: stops without popping on
// backpressure (0) and clears the backlog on a terminal send failure (<0).
void DrainCommandReplies(SendLineFn sendLine, SOCKET sock);

} // namespace transport
} // namespace lc
