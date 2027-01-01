#pragma once
// transport/socket_server.h
// Loopback listener/client ownership and the capability-line sender shared by
// both bridges. The port carries session credentials: loopback only.

#include "bridge_transport.h"

#include <cstddef>

namespace lc {
namespace transport {

// Tracks the pending capability line across backpressured nonblocking sends.
// One instance belongs to one accepted connection; it is never shared state.
class CapabilitySender {
public:
    CapabilitySender();

    // Returns 1 when the complete line is queued, 0 when the caller should
    // retry after backpressure, and -1 for a terminal socket failure.
    int TrySend(SOCKET sock, const char* capabilitiesJson, bool newConnection,
                TransportLogFn log);

    void Reset();

private:
    SOCKET _pendingSocket;
    std::size_t _pendingOffset;
};

// Owns the 127.0.0.1:BRIDGE_PORT listener and stores the active client socket
// in the caller's slot so exactly one thread can claim and close it.
class LoopbackServer {
public:
    LoopbackServer(volatile SOCKET* serverSlot, volatile SOCKET* clientSlot);

    // socket/SO_REUSEADDR/bind(INADDR_LOOPBACK, BRIDGE_PORT)/listen(backlog 1).
    // Logs the same bind/listen failure lines as the bridges always did.
    bool Open(TransportLogFn log);
    bool IsListening() const;

    // accept() and publish the result into the client slot.
    SOCKET AcceptClient() const;

    // Atomically claim the slot and close the owned socket, if any.
    static void CloseOwned(volatile SOCKET* slot);

private:
    volatile SOCKET* _serverSlot;
    volatile SOCKET* _clientSlot;
    SOCKET _serverSocket;
    bool _listening;
};

} // namespace transport
} // namespace lc
