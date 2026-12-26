// The few differences between the sockets of the Wii U and those of Windows, where the simulator runs
#pragma once
#include <cstdint>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket                 = SOCKET;
constexpr Socket NO_SOCKET   = INVALID_SOCKET;
constexpr int SOCKET_NO_WAIT = 0;
inline bool socketWouldWait() { return WSAGetLastError() == WSAEWOULDBLOCK; }
inline void socketNoWait(Socket s) {
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}
inline void socketClose(Socket s) {
    shutdown(s, SD_BOTH);
    closesocket(s);
}
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket                 = int;
constexpr Socket NO_SOCKET   = -1;
constexpr int SOCKET_NO_WAIT = MSG_DONTWAIT;
inline bool socketWouldWait() { return errno == EWOULDBLOCK || errno == EAGAIN; }
inline void socketNoWait(Socket s) { fcntl(s, F_SETFL, O_NONBLOCK); }
inline void socketClose(Socket s) {
    shutdown(s, SHUT_RDWR);
    close(s);
}
#endif
