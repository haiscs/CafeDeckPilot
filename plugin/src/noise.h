// Noise_NNpsk0_25519_ChaChaPoly_SHA256 (https://noiseprotocol.org): the side that answers.
// X25519 and ChaCha20-Poly1305 come from Monocypher. The tests check it against the published test vectors and against
// two other implementations: snow (the PC app) and Python's cryptography (the Python client).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

constexpr size_t NOISE_TAG = 16;
// What a handshake message adds to its content: a public key and a tag
constexpr size_t NOISE_HELLO = 32 + NOISE_TAG;

class Noise {
public:
    // Both sides need the same shared key and the same prologue
    Noise(const uint8_t shared[32], const std::string &prologue);
    ~Noise();
    Noise(const Noise &)            = delete;
    Noise &operator=(const Noise &) = delete;

    // First message, from the PC. False if it was not made with the same key. "content" gets size - NOISE_HELLO bytes
    bool readHello(const uint8_t *message, size_t size, uint8_t *content);
    // The answer, size + NOISE_HELLO bytes; its content, if any, has to be already in message + 32.
    // "secret" has to be new and random every time
    bool writeHello(const uint8_t secret[32], uint8_t *message, size_t size = 0);

    // From here on both sides have the same keys, one for each direction. They work in place
    void seal(uint8_t *data, size_t size); // writes the tag after the data
    bool open(uint8_t *data, size_t size); // the tag comes after the data. False if anything was altered, repeated or lost

private:
    struct Cipher {
        uint8_t key[32];
        uint64_t count;
        void seal(uint8_t *data, size_t size, const uint8_t *more, size_t moreSize);
        bool open(uint8_t *data, size_t size, const uint8_t *more, size_t moreSize);
    };
    void mixHash(const void *data, size_t size);
    void mixKey(const uint8_t *data, size_t size);

    uint8_t mHash[32], mChain[32], mRemote[32];
    Cipher mHandshake, mReceive, mSend;
};
