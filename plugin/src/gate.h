// Waiting room for the connections that have not proved yet that they have the key.
// There can be several at once and each one has a few seconds in total, so nobody without the key can keep the others
// out. Independent from the Wii U: the simulator tests this same code.
#pragma once
#include "net.h"
#include "session.h"

// What the console, or the simulator, does for the gate
struct Host {
    virtual ~Host()                                                 = default;
    virtual uint64_t now()                                          = 0; // milliseconds
    virtual bool stopping()                                         = 0;
    virtual bool allowed(uint32_t ip)                               = 0;
    virtual void random(void *out, size_t size)                     = 0;
    virtual void mixRandom(const void *data, size_t size)           = 0; // the PC sends some too
    virtual void serve(Io &io, Noise &noise, const char *peer)      = 0; // it has the key
    virtual void rejected(const char *peer, const char *why)        = 0;
};

class Gate {
public:
    Gate(Host &host, const std::string &key);
    ~Gate() { clear(); }
    // Waits up to ms for something to happen and takes care of it. False if the listening socket stopped working
    bool step(Socket listening, int ms);
    void clear();

private:
    static constexpr int GUESTS = 8, PER_ADDRESS = 3;
    static constexpr uint64_t GUEST_MS = 5000;
    // Length (2 bytes) and first Noise message, with 32 random bytes inside
    static constexpr size_t HELLO = 2 + NOISE_HELLO + 32;
    struct Guest {
        Socket fd = NO_SOCKET;
        uint32_t ip;
        uint64_t until;
        std::string greeting;
        uint8_t hello[HELLO];
        size_t got;
    };

    bool admit(Socket listening);
    Guest &place(uint32_t ip);
    void hear(Guest &g);
    void leave(Guest &g, const char *why = nullptr);

    Host &mHost;
    uint8_t mShared[32];
    Guest mGuests[GUESTS];
};
