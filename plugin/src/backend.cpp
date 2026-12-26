#include "backend.h"
#include "capture.h"
#include "files.h"
#include "i18n.h"
#include "input.h"
#include "log.h"
#include "screen.h"
#include "server.h"
#include <coreinit/launch.h>
#include <coreinit/mcp.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/title.h>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <nn/acp.h>
#include <sysapp/launch.h>
#include <sysapp/title.h>
#include <unistd.h>

#define PLUGIN_PATH   "fs:/vol/external01/wiiu/environments/aroma/plugins/CafeDeckPilot.wps"
#define UPLOAD_PATH   "fs:/vol/external01/wiiu/CafeDeckPilot/update.tmp"
#define PREVIOUS_PATH "fs:/vol/external01/wiiu/CafeDeckPilot/previous.wps"

namespace {
    // System Settings and System Transfer can format the console:
    // there, the bridge only lets the PC watch.
    bool isProtected(uint64_t t) {
        uint64_t base = t & ~0xF00ull;
        return base == 0x0005001010047000ull || base == 0x0005001010062000ull;
    }

    std::string titleName(ACPMetaXml *meta, uint64_t id) {
        if (ACPGetTitleMetaXml(id, meta) != ACP_RESULT_SUCCESS) return "";
        return jsonEscape(localizedName(meta));
    }

    // Why the PC may only watch in the current application, or ""
    const char *viewReason() {
        return isProtected(OSGetTitleID()) ? "system" : gGuard.access != ACCESS_CONTROL ? "setting" : gGuard.paused ? "paused" : "";
    }

    ACPMetaXml *allocMeta() { return (ACPMetaXml *) memalign(0x40, sizeof(ACPMetaXml)); }

    Response status() {
        char buf[512];
        std::string name;
        uint64_t id = OSGetTitleID();
        ACPInitialize();
        if (auto *meta = allocMeta()) {
            name = titleName(meta, id);
            free(meta);
        }
        ACPFinalize();
        MCPSystemVersion v = {};
        int h              = MCP_Open();
        if (h >= 0) {
            MCP_GetSystemVersion(h, &v);
            MCP_Close(h);
        }
        const char *why = viewReason();
        snprintf(buf, sizeof(buf), "\",\"system\":\"%u.%u.%u%c\",\"gamepad_battery\":%d,\"gamepad_reads\":%u,\"app_starts\":%u,\"view_only\":%s,\"view_reason\":\"%s\",\"language\":\"%s\"}",
                 (unsigned) v.major, (unsigned) v.minor, (unsigned) v.patch, v.region ? v.region : ' ', gamepadBattery(), (unsigned) inputReads(), (unsigned) gAppStarts, *why ? "true" : "false", why, languageCode());
        char head[96];
        snprintf(head, sizeof(head), "{\"version\":\"" CDP_VERSION "\",\"title_id\":\"%016llx\",\"title\":\"", (unsigned long long) id);
        return okText(head + name + buf);
    }

    Response titles() {
        constexpr uint32_t MAX = 1500;
        auto *list             = (MCPTitleListType *) memalign(0x40, MAX * sizeof(MCPTitleListType));
        auto *meta             = allocMeta();
        if (!list || !meta) {
            free(list);
            free(meta);
            return fail("out of memory");
        }
        uint32_t count = 0;
        int h          = MCP_Open();
        MCPError err   = h < 0 ? h : MCP_TitleList(h, &count, list, MAX * sizeof(MCPTitleListType));
        if (h >= 0) MCP_Close(h);
        std::string out = "[";
        if (!err) {
            ACPInitialize();
            for (uint32_t i = 0; i < count && i < MAX && !serverStopping(); i++) {
                auto &t = list[i];
                if (t.appType != MCP_APP_TYPE_GAME && t.appType != MCP_APP_TYPE_GAME_WII && t.appType != MCP_APP_TYPE_SYSTEM_APPS && t.appType != MCP_APP_TYPE_SYSTEM_SETTINGS) continue;
                std::string name = titleName(meta, t.titleId);
                if (name.empty()) continue;
                char dev[11] = {};
                memcpy(dev, t.indexedDevice, 10);
                char head[80];
                snprintf(head, sizeof(head), "%s{\"id\":\"%016llx\",\"on\":\"", out.size() > 1 ? "," : "", (unsigned long long) t.titleId);
                out += head + jsonEscape(dev) + "\",\"name\":\"" + name + "\"}";
            }
            ACPFinalize();
        }
        free(list);
        free(meta);
        if (err) return fail("the console did not return the title list");
        return okText(out + "]");
    }

    bool writeFile(const char *path, const uint8_t *data, size_t size) {
        FILE *f = fopen(path, "wb");
        if (!f) return false;
        bool ok = fwrite(data, 1, size, f) == size;
        if (fclose(f) != 0) ok = false;
        if (!ok) return false;
        // Read it back and compare before trusting it
        f = fopen(path, "rb");
        if (!f) return false;
        auto *buf  = (uint8_t *) malloc(16384);
        size_t pos = 0, n;
        while (buf && (n = fread(buf, 1, 16384, f)) > 0) {
            if (pos + n > size || memcmp(buf, data + pos, n) != 0) break;
            pos += n;
        }
        free(buf);
        fclose(f);
        return pos == size;
    }

    // Apart from the log, the only thing the bridge writes to the SD card is its own new version, and only if somebody
    // at the console says yes: a plugin can do anything
    Response update(const uint8_t *data, size_t size, volatile bool &stop) {
        static const uint8_t elf[4] = {0x7F, 'E', 'L', 'F'};
        if (size < 64 || memcmp(data, elf, 4) != 0 || data[7] != 0xCA || data[8] != 0xFE || data[9] != 'P' || data[10] != 'L') {
            return fail("the file is not an Aroma plugin");
        }
        switch (screenAsk(Msg::UpdateQuestion, stop)) {
            case Answer::NotShown: return fail("the console could not show the question");
            case Answer::No: return fail("nobody accepted the update on the console");
            case Answer::Yes: LOG("  accepted on the console");
        }
        if (!writeFile(UPLOAD_PATH, data, size)) {
            remove(UPLOAD_PATH);
            return fail("could not write to the SD card");
        }
        remove(PREVIOUS_PATH);
        if (rename(PLUGIN_PATH, PREVIOUS_PATH) != 0) return fail("could not keep the previous version");
        if (rename(UPLOAD_PATH, PLUGIN_PATH) != 0) {
            rename(PREVIOUS_PATH, PLUGIN_PATH);
            return fail("could not activate the new version; the previous one is still in place");
        }
        screenSay(msg(Msg::Updated), 6);
        return okText("{\"reboot_needed\":true}");
    }

    bool parseTitle(const std::string &s, uint64_t &id) {
        if (s.size() != 16 || s.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
        id = strtoull(s.c_str(), nullptr, 16);
        return true;
    }
} // namespace

Response WiiUBackend::waitInput(uint32_t before) {
    while (inputActive() && !mStop) OSSleepTicks(OSMillisecondsToTicks(5));
    OSSleepTicks(OSMillisecondsToTicks(35)); // let the game see the button released
    // If nobody read the GamePad, the press was lost: better to say so
    return okText(inputReads() != before ? "{\"delivered\":true}" : "{\"delivered\":false}");
}

// Log who connected only when there is something to tell
void WiiUBackend::logPeer() {
    if (mPeerLogged) return;
    mPeerLogged = true;
    LOG("connection from %s", mPeer.c_str());
}

Response WiiUBackend::handle(const std::vector<std::string> &args, const uint8_t *body, size_t size) {
    std::vector<std::string> a = args;
    // The PC window asks for the status every few seconds: with "quiet" only failures are logged,
    // so the log does not fill up and the SD card does not wear out
    if (a.size() > 1 && a.back() == "quiet" && (a[0] == "status" || a[0] == "shot" || a[0] == "log" || a[0] == "ls" || a[0] == "stat" || a[0] == "read")) {
        a.pop_back();
        Response r = run(a, body, size);
        if (!r.ok) {
            logPeer();
            LOG("ERROR in %s (automatic query): %.200s", a[0].c_str(), r.text.c_str());
        }
        return r;
    }
    logPeer();
    std::string line;
    if (a[0] == "touch") line = "touch"; // where it was touched could give away a password
    else for (auto &x : a) line += (line.empty() ? "" : " ") + x;
    // Logged before running it: if the console freezes, the last line says which command did it
    LOG("command: %s", line.c_str());
    OSTime start = OSGetTime();
    Response r   = run(a, body, size);
    LOG("  %s in %u ms: %.200s", r.ok ? "ok" : "ERROR", (unsigned) OSTicksToMilliseconds(OSGetTime() - start), r.data ? "(binary data)" : a[0] == "titles" || a[0] == "log" || a[0] == "ls" ? "(list)" : r.text.c_str());
    return r;
}

Response WiiUBackend::run(const std::vector<std::string> &a, const uint8_t *body, size_t size) {
    const std::string &cmd = a[0];
    size_t n               = a.size();
    long x, y, ms, v;
    uint32_t reads = inputReads();

    if (cmd == "status" && n == 1) return status();
    if (cmd == "titles" && n == 1) return titles();
    if (cmd == "log" && n == 2 && parseInt(a[1], 1, 512 * 1024, v)) return okText(logTail(v));
    if (cmd == "shot" && n == 3 && (a[1] == "tv" || a[1] == "gamepad") && parseInt(a[2], 10, 100, v)) return captureScreen(a[1] == "gamepad", v);
    if (cmd == "ls" && n == 2) return filesList(a[1], mStop);
    if (cmd == "stat" && n == 2) return filesStat(a[1]);
    if (cmd == "read" && n == 4 && parseInt(a[2], 0, 0x7FFFFFFF, x) && parseInt(a[3], 1, 1024 * 1024, y)) return filesRead(a[1], x, y);
    if (cmd == "update" && n == 3 && body) return update(body, size, mStop);

    if (cmd == "press" || cmd == "stick" || cmd == "touch") {
        if (isProtected(OSGetTitleID())) return fail("System Settings and System Transfer are view only");
        if (cmd == "press" && n == 3 && parseInt(a[1], 1, 0x7FFFF, v) && parseInt(a[2], 20, 10000, ms)) {
            inputPress(v, ms);
            return waitInput(reads);
        }
        // Axes in hundredths: -100..100
        if (cmd == "stick" && n == 5 && (a[1] == "l" || a[1] == "r") && parseInt(a[2], -100, 100, x) && parseInt(a[3], -100, 100, y) && parseInt(a[4], 20, 10000, ms)) {
            inputStick(a[1] == "l" ? Stick::Left : Stick::Right, x / 100.f, y / 100.f, ms);
            return waitInput(reads);
        }
        if (cmd == "touch" && n == 4 && parseInt(a[1], 0, 1279, x) && parseInt(a[2], 0, 719, y) && parseInt(a[3], 20, 10000, ms)) {
            inputTouch(x, y, ms);
            return waitInput(reads);
        }
        return fail("invalid parameters");
    }

    if (cmd == "launch" && n == 2) {
        if (!parseTitle(a[1], mTitle)) return fail("invalid title ID");
        if (isProtected(mTitle)) return fail("that title is protected: open it from the console");
        if (!SYSCheckTitleExists(mTitle)) return fail("that title is not installed");
        mPending = Pending::Launch;
        return okText();
    }
    if (cmd == "menu" && n == 1) mPending = Pending::Menu;
    else if (cmd == "reboot" && n == 1) mPending = Pending::Reboot;
    else if (cmd == "shutdown" && n == 1) mPending = Pending::Shutdown;
    else return fail("unknown command");
    return okText();
}

void WiiUBackend::afterReply() {
    Pending p = mPending;
    mPending  = Pending::None;
    if (p == Pending::None) return;
    LOG("  switching application or shutting down");
    OSSleepTicks(OSMillisecondsToTicks(100)); // let the reply leave the network first
    switch (p) {
        case Pending::Launch: SYSLaunchTitle(mTitle); break;
        case Pending::Menu: SYSLaunchMenu(); break;
        case Pending::Reboot:
            OSForceFullRelaunch();
            SYSLaunchMenu();
            break;
        case Pending::Shutdown: OSShutdown(); break;
        default: break;
    }
}

void WiiUBackend::onReject(const char *why) {
    logPeer();
    LOG("connection closed: %s", why);
}

const char *WiiUBackend::viewOnly(const std::string &command) {
    const char *why = gGuard.viewOnly(command.c_str());
    if (!why) return nullptr;
    logPeer();
    LOG("refused %s: %s", command.c_str(), why);
    // Somebody may be at the console to answer. It must not cover the game all the time
    static OSTime next = 0;
    if (gGuard.access == ACCESS_CONTROL && OSGetSystemTime() >= next && screenSay(msg(Msg::ControlQuestion), 8)) {
        next = OSGetSystemTime() + (OSTime) OSSecondsToTicks(30);
    }
    return why;
}

void WiiUBackend::finish() { inputRelease(); }
