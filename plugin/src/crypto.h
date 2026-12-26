#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

struct Sha256 {
    Sha256();
    void update(const void *data, size_t len);
    void finish(uint8_t out[32]);

private:
    void block(const uint8_t *p);
    uint32_t h[8];
    uint8_t buf[64];
    size_t used    = 0;
    uint64_t total = 0;
};

struct HmacSha256 {
    HmacSha256(const void *key, size_t len);
    explicit HmacSha256(const std::string &key) : HmacSha256(key.data(), key.size()) {}
    void update(const void *data, size_t len) { inner.update(data, len); }
    void update(const std::string &s) { inner.update(s.data(), s.size()); }
    void finish(uint8_t out[32]);
    std::string finishHex();

private:
    Sha256 inner;
    uint8_t opad[64];
};

// Random bytes from a secret state. Anything hard to guess can be mixed in, and what already came out
// can't be worked out from the state left behind.
class Random {
public:
    void mix(const void *data, size_t len);
    void take(void *out, size_t len);

private:
    uint8_t state[32] = {};
};

std::string toHex(const uint8_t *data, size_t len);
std::string sha256Hex(const void *data, size_t len);
// Constant-time comparison
bool secureEquals(const std::string &a, const std::string &b);
