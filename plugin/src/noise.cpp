#include "noise.h"
#include "crypto.h"
#include <cstring>
#include <monocypher.h>

namespace {
    // HKDF as defined by Noise, with two or three outputs
    void expand(const uint8_t chain[32], const uint8_t *data, size_t size, uint8_t a[32], uint8_t b[32], uint8_t c[32] = nullptr) {
        uint8_t key[32], out[33];
        HmacSha256 extract(chain, 32);
        extract.update(data, size);
        extract.finish(key);
        size_t used = 0;
        uint8_t i   = 1;
        for (uint8_t *to : {a, b, c}) {
            if (!to) break;
            out[used] = i++;
            HmacSha256 h(key, 32);
            h.update(out, used + 1);
            h.finish(out);
            memcpy(to, out, 32);
            used = 32;
        }
        crypto_wipe(key, sizeof(key));
        crypto_wipe(out, sizeof(out));
    }

    void start(crypto_aead_ctx &ctx, const uint8_t key[32], uint64_t count) {
        uint8_t nonce[12] = {};
        for (int i = 0; i < 8; i++) nonce[4 + i] = (uint8_t) (count >> (8 * i));
        crypto_aead_init_ietf(&ctx, key, nonce);
    }
} // namespace

void Noise::Cipher::seal(uint8_t *data, size_t size, const uint8_t *more, size_t moreSize) {
    crypto_aead_ctx ctx;
    start(ctx, key, count++);
    crypto_aead_write(&ctx, data, data + size, more, moreSize, data, size);
    crypto_wipe(&ctx, sizeof(ctx));
}

bool Noise::Cipher::open(uint8_t *data, size_t size, const uint8_t *more, size_t moreSize) {
    crypto_aead_ctx ctx;
    start(ctx, key, count);
    bool ok = crypto_aead_read(&ctx, data, data + size, more, moreSize, data, size) == 0;
    crypto_wipe(&ctx, sizeof(ctx));
    if (ok) count++;
    return ok;
}

void Noise::mixHash(const void *data, size_t size) {
    Sha256 s;
    s.update(mHash, 32);
    s.update(data, size);
    s.finish(mHash);
}

void Noise::mixKey(const uint8_t *data, size_t size) {
    expand(mChain, data, size, mChain, mHandshake.key);
    mHandshake.count = 0;
}

Noise::Noise(const uint8_t shared[32], const std::string &prologue) : mRemote{}, mHandshake{}, mReceive{}, mSend{} {
    static const char name[] = "Noise_NNpsk0_25519_ChaChaPoly_SHA256";
    Sha256 s;
    s.update(name, sizeof(name) - 1);
    s.finish(mHash);
    memcpy(mChain, mHash, 32);
    mixHash(prologue.data(), prologue.size());
    // Token "psk", the first one of the pattern
    uint8_t mixed[32];
    expand(mChain, shared, 32, mChain, mixed, mHandshake.key);
    mixHash(mixed, 32);
    crypto_wipe(mixed, sizeof(mixed));
}

Noise::~Noise() { crypto_wipe(this, sizeof(*this)); }

bool Noise::readHello(const uint8_t *message, size_t size, uint8_t *content) {
    if (size < NOISE_HELLO) return false;
    memcpy(mRemote, message, 32);
    mixHash(mRemote, 32);
    mixKey(mRemote, 32);
    const uint8_t *rest = message + 32;
    size -= NOISE_HELLO;
    crypto_aead_ctx ctx;
    start(ctx, mHandshake.key, mHandshake.count);
    bool ok = crypto_aead_read(&ctx, content, rest + size, mHash, 32, rest, size) == 0;
    crypto_wipe(&ctx, sizeof(ctx));
    mixHash(rest, size + NOISE_TAG);
    return ok;
}

bool Noise::writeHello(const uint8_t secret[32], uint8_t *message, size_t size) {
    crypto_x25519_public_key(message, secret);
    mixHash(message, 32);
    mixKey(message, 32);
    uint8_t common[32];
    crypto_x25519(common, secret, mRemote);
    // A key chosen so that the result is always the same: nobody honest sends one
    static const uint8_t zero[32] = {};
    bool ok                       = crypto_verify32(common, zero) != 0;
    mixKey(common, 32);
    crypto_wipe(common, sizeof(common));
    mHandshake.seal(message + 32, size, mHash, 32);
    mixHash(message + 32, size + NOISE_TAG);
    expand(mChain, nullptr, 0, mReceive.key, mSend.key);
    crypto_wipe(mChain, sizeof(mChain));
    crypto_wipe(&mHandshake, sizeof(mHandshake));
    return ok;
}

void Noise::seal(uint8_t *data, size_t size) { mSend.seal(data, size, nullptr, 0); }
bool Noise::open(uint8_t *data, size_t size) { return mReceive.open(data, size, nullptr, 0); }
