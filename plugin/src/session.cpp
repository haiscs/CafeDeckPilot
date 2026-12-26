#include "session.h"
#include "crypto.h"
#include <cerrno>
#include <cstdio>
#include <cstring>

bool parseInt(const std::string &s, long min, long max, long &out) {
    if (s.empty() || s.size() > 11) return false;
    char *end = nullptr;
    errno     = 0;
    long v    = strtol(s.c_str(), &end, 10);
    if (errno || *end || v < min || v > max) return false;
    out = v;
    return true;
}

std::string jsonEscape(const char *s) {
    std::string r;
    for (; *s; s++) {
        auto c = (unsigned char) *s;
        if (c == '"' || c == '\\') {
            r += '\\';
            r += (char) c;
        } else if (c < 0x20) {
            r += ' ';
        } else {
            r += (char) c;
        }
    }
    return r;
}

bool Channel::send(Kind kind, const void *data, size_t size, uint64_t until) {
    auto *from = (const uint8_t *) data;
    do {
        size_t n     = size < PART - HEAD ? size : PART - HEAD;
        size_t total = (HEAD + n + BLOCK - 1) / BLOCK * BLOCK; // the exact length would give away what it is
        uint8_t *p   = mPart + 2;
        p[0]         = kind;
        p[1]         = n == size;
        p[2]         = (uint8_t) (n >> 8);
        p[3]         = (uint8_t) n;
        if (n) memcpy(p + HEAD, from, n);
        memset(p + HEAD + n, 0, total - HEAD - n);
        mNoise.seal(p, total);
        total += NOISE_TAG;
        mPart[0] = (uint8_t) (total >> 8);
        mPart[1] = (uint8_t) total;
        if (!mIo.writeAll(mPart, 2 + total, until)) return false;
        from += n;
        size -= n;
    } while (size);
    return true;
}

Channel::Result Channel::receive(Kind kind, void *dst, size_t max, size_t &size, uint64_t until) {
    size = 0;
    for (bool first = true;; first = false) {
        uint8_t head[2];
        if (!mIo.readExact(head, 2, until)) return first ? CLOSED : CUT;
        size_t total = (size_t) head[0] << 8 | head[1];
        if (total < BLOCK + NOISE_TAG || total > PART + NOISE_TAG) return INVALID;
        if (!mIo.readExact(mPart, total, until)) return CUT;
        total -= NOISE_TAG;
        if (!mNoise.open(mPart, total)) return ALTERED;
        size_t n = (size_t) mPart[2] << 8 | mPart[3];
        if (mPart[0] != kind || n > total - HEAD || n > max - size) return INVALID;
        memcpy((uint8_t *) dst + size, mPart + HEAD, n);
        size += n;
        if (mPart[1]) return OK;
        if (!n) return INVALID; // it could go on forever
    }
}

static std::vector<std::string> split(const std::string &s) {
    std::vector<std::string> v;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(' ', i);
        if (j == std::string::npos) j = s.size();
        if (j > i) v.push_back(s.substr(i, j - i));
        i = j + 1;
    }
    return v;
}

// Everything else changes something on the console
static bool onlyLooks(const std::string &command) {
    for (auto *c : {"status", "titles", "log", "shot", "ls", "stat", "read"}) {
        if (command == c) return true;
    }
    return false;
}

static bool reply(Io &io, Channel &channel, const Response &r) {
    size_t n = r.data ? r.size : r.text.size();
    // At least 64 KB per second
    return channel.send(r.ok ? Channel::REPLY : Channel::FAILURE, r.data ? (const void *) r.data : r.text.data(), n, io.now() + REPLY_MS + n / 64);
}

void runSession(Io &io, Noise &noise, Backend &backend) {
    Channel channel(io, noise);
    char line[MAX_LINE];
    for (uint64_t limit = FIRST_COMMAND_MS;; limit = NEXT_COMMAND_MS) {
        uint64_t until = io.now() + limit;
        size_t n;
        auto got = channel.receive(Channel::COMMAND, line, sizeof(line), n, until);
        if (got != Channel::OK && io.now() >= until) return backend.onReject("the command did not arrive in time");
        if (got == Channel::CLOSED) return; // the PC has finished
        if (got == Channel::ALTERED) return backend.onReject("altered or repeated message");
        if (got != Channel::OK) return backend.onReject("malformed message");

        std::string cmd(line, n);
        for (unsigned char c : cmd) {
            if (c < 0x20 || c == 0x7F) return backend.onReject("malformed command");
        }
        auto args = split(cmd);
        if (args.empty()) return backend.onReject("empty command");

        uint8_t *body = nullptr;
        long size     = 0;
        if (args[0] == "update") {
            if (args.size() != 3 || !parseInt(args[1], 1, MAX_UPLOAD, size)) return backend.onReject("invalid file size");
            body = (uint8_t *) malloc(size);
            if (!body) {
                reply(io, channel, fail("out of memory"));
                return;
            }
            if (channel.receive(Channel::FILE_DATA, body, size, n, io.now() + UPLOAD_MS) != Channel::OK || n != (size_t) size) {
                free(body);
                return backend.onReject("the file arrived incomplete");
            }
            if (!secureEquals(sha256Hex(body, size), args[2])) {
                free(body);
                backend.onReject("the file arrived damaged");
                reply(io, channel, fail("the file arrived damaged"));
                return;
            }
        }
        bool sent;
        {
            const char *why = onlyLooks(args[0]) ? nullptr : backend.viewOnly(args[0]);
            Response r      = why ? fail(why) : backend.handle(args, body, (size_t) size);
            free(body);
            sent = reply(io, channel, r);
        }
        backend.afterReply();
        if (!sent) return backend.onReject("could not send the reply");
    }
}
