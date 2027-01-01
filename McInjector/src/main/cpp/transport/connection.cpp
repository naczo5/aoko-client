// transport/connection.cpp
// Shared receive framing and command reply drain.

#include "transport/connection.h"

#include <cstring>

namespace lc {
namespace transport {

ConnectionFramer::ConnectionFramer(std::size_t recvChunkBytes)
    : _recvBytes(recvChunkBytes > 1 ? recvChunkBytes - 1 : 1),
      _chunk(recvChunkBytes > 1 ? recvChunkBytes : 2),
      _buffer(1024 * 1024) {}

void ConnectionFramer::ObserveChunk(const char* data, std::size_t length,
                                    LineHandlerFn onLine, void* context,
                                    TransportLogFn log) {
    if (!data || length == 0) return;
    std::size_t offset = 0;
    while (offset < length) {
        const char* begin = data + offset;
        const std::size_t remaining = length - offset;
        const void* newline = std::memchr(begin, '\n', remaining);
        const std::size_t segment = newline
            ? static_cast<std::size_t>(static_cast<const char*>(newline) - begin) + 1
            : remaining;

        // Feed one newline-bounded segment at a time so a tracker oversize
        // reply cannot overtake a normal command line that preceded it in the
        // same recv chunk.
        if (_tracker.Observe(begin, segment) && log) {
            log("Rejected account/server command line over "
                + std::to_string(AccountCommandRouter::kCommandLineLimit)
                + " bytes.");
        }
        _lines.clear();
        const std::size_t discarded =
            _buffer.Append(begin, segment, &_lines);
        if (discarded != 0 && log)
            log("Ignored oversized loader config message.");
        if (onLine) {
            for (std::size_t i = 0; i < _lines.size(); ++i)
                onLine(_lines[i], context);
        }
        offset += segment;
    }
}

ReceiveStatus ConnectionFramer::Receive(SOCKET sock, LineHandlerFn onLine,
                                        void* context, TransportLogFn log) {
    int r = recv(sock, _chunk.data(), (int)_recvBytes, 0);
    if (r > 0) {
        ObserveChunk(_chunk.data(), static_cast<size_t>(r), onLine, context, log);
        return kReceiveData;
    }
    if (r == 0) return kReceiveClosed;
    int err = WSAGetLastError();
    if (err == WSAEWOULDBLOCK) return kReceiveWouldBlock;
    return kReceiveError;
}

void DrainCommandReplies(SendLineFn sendLine, SOCKET sock) {
    if (!sendLine) return;
    std::string commandReply;
    while (AccountCommandRouter::PeekReply(&commandReply)) {
        int sent = sendLine(sock, commandReply);
        if (sent == 0) break;   // backpressure: keep it queued
        if (sent < 0) {         // stream is unusable: drop the backlog
            AccountCommandRouter::ClearReplies();
            break;
        }
        AccountCommandRouter::PopReply();
    }
}

} // namespace transport
} // namespace lc
