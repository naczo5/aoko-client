#pragma once
// bridge_transport.h
// Socket helpers shared by bridge.cpp (1.8.9) and bridge_261.cpp (1.21 / 26.x).
//
// Each bridge owns exactly one listener on 127.0.0.1:25590 and speaks newline
// delimited JSON over it in both directions. These are the two ends of that
// socket that are identical across versions: the atomic claim of the owned
// socket and the write that keeps a line whole under backpressure. Nothing
// bridge-specific lives here - the slots belong to the caller.

#include <winsock2.h>
#include <windows.h>
#include <string>

namespace lc {

// Read the slot without clearing it.
inline SOCKET AtomicSocketLoad(const volatile SOCKET* slot) {
    return (SOCKET)(ULONG_PTR)InterlockedCompareExchangePointer(
        reinterpret_cast<PVOID volatile*>(const_cast<volatile SOCKET*>(slot)), nullptr, nullptr);
}

// Claim the socket: a value can leave the slot exactly once, so one thread owns
// the close. INVALID_SOCKET means another owner already took it.
inline SOCKET AtomicSocketTake(volatile SOCKET* slot) {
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

// Preserve newline-delimited JSON framing even when the nonblocking socket is
// temporarily backpressured.  A timeout drops this complete line; it never
// publishes a truncated JSON document that would poison the receive buffer.
inline int SendJsonLine(SOCKET sock, const std::string& line) {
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
        if (select(0, nullptr, &writable, nullptr, &wait) <= 0) {
            if (offset == 0) return 0;
            return -1;
        }
    }
    return 1;
}

} // namespace lc
