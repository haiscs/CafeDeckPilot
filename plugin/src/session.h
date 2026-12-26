// WUB2 protocol. This file does not depend on the Wii U: the PC simulator compiles the same code.
//
//   server -> WUB2 <nonce>\n
//   client -> first Noise message          (gate.cpp; only somebody with the key can make it)
//   server -> second Noise message
//   client -> command [args], and the file after it in "update"
//   server -> reply
//
// Everything after the first line is encrypted. The shared key never travels over the network.
// Error texts are always in English; the PC app translates them (app/lang).
#pragma once
#include "noise.h"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

constexpr size_t MAX_LINE   = 1024;
constexpr size_t MAX_UPLOAD = 8 * 1024 * 1024;

// Each limit is for a whole message: sending it drop by drop does not buy more time, and a command that somebody holds
// back on its way is not accepted later
constexpr uint64_t FIRST_COMMAND_MS = 5000, NEXT_COMMAND_MS = 10000, UPLOAD_MS = 60000, REPLY_MS = 15000;

struct Io {
    virtual ~Io()          = default;
    virtual uint64_t now() = 0; // milliseconds
    // Both give up when the clock reaches "until"
    virtual bool readExact(void *dst, size_t len, uint64_t until)        = 0;
    virtual bool writeAll(const void *src, size_t len, uint64_t until)   = 0;
};

// Encrypted messages. Each one travels in parts of up to 16 KB:
//   length (2 bytes) | encrypted: kind, last (1 or 0), size (2 bytes), data, zeros up to a multiple of 256 | tag (16 bytes)
class Channel {
public:
    // The PC sends commands and files; the console, replies and errors
    enum Kind : uint8_t { COMMAND = 'C', FILE_DATA = 'F', REPLY = 'R', FAILURE = 'E' };
    enum Result { OK, CLOSED, CUT, ALTERED, INVALID };

    Channel(Io &io, Noise &noise) : mIo(io), mNoise(noise) {}
    bool send(Kind kind, const void *data, size_t size, uint64_t until);
    Result receive(Kind kind, void *dst, size_t max, size_t &size, uint64_t until);

private:
    static constexpr size_t PART = 16384, HEAD = 4, BLOCK = 256;
    Io &mIo;
    Noise &mNoise;
    uint8_t mPart[2 + PART + NOISE_TAG];
};

struct Response {
    bool ok = true;
    std::string text;
    uint8_t *data = nullptr; // optional, allocated with malloc; replaces text
    size_t size   = 0;

    Response() = default;
    Response(bool o, std::string t) : ok(o), text(std::move(t)) {}
    Response(Response &&r) noexcept : ok(r.ok), text(std::move(r.text)), data(r.data), size(r.size) { r.data = nullptr; }
    Response(const Response &)            = delete;
    Response &operator=(const Response &) = delete;
    ~Response() { free(data); }
};

inline Response okText(std::string t = "{}") { return Response(true, std::move(t)); }
inline Response fail(std::string t) { return Response(false, std::move(t)); }

struct Backend {
    virtual ~Backend()                                                                              = default;
    virtual Response handle(const std::vector<std::string> &args, const uint8_t *body, size_t size) = 0;
    // Why the PC may only watch right now, or null. Asked for every command that is not just looking
    virtual const char *viewOnly(const std::string &) { return nullptr; }
    // Called once the reply has been sent (restart, launch titles...)
    virtual void afterReply() {}
    // Why the connection was closed; the client is not told
    virtual void onReject(const char *) {}
};

// Commands of a PC that has already proved to have the key
void runSession(Io &io, Noise &noise, Backend &backend);
bool parseInt(const std::string &s, long min, long max, long &out);
std::string jsonEscape(const char *s);
