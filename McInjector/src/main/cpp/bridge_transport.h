#pragma once
// bridge_transport.h
// Socket primitives shared by bridge.cpp (1.8.9) and bridge_261.cpp (1.21 / 26.x).
//
// Each bridge owns exactly one listener on 127.0.0.1:25590 and speaks newline
// delimited JSON over it in both directions. The implementations live in
// transport/socket_server.cpp so both bridges link the same code.

#include <winsock2.h>
#include <windows.h>
#include <string>

namespace lc {

// The loader always connects to 127.0.0.1:BRIDGE_PORT. Never bind wider: this
// socket carries the live session, including the access token.
static const unsigned short BRIDGE_PORT = 25590;

// Logging callback passed to transport helpers that must not own a log path.
typedef void (*TransportLogFn)(const std::string&);

// Read the slot without clearing it.
SOCKET AtomicSocketLoad(const volatile SOCKET* slot);

// Store the owned socket in the shared slot.
void AtomicSocketStore(volatile SOCKET* slot, SOCKET value);

// Claim the socket: a value can leave the slot exactly once, so one thread owns
// the close. INVALID_SOCKET means another owner already took it.
SOCKET AtomicSocketTake(volatile SOCKET* slot);

// Preserve newline-delimited JSON framing even when the nonblocking socket is
// temporarily backpressured. A timeout drops this complete line; it never
// publishes a truncated JSON document that would poison the receive buffer.
int SendJsonLine(SOCKET sock, const std::string& line);

} // namespace lc
