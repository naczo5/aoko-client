// transport/socket_server.cpp
// Shared socket primitives, loopback listener and capability sender.

#include "transport/socket_server.h"

#include <cstring>

namespace lc {

SOCKET AtomicSocketLoad(const volatile SOCKET* slot) {
    return (SOCKET)(ULONG_PTR)InterlockedCompareExchangePointer(
        reinterpret_cast<PVOID volatile*>(const_cast<volatile SOCKET*>(slot)), nullptr, nullptr);
}

void AtomicSocketStore(volatile SOCKET* slot, SOCKET value) {
    InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(slot),
                               (PVOID)(ULONG_PTR)value);
}

SOCKET AtomicSocketTake(volatile SOCKET* slot) {
    for (;;) {
        SOCKET current = AtomicSocketLoad(slot);
        if (current == INVALID_SOCKET) return INVALID_SOCKET;
        if ((SOCKET)(ULONG_PTR)InterlockedCompareExchangePointer(
                reinterpret_cast<PVOID volatile*>(slot),
                (PVOID)(ULONG_PTR)INVALID_SOCKET,
                (PVOID)(ULONG_PTR)current) == current)
            return current;
    }
}

int SendJsonLine(SOCKET sock, const std::string& line) {
    size_t offset = 0;
    while (offset < line.size()) {
        int sent = send(sock, line.data() + offset, (int)(line.size() - offset), 0);
        if (sent > 0) { offset += (size_t)sent; continue; }
        if (sent == 0) return -1;
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK) return -1;
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(sock, &writable);
        timeval wait = { 0, 500000 };
        if (select(static_cast<int>(sock + 1), nullptr, &writable, nullptr, &wait) <= 0) {
            if (offset == 0) return 0;
            return -1;
        }
    }
    return 1;
}

namespace transport {

CapabilitySender::CapabilitySender()
    : _pendingSocket(INVALID_SOCKET), _pendingOffset(0) {}

void CapabilitySender::Reset() {
    _pendingSocket = INVALID_SOCKET;
    _pendingOffset = 0;
}

int CapabilitySender::TrySend(SOCKET sock, const char* capabilitiesJson,
                              bool newConnection, TransportLogFn log) {
    if (sock == INVALID_SOCKET) return -1;
    if (!capabilitiesJson) return -1;

    const size_t payloadLength = std::strlen(capabilitiesJson);
    if (newConnection || _pendingSocket != sock) {
        _pendingSocket = sock;
        _pendingOffset = 0;
    }
    while (_pendingOffset < payloadLength) {
        int sent = send(sock, capabilitiesJson + _pendingOffset,
                        (int)(payloadLength - _pendingOffset), 0);
        if (sent > 0) {
            _pendingOffset += (size_t)sent;
            continue;
        }
        int err = WSAGetLastError();
        if (sent == SOCKET_ERROR && err == WSAEWOULDBLOCK) return 0;
        if (log) log("Capabilities send failed, err=" + std::to_string(err));
        Reset();
        return -1;
    }
    Reset();
    return 1;
}

LoopbackServer::LoopbackServer(volatile SOCKET* serverSlot,
                               volatile SOCKET* clientSlot)
    : _serverSlot(serverSlot), _clientSlot(clientSlot),
      _serverSocket(INVALID_SOCKET), _listening(false) {}

bool LoopbackServer::Open(TransportLogFn log) {
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
    _serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    AtomicSocketStore(_serverSlot, _serverSocket);
    int opt = 1;
    setsockopt(_serverSocket, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    // Loopback only: this port carries the live session, including the access token
    // setSession() writes into the game, so it must not be reachable from the LAN.
    // The loader always connects to 127.0.0.1:25590.
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(BRIDGE_PORT);
    // The port is a single resource: a second client that injects while the first
    // one still holds 25590 gets WSAEADDRINUSE here and never becomes reachable.
    // Report that once, by name, instead of leaving a silent bridge whose HUD never
    // appears - the log is the only evidence a user can send us.
    const int bindResult = bind(_serverSocket, (sockaddr*)&addr, sizeof(addr));
    const int listenResult =
        (bindResult == SOCKET_ERROR) ? SOCKET_ERROR : listen(_serverSocket, 1);
    if (bindResult == SOCKET_ERROR) {
        if (log) log("ERROR: bind 127.0.0.1:25590 failed, err=" + std::to_string(WSAGetLastError())
            + ". Another process already owns the bridge port; this client cannot be reached.");
    } else if (listenResult == SOCKET_ERROR) {
        if (log) log("ERROR: listen 127.0.0.1:25590 failed, err=" + std::to_string(WSAGetLastError()));
    }
    _listening = listenResult != SOCKET_ERROR;
    return _listening;
}

bool LoopbackServer::IsListening() const {
    return _listening;
}

SOCKET LoopbackServer::AcceptClient() const {
    SOCKET client = accept(_serverSocket, nullptr, nullptr);
    AtomicSocketStore(_clientSlot, client);
    return client;
}

void LoopbackServer::CloseOwned(volatile SOCKET* slot) {
    SOCKET owned = AtomicSocketTake(slot);
    if (owned != INVALID_SOCKET) closesocket(owned);
}

} // namespace transport
} // namespace lc
