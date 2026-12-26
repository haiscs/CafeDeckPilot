#pragma once
#include "guard.h"
#include "session.h"

// Apps started since the console was turned on: tells the PC when switching apps has finished
inline uint32_t gAppStarts = 0;
// What the PC may do
inline Guard gGuard;

class WiiUBackend : public Backend {
public:
    WiiUBackend(volatile bool &stop, const char *peer) : mStop(stop), mPeer(peer) {}
    Response handle(const std::vector<std::string> &args, const uint8_t *body, size_t size) override;
    void afterReply() override;
    const char *viewOnly(const std::string &command) override;
    void onReject(const char *why) override;
    // Releases the buttons if the PC disconnects halfway through a command
    void finish();

private:
    enum class Pending { None, Launch, Menu, Reboot, Shutdown };
    void logPeer();
    Response run(const std::vector<std::string> &args, const uint8_t *body, size_t size);
    Response waitInput(uint32_t before);
    volatile bool &mStop;
    std::string mPeer;
    bool mPeerLogged = false;
    Pending mPending = Pending::None;
    uint64_t mTitle  = 0;
};
