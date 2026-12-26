// WUB1 protocol. This file does not depend on the Wii U: the PC simulator compiles the same code.
//
//   server -> WUB1 <nonce>\n
//   client -> <seq> <cnonce> <mac> <command> [args]\n [body]
//   server -> OK|ERR <length> <mac>\n <body>
//
// Every command and every reply carry an HMAC-SHA256 made with the shared key. The key never travels over the network.
// Error texts are always in English; the PC app translates them (app/lang).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

constexpr size_t MAX_LINE   = 1024;
constexpr size_t MAX_UPLOAD = 8 * 1024 * 1024;

struct Io {
    virtual ~Io()                                            = default;
    virtual bool readExact(void *dst, size_t len, int secs)  = 0;
    virtual bool writeAll(const void *src, size_t len)       = 0;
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
    // Called once the reply has been sent (restart, launch titles...)
    virtual void afterReply() {}
    virtual void onAuthenticated() {}
    // Why the connection was closed; the client is not told
    virtual void onReject(const char *) {}
};

void runSession(Io &io, const std::string &key, const std::string &nonce, Backend &backend);
bool parseInt(const std::string &s, long min, long max, long &out);
std::string jsonEscape(const char *s);
