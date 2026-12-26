#include "gate.h"
#include "crypto.h"
#include <cstdio>
#include <cstring>
#include <monocypher.h>

namespace {
    struct Address {
        char text[16];
        explicit Address(uint32_t ip) { snprintf(text, sizeof(text), "%u.%u.%u.%u", (unsigned) (ip >> 24), (unsigned) (ip >> 16 & 255), (unsigned) (ip >> 8 & 255), (unsigned) (ip & 255)); }
    };

    struct SocketIo : Io {
        Socket fd;
        Host &host;
        SocketIo(Socket f, Host &h) : fd(f), host(h) {}
        uint64_t now() override { return host.now(); }

        // Waits in short steps so it can stop when the application closes
        bool ready(bool write, uint64_t until) {
            for (;;) {
                uint64_t t = now();
                if (t >= until || host.stopping()) return false;
                fd_set set;
                FD_ZERO(&set);
                FD_SET(fd, &set);
                timeval tv = {0, (long) (until - t < 200 ? until - t : 200) * 1000};
                int r      = select((int) fd + 1, write ? nullptr : &set, write ? &set : nullptr, nullptr, &tv);
                if (r) return r > 0;
            }
        }

        bool readExact(void *dst, size_t len, uint64_t until) override {
            auto *p = (char *) dst;
            while (len) {
                if (!ready(false, until)) return false;
                int n = (int) recv(fd, p, (int) len, SOCKET_NO_WAIT);
                if (n < 0 && socketWouldWait()) continue;
                if (n <= 0) return false;
                p += n;
                len -= n;
            }
            return true;
        }

        bool writeAll(const void *src, size_t len, uint64_t until) override {
            auto *p = (const char *) src;
            while (len) {
                if (!ready(true, until)) return false;
                int n = (int) send(fd, p, (int) len, SOCKET_NO_WAIT);
                if (n < 0 && socketWouldWait()) continue;
                if (n <= 0) return false;
                p += n;
                len -= n;
            }
            return true;
        }
    };
} // namespace

Gate::Gate(Host &host, const std::string &key) : mHost(host) {
    // Its own key, not the one of the file: older versions sign with that one
    HmacSha256 h(key);
    h.update("CafeDeckPilot WUB2");
    h.finish(mShared);
}

void Gate::clear() {
    for (auto &g : mGuests) leave(g);
}

void Gate::leave(Guest &g, const char *why) {
    if (g.fd == NO_SOCKET) return;
    if (why) mHost.rejected(Address(g.ip).text, why);
    socketClose(g.fd);
    g.fd = NO_SOCKET;
}

bool Gate::step(Socket listening, int ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(listening, &set);
    Socket top = listening;
    for (auto &g : mGuests) {
        if (g.fd == NO_SOCKET) continue;
        FD_SET(g.fd, &set);
        if (g.fd > top) top = g.fd;
    }
    timeval tv = {0, ms * 1000};
    int r      = select((int) top + 1, &set, nullptr, nullptr, &tv);
    if (r < 0) return false;
    for (auto &g : mGuests) {
        if (r > 0 && g.fd != NO_SOCKET && FD_ISSET(g.fd, &set)) hear(g);
        if (g.fd != NO_SOCKET && mHost.now() >= g.until) leave(g, "it did not show the key in time");
        if (mHost.stopping()) return true;
    }
    return r == 0 || !FD_ISSET(listening, &set) || admit(listening);
}

// A free place. If there is none, the oldest connection of the address that has more of them leaves
Gate::Guest &Gate::place(uint32_t ip) {
    auto count = [&](uint32_t who) {
        int n = 0;
        for (auto &g : mGuests) n += g.fd != NO_SOCKET && g.ip == who;
        return n;
    };
    bool full = count(ip) >= PER_ADDRESS;
    if (!full) {
        for (auto &g : mGuests) {
            if (g.fd == NO_SOCKET) return g;
        }
    }
    Guest *out = nullptr;
    for (auto &g : mGuests) {
        if (g.fd == NO_SOCKET || (full && g.ip != ip)) continue;
        int a = count(g.ip), b = out ? count(out->ip) : 0;
        if (!out || a > b || (a == b && g.until < out->until)) out = &g;
    }
    leave(*out, "too many connections at once");
    return *out;
}

bool Gate::admit(Socket listening) {
    sockaddr_in peer = {};
    socklen_t size   = sizeof(peer);
    Socket fd        = accept(listening, (sockaddr *) &peer, &size);
    if (fd == NO_SOCKET) return socketWouldWait(); // whoever was at the door has already left
    socketNoWait(fd);
    int on = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char *) &on, sizeof(on));
    uint32_t ip = ntohl(peer.sin_addr.s_addr);
    if (!mHost.allowed(ip)) {
        mHost.rejected(Address(ip).text, "not a local network");
        socketClose(fd);
        return true;
    }
    uint8_t nonce[16];
    mHost.random(nonce, sizeof(nonce));
    Guest &g   = place(ip);
    g.fd       = fd;
    g.ip       = ip;
    g.until    = mHost.now() + GUEST_MS;
    g.greeting = "WUB2 " + toHex(nonce, sizeof(nonce)) + "\n";
    g.got      = 0;
    int length = (int) g.greeting.size();
    if (send(fd, g.greeting.data(), length, SOCKET_NO_WAIT) != length) leave(g);
    return true;
}

void Gate::hear(Guest &g) {
    int n = (int) recv(g.fd, (char *) g.hello + g.got, (int) (HELLO - g.got), SOCKET_NO_WAIT);
    if (n < 0 && socketWouldWait()) return;
    if (n <= 0) return leave(g); // it only wanted to know who is here: that is how a PC looks for the console
    g.got += n;
    if (g.got < HELLO) return;

    // The greeting is different every time and is part of the calculation: a message recorded before does not work
    Noise noise(mShared, g.greeting);
    uint8_t content[32], secret[32], answer[2 + NOISE_HELLO] = {0, NOISE_HELLO};
    if (g.hello[0] != 0 || g.hello[1] != HELLO - 2 || !noise.readHello(g.hello + 2, HELLO - 2, content)) return leave(g, "different key, or another program");
    mHost.mixRandom(content, sizeof(content));
    crypto_wipe(content, sizeof(content));
    mHost.random(secret, sizeof(secret));
    bool ok = noise.writeHello(secret, answer + 2);
    crypto_wipe(secret, sizeof(secret));
    if (!ok) return leave(g, "invalid public key");

    uint64_t start = mHost.now();
    Address peer(g.ip);
    SocketIo io(g.fd, mHost);
    if (io.writeAll(answer, sizeof(answer), start + GUEST_MS)) mHost.serve(io, noise, peer.text);
    leave(g);
    // Nobody was listening to the others meanwhile: that time does not count for them
    uint64_t spent = mHost.now() - start;
    for (auto &o : mGuests) o.until += spent;
}
