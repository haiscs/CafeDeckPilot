#include "server.h"
#include "backend.h"
#include "crypto.h"
#include "i18n.h"
#include "log.h"
#include "session.h"
#include <arpa/inet.h>
#include <cerrno>
#include <coreinit/cache.h>
#include <coreinit/systeminfo.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <nn/ac.h>
#include <notifications/notifications.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define KEY_PATH "fs:/vol/external01/wiiu/CafeDeckPilot/key.txt"

namespace {
    constexpr uint32_t STACK_SIZE = 256 * 1024;
    OSThread *sThread             = nullptr;
    void *sStack                  = nullptr;
    volatile bool sStop           = false;
    bool sAnnounced               = false;
    bool sKeyWarning              = false;

    // Waits in short steps so it can stop when the application closes
    bool waitFd(int fd, bool write, int secs) {
        for (int i = 0; i < secs * 5 && !sStop; i++) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(fd, &set);
            timeval tv = {0, 200000};
            int r      = select(fd + 1, write ? nullptr : &set, write ? &set : nullptr, nullptr, &tv);
            if (r > 0) return true;
            if (r < 0) return false;
        }
        return false;
    }

    struct SocketIo : Io {
        int fd;
        char buf[4096];
        size_t pos = 0, len = 0;
        explicit SocketIo(int f) : fd(f) {}

        bool readExact(void *dst, size_t want, int secs) override {
            auto *p = (char *) dst;
            while (want) {
                if (pos == len) {
                    if (!waitFd(fd, false, secs)) return false;
                    ssize_t n = recv(fd, buf, sizeof(buf), 0);
                    if (n <= 0) return false;
                    pos = 0;
                    len = n;
                }
                size_t n = len - pos < want ? len - pos : want;
                memcpy(p, buf + pos, n);
                pos += n; p += n; want -= n;
            }
            return true;
        }

        bool writeAll(const void *src, size_t n) override {
            auto *p = (const char *) src;
            while (n) {
                if (!waitFd(fd, true, 10)) return false;
                ssize_t w = send(fd, p, n < 32768 ? n : 32768, 0);
                if (w <= 0) return false;
                p += w;
                n -= w;
            }
            return true;
        }
    };

    bool isPrivate(uint32_t ip) {
        return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8;
    }

    std::string loadKey() {
        char buf[80] = {};
        FILE *f      = fopen(KEY_PATH, "rb");
        if (!f) return "";
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        std::string key(buf, n);
        while (!key.empty() && (key.back() == '\n' || key.back() == '\r' || key.back() == ' ')) key.pop_back();
        if (key.size() != 64 || key.find_first_not_of("0123456789abcdef") != std::string::npos) return "";
        return key;
    }

    std::string makeNonce(const std::string &key) {
        static uint32_t counter = 0;
        struct {
            OSTime time, sys;
            uint32_t tick, counter;
        } seed = {OSGetTime(), OSGetSystemTime(), (uint32_t) OSGetSystemTick(), ++counter};
        HmacSha256 h(key);
        h.update("nonce");
        h.update(&seed, sizeof(seed));
        return h.finishHex().substr(0, 32);
    }

    void announce() {
        if (sAnnounced) return;
        uint32_t ip = 0;
        if (!NNResult_IsSuccess(ACGetAssignedAddress(&ip)) || !ip) return;
        char text[96];
        snprintf(text, sizeof(text), "CafeDeckPilot: %u.%u.%u.%u:%d", (unsigned) (ip >> 24), (unsigned) (ip >> 16 & 255), (unsigned) (ip >> 8 & 255), (unsigned) (ip & 255), CDP_PORT);
        LOG("network ready, %s", text);
        if (NotificationModule_AddInfoNotification(text) == NOTIFICATION_MODULE_RESULT_SUCCESS) sAnnounced = true;
    }

    // Retried several times per second: logged only when the error changes
    int sLastError = 0;
    void logServerError(const char *what) {
        // The system turns the network off when an application closes: that is not an error
        if (sStop || errno == sLastError) return;
        sLastError = errno;
        LOG("network ERROR in %s: errno %d (%s)", what, sLastError, strerror(sLastError));
    }

    int openServer() {
        int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (fd < 0) {
            logServerError("socket");
            return -1;
        }
        int on = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
        sockaddr_in addr     = {};
        addr.sin_family      = AF_INET;
        addr.sin_port        = htons(CDP_PORT);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(fd, (sockaddr *) &addr, sizeof(addr)) < 0 || listen(fd, 1) < 0) {
            logServerError("bind/listen");
            close(fd);
            return -1;
        }
        return fd;
    }

    int threadMain(int, void *) {
        std::string key = loadKey();
        if (key.empty()) {
            LOG("ERROR: there is no valid key in key.txt; server off");
            if (!sKeyWarning) {
                NotificationModule_AddErrorNotification((std::string("CafeDeckPilot: ") + msg(Msg::KeyMissing)).c_str());
                sKeyWarning = true;
            }
            return 0;
        }
        ACInitialize();
        ACConnectAsync();

        int server = -1;
        while (!sStop) {
            if (server < 0) {
                server = openServer();
                if (server < 0) {
                    OSSleepTicks(OSMillisecondsToTicks(200));
                    continue;
                }
                sLastError = 0;
                LOG("listening on port %d", CDP_PORT);
            }
            announce();
            fd_set set;
            FD_ZERO(&set);
            FD_SET(server, &set);
            timeval tv = {0, 200000};
            int r      = select(server + 1, &set, nullptr, nullptr, &tv);
            if (r == 0) continue;
            sockaddr_in peer = {};
            socklen_t len    = sizeof(peer);
            int client       = r < 0 ? -1 : accept(server, (sockaddr *) &peer, &len);
            if (client < 0) {
                logServerError("accept");
                close(server);
                server = -1;
                OSSleepTicks(OSMillisecondsToTicks(100));
                continue;
            }
            uint32_t ip = ntohl(peer.sin_addr.s_addr);
            char from[20];
            snprintf(from, sizeof(from), "%u.%u.%u.%u", (unsigned) (ip >> 24), (unsigned) (ip >> 16 & 255), (unsigned) (ip >> 8 & 255), (unsigned) (ip & 255));
            if (isPrivate(ip)) {
                int on = 1;
                setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
                SocketIo io(client);
                WiiUBackend backend(sStop, from);
                runSession(io, key, makeNonce(key), backend);
                backend.finish();
            } else {
                LOG("rejected %s: not a local network", from);
            }
            shutdown(client, SHUT_RDWR);
            close(client);
        }
        if (server >= 0) close(server);
        ACFinalize();
        return 0;
    }
} // namespace

bool serverStopping() { return sStop; }

void serverStart() {
    if (sThread) return;
    sStop   = false;
    sThread = (OSThread *) memalign(16, sizeof(OSThread));
    sStack  = memalign(32, STACK_SIZE);
    if (sThread && sStack && OSCreateThread(sThread, reinterpret_cast<OSThreadEntryPointFn>(threadMain), 0, nullptr, (uint8_t *) sStack + STACK_SIZE, STACK_SIZE, 16, OS_THREAD_ATTRIB_AFFINITY_CPU2)) {
        OSSetThreadName(sThread, "CafeDeckPilot");
        LOG("server started");
        OSResumeThread(sThread);
        return;
    }
    LOG("ERROR: could not create the server thread");
    free(sThread);
    free(sStack);
    sThread = nullptr;
    sStack  = nullptr;
}

void serverRequestStop() {
    sStop = true;
    OSMemoryBarrier();
}

void serverStop() {
    if (!sThread) return;
    sStop = true;
    OSMemoryBarrier();
    OSJoinThread(sThread, nullptr);
    LOG("server stopped");
    free(sThread);
    free(sStack);
    sThread = nullptr;
    sStack  = nullptr;
}
