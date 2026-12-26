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

static bool readLine(Io &io, std::string &line, int secs) {
    line.clear();
    char c;
    while (line.size() < MAX_LINE) {
        if (!io.readExact(&c, 1, secs)) return false;
        if (c == '\n') return true;
        line += c;
    }
    return false;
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

static bool reply(Io &io, const std::string &key, const std::string &context, const Response &r) {
    const void *p      = r.data ? (const void *) r.data : r.text.data();
    size_t n           = r.data ? r.size : r.text.size();
    std::string status = r.ok ? "OK" : "ERR";
    HmacSha256 mac(key);
    mac.update("S|" + context + "|" + status + "|");
    mac.update(p, n);
    std::string head = status + " " + std::to_string(n) + " " + mac.finishHex() + "\n";
    return io.writeAll(head.data(), head.size()) && (n == 0 || io.writeAll(p, n));
}

void runSession(Io &io, const std::string &key, const std::string &nonce, Backend &backend) {
    std::string hello = "WUB1 " + nonce + "\n";
    if (!io.writeAll(hello.data(), hello.size())) return;

    bool authenticated = false;
    long expected      = 1;
    std::string line;
    // A client that has not authenticated yet has only a few seconds to send its first command
    while (readLine(io, line, authenticated ? 30 : 5)) {
        size_t a = line.find(' ');
        size_t b = a == std::string::npos ? a : line.find(' ', a + 1);
        size_t c = b == std::string::npos ? b : line.find(' ', b + 1);
        if (c == std::string::npos) return backend.onReject("malformed command");
        std::string seq = line.substr(0, a), cnonce = line.substr(a + 1, b - a - 1), mac = line.substr(b + 1, c - b - 1), cmd = line.substr(c + 1);

        std::string context = nonce + "|" + cnonce + "|" + seq;
        HmacSha256 h(key);
        h.update("C|" + context + "|" + cmd);
        // No explanations for a wrong key: the connection is closed
        if (!secureEquals(h.finishHex(), mac)) return backend.onReject("wrong signature (different key or altered command)");
        if (seq != std::to_string(expected)) return backend.onReject("unexpected command number");
        expected++;
        if (!authenticated) {
            authenticated = true;
            backend.onAuthenticated();
        }

        auto args = split(cmd);
        if (args.empty()) return backend.onReject("empty command");

        uint8_t *body = nullptr;
        long size     = 0;
        if (args[0] == "update") {
            if (args.size() != 3 || !parseInt(args[1], 1, MAX_UPLOAD, size)) return backend.onReject("invalid file size");
            body = (uint8_t *) malloc(size);
            if (!body) {
                reply(io, key, context, fail("out of memory"));
                return;
            }
            if (!io.readExact(body, size, 30)) {
                free(body);
                backend.onReject("the file arrived incomplete");
                return;
            }
            if (!secureEquals(sha256Hex(body, size), args[2])) {
                free(body);
                backend.onReject("the file arrived damaged");
                reply(io, key, context, fail("the file arrived damaged"));
                return;
            }
        }
        bool sent;
        {
            Response r = backend.handle(args, body, (size_t) size);
            free(body);
            sent = reply(io, key, context, r);
        }
        backend.afterReply();
        if (!sent) return backend.onReject("could not send the reply");
    }
}
