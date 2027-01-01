#pragma once
// Linux compatibility shim for <winsock2.h>.
#include <windows.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#ifndef AOKO_LINUX_WINSOCK2_H
#define AOKO_LINUX_WINSOCK2_H

// Match the pointer-sized Win64 SOCKET type so atomic pointer helpers used by
// the bridges operate on the full slot width on Linux (LP64) as well.
typedef intptr_t SOCKET;
typedef struct sockaddr SOCKADDR;
typedef struct sockaddr* LPSOCKADDR;
typedef const struct sockaddr* LPCSTR_SOCKADDR;
typedef struct sockaddr_in SOCKADDR_IN;
typedef struct sockaddr_in* LPSOCKADDR_IN;

#define INVALID_SOCKET ((SOCKET)(~0))
#define SOCKET_ERROR (-1)
#define SD_RECEIVE SHUT_RD
#define SD_SEND SHUT_WR
#define SD_BOTH SHUT_RDWR

typedef struct WSADATA {
    WORD wVersion;
    WORD wHighVersion;
    char szDescription[257];
    char szSystemStatus[129];
    unsigned short iMaxSockets;
    unsigned short iMaxUdpDg;
    char* lpVendorInfo;
} WSADATA, *LPWSADATA;

#define MAKEWORD(a, b) ((WORD)(((BYTE)(((DWORD_PTR)(a)) & 0xff)) | ((WORD)((BYTE)(((DWORD_PTR)(b)) & 0xff))) << 8))
#define MAKELONG(a, b) ((LONG)(((WORD)(((DWORD_PTR)(a)) & 0xffff)) | ((DWORD)((WORD)(((DWORD_PTR)(b)) & 0xffff))) << 16))

#define FIONBIO 0x5421
#define FIONREAD 0x541B

#define WSAEWOULDBLOCK EWOULDBLOCK
#define WSAEINPROGRESS EINPROGRESS
#define WSAEINTR EINTR
#define WSAECONNRESET ECONNRESET
#define WSAENOTCONN ENOTCONN
#define WSAETIMEDOUT ETIMEDOUT
#define WSAECONNABORTED ECONNABORTED
#define WSAEADDRINUSE EADDRINUSE
#define WSAEACCES EACCES
#define WSAEINVAL EINVAL
#define WSAEFAULT EFAULT
#define WSAENOBUFS ENOBUFS
#define WSAEMSGSIZE EMSGSIZE
#define WSAEAGAIN EAGAIN

#ifdef __cplusplus
extern "C" {
#endif

int WSAStartup(WORD wVersionRequested, LPWSADATA lpWSAData);
int WSACleanup(void);
int WSAGetLastError(void);
void WSASetLastError(int iError);
int closesocket(SOCKET s);
int ioctlsocket(SOCKET s, long cmd, u_long* argp);
int WSAPoll(void* fdArray, unsigned long fds, int timeout);

#ifdef __cplusplus
}
#endif

// Windows sends take an int length and return int. Use MSG_NOSIGNAL so a
// disconnected loader never kills the JVM with SIGPIPE.
static inline int aoko_posix_send(SOCKET s, const char* buf, int len, int flags) {
    return (int)send(s, buf, (size_t)len, flags | MSG_NOSIGNAL);
}
#define send aoko_posix_send

#endif // AOKO_LINUX_WINSOCK2_H
