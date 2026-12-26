#include "server.h"
#include "backend.h"
#include "crypto.h"
#include "gate.h"
#include "input.h"
#include "log.h"
#include "screen.h"
#include <coreinit/cache.h>
#include <coreinit/dynload.h>
#include <coreinit/systeminfo.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <monocypher.h>
#include <nn/ac.h>
#include <notifications/notifications.h>

#define KEY_PATH "fs:/vol/external01/wiiu/CafeDeckPilot/key.txt"

namespace {
    constexpr uint32_t STACK_SIZE = 256 * 1024;
    OSThread *sThread             = nullptr;
    void *sStack                  = nullptr;
    volatile bool sStop           = false;
    bool sAnnounced               = false;
    bool sKeyWarning              = false;

    // The secret numbers of the encryption come from here. Only one thread uses it at a time
    Random sRandom;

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

    struct ConsoleHost : Host {
        uint64_t now() override { return OSTicksToMilliseconds(OSGetSystemTime()); }
        bool stopping() override { return sStop; }
        bool allowed(uint32_t ip) override { return isPrivate(ip); }
        void random(void *out, size_t size) override {
            OSTime t[2] = {OSGetSystemTime(), OSGetTime()};
            sRandom.mix(t, sizeof(t));
            sRandom.take(out, size);
        }
        void mixRandom(const void *data, size_t size) override { sRandom.mix(data, size); }

        void serve(Io &io, Noise &noise, const char *peer) override {
            gGuard.seen(now());
            welcome(peer);
            WiiUBackend backend(sStop, peer);
            runSession(io, noise, backend);
            backend.finish();
            gGuard.lastSeen = now(); // a long file does not count as time without a PC
        }

        // Once for each address since the console was turned on, so nobody connects without being noticed
        static void welcome(const char *peer) {
            static std::string known = " ";
            std::string who          = std::string(peer) + " ";
            if (known.find(" " + who) != std::string::npos) return;
            if (!screenSay(std::string(msg(Msg::Connected)) + " (" + peer + ")")) return;
            if (known.size() > 500) known = " ";
            known += who;
        }

        // Anybody on the network can cause these: they must not fill the log nor wear out the SD card
        void rejected(const char *peer, const char *why) override {
            static uint64_t next   = 0;
            static unsigned hidden = 0;
            if (now() < next) {
                hidden++;
                return;
            }
            char more[48] = "";
            if (hidden) snprintf(more, sizeof(more), " (and %u more since the previous line)", hidden);
            LOG("rejected %s: %s%s", peer, why, more);
            hidden = 0;
            next   = now() + 30000;
        }
    };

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
        if (bind(fd, (sockaddr *) &addr, sizeof(addr)) < 0 || listen(fd, 8) < 0) {
            logServerError("bind/listen");
            socketClose(fd);
            return -1;
        }
        socketNoWait(fd);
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

        ConsoleHost host;
        Gate gate(host, key);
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
            if (!gate.step(server, 200)) {
                logServerError("accept");
                gate.clear();
                socketClose(server);
                server = -1;
                OSSleepTicks(OSMillisecondsToTicks(100));
            }
            if (inputConfirmed() && gGuard.paused) {
                gGuard.paused = false;
                LOG("control allowed on the console");
                screenSay(msg(Msg::ControlAllowed));
            }
        }
        gate.clear();
        if (server >= 0) socketClose(server);
        ACFinalize();
        return 0;
    }
} // namespace

bool serverStopping() { return sStop; }

void serverSeed() {
    const void *stack = __builtin_frame_address(0);
    OSTime clocks[2]  = {OSGetTime(), OSGetSystemTime()};
    sRandom.mix(clocks, sizeof(clocks));
    sRandom.mix(&stack, sizeof(stack));

    // The random number generator of the system. Games have no permission to use it, but the Wii U Menu does, and it is
    // the first thing that the console opens. Once is enough: from then on, each number comes from the previous ones.
    // Without it, everything works the same; the only loss is that somebody who records the connection and steals the key
    // later could try to work out the numbers of that day from the clock.
    static bool done = false;
    OSDynLoad_Module nss;
    if (done || OSDynLoad_Acquire("nlibnss.rpl", &nss) != OS_DYNLOAD_OK) return;
    int32_t (*init)()                  = nullptr;
    int32_t (*finish)()                = nullptr;
    int32_t (*ready)()                 = nullptr;
    int32_t (*random)(void *, int32_t) = nullptr;
    auto find = [&](const char *name, auto &f) { return OSDynLoad_FindExport(nss, OS_DYNLOAD_EXPORT_FUNC, name, (void **) &f) == OS_DYNLOAD_OK && f; };
    int32_t r = -1;
    if (find("NSSInit", init) && find("NSSFinish", finish) && find("NSSLibReady", ready) && find("NSSGetRandom", random)) {
        alignas(0x40) uint8_t bytes[0x40] = {};
        bool closed                       = ready() < 0; // the application may be using it already
        r                                 = closed ? init() : 0;
        if (r == 0) {
            r = random(bytes, sizeof(bytes));
            if (r == 0) sRandom.mix(bytes, sizeof(bytes));
            if (closed) finish();
        }
        crypto_wipe(bytes, sizeof(bytes));
    }
    OSDynLoad_Release(nss);
    done = r == 0;
    if (done) LOG("random numbers of the system: ok");
    else LOG("this application can't ask the system for random numbers (%08x)", (unsigned) r);
}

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
