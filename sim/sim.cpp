// Simulator for the PC: it uses the same protocol, encryption, path and log code as the console.
//   sim <port> <key> [folder] [language]   answers like a console; the folder plays the role of its storage.
//                                          Optional files in it: screen.jpg (image it sends), language.txt,
//                                          title.txt (running app), titles.json (installed apps) and
//                                          access.txt ("view" or "paused": what the PC may do).
#include "../plugin/src/crypto.h"
#include "../plugin/src/gate.h"
#include "../plugin/src/guard.h"
#include "../plugin/src/logfile.h"
#include "../plugin/src/paths.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
namespace fs = std::filesystem;

struct Mock : Backend {
    static inline std::string reasons, reason, disk, language = "en-US", id = "0005000010101d00", next, mode;
    static inline int starts = 1;
    static inline ULONGLONG at = 0;
    void onReject(const char *why) override { reasons += std::string(why) + "\n"; }
    const char *viewOnly(const std::string &command) override {
        static Guard guard;
        std::string word;
        if (std::ifstream f(fs::u8path(disk + "/access.txt")); f) f >> word;
        guard.access = word == "view" ? ACCESS_VIEW : ACCESS_CONTROL;
        guard.paused = word == "paused";
        reason = guard.access == ACCESS_VIEW ? "setting" : guard.paused ? "paused" : "";
        return guard.viewOnly(command.c_str());
    }
    Response handle(const std::vector<std::string> &a, const uint8_t *b, size_t n) override {
        // <folder>/language.txt changes the language while it runs, as the settings of a console would
        if (std::ifstream f(fs::u8path(disk + "/language.txt")); f) f >> language;
        // <folder>/launch.txt says how opening an app goes: ok, back (returns to the menu), stay (nothing happens) or gone
        if (at && GetTickCount64() > at) {
            if (mode == "gone") exit(0);
            if (mode == "ok") id = next;
            if (mode != "stay") starts++;
            at = 0;
        }
        std::string title = "Simulator \"x\"\n";
        if (std::ifstream f(fs::u8path(disk + "/title.txt")); f) std::getline(f, title);
        if (a[0] == "status") viewOnly("");
        if (a[0] == "status") return okText("{\"title\":\"" + jsonEscape(title.c_str()) + "\",\"title_id\":\"" + id + "\",\"app_starts\":" + std::to_string(starts) + ",\"system\":\"5.5.6U\",\"gamepad_battery\":4,\"view_only\":" + (reason.empty() ? "false" : "true") + ",\"view_reason\":\"" + reason + "\",\"language\":\"" + language + "\"}");
        if (a[0] == "log") return okText(reasons);
        if (std::ifstream f(fs::u8path(disk + "/titles.json")); f && a[0] == "titles") return okText(std::string(std::istreambuf_iterator<char>(f), {}));
        if (a[0] == "titles") return okText("[{\"id\":\"0005000010101d00\",\"on\":\"usb\",\"name\":\"Test game\"},{\"id\":\"0005000010101e00\",\"on\":\"mlc\",\"name\":\"Another game\"},{\"id\":\"0005000010101f00\",\"on\":\"odd\",\"name\":\"Disc game\"},{\"id\":\"0005001010047100\",\"on\":\"mlc\",\"name\":\"System Settings\"}]");
        if (a[0] == "shot") {
            std::ifstream image(fs::u8path(disk + "/screen.jpg"), std::ios::binary);
            if (image) return okText(std::string(std::istreambuf_iterator<char>(image), {}));
            Response r;
            r.size = 3000000;
            r.data = (uint8_t *) malloc(r.size);
            for (size_t i = 0; i < r.size; i++) r.data[i] = (uint8_t) (i * 7);
            return r;
        }
        // A folder on the PC plays the role of the console storage
        if (a[0] == "ls" && a[1] == "/") {
            std::string o = "[";
            for (auto *v : {"slc", "mlc", "usb", "slccmpt", "disc", "sd"}) if (fs::exists(fs::u8path(disk + "/" + v))) o += std::string(o.size() > 1 ? "," : "") + "{\"n\":\"" + v + "\",\"d\":1,\"s\":0}";
            return okText(o + "]");
        }
        if (a[0] == "ls" || a[0] == "stat" || a[0] == "read") {
            FilePath p;
            if (!parsePath(a[1], p)) return fail("invalid path");
            fs::path f = fs::u8path(disk + "/" + p.volume + p.rest);
            if (!fs::exists(f)) return fail("that path does not exist");
            auto one = [](const fs::path &q) { bool d = fs::is_directory(q); return "\"d\":" + std::to_string(d) + ",\"s\":" + std::to_string(d ? 0 : fs::file_size(q)) + "}"; };
            if (a[0] == "stat") return okText("{" + one(f));
            if (a[0] == "ls") {
                std::string o = "[";
                for (auto &e : fs::directory_iterator(f)) o += (o.size() > 1 ? ",{\"n\":\"" : "{\"n\":\"") + jsonEscape((const char *) e.path().filename().u8string().c_str()) + "\"," + one(e.path());
                return okText(o + "]");
            }
            if (isSecret(p)) return fail("it contains accounts or keys: it can be listed, but not copied over the network");
            std::ifstream in(f, std::ios::binary);
            in.seekg(atol(a[2].c_str()));
            std::string d(atol(a[3].c_str()), 0);
            in.read(d.data(), d.size());
            d.resize(in.gcount());
            return okText(d);
        }
        if (a[0] == "update") return okText("{\"sha\":\"" + sha256Hex(b, n) + "\"}");
        if (std::ifstream f(fs::u8path(disk + "/launch.txt")); f && a[0] == "launch") {
            f >> mode;
            next = a[1];
            at = GetTickCount64() + 1500;
            return okText("{}");
        }
        if (a[0] == "launch") return fail("that title is not installed");
        std::string all;
        for (auto &x : a) all += x + " ";
        return okText("{\"echo\":\"" + all + "\",\"delivered\":" + (a[0] == "touch" ? "false" : "true") + "}");
    }
};
struct SimHost : Host {
    Random pool;
    SimHost() {
        std::random_device device;
        for (int i = 0; i < 8; i++) {
            unsigned x = device();
            pool.mix(&x, sizeof x);
        }
    }
    uint64_t now() override { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    bool stopping() override { return false; }
    bool allowed(uint32_t ip) override { return ip >> 24 == 127 && ip != 0x7F000063; } // 127.0.0.99 plays a stranger
    void random(void *out, size_t n) override { pool.take(out, n); }
    void mixRandom(const void *data, size_t n) override { pool.mix(data, n); }
    void serve(Io &io, Noise &noise, const char *) override {
        Mock m;
        runSession(io, noise, m);
    }
    void rejected(const char *peer, const char *why) override { Mock::reasons += std::string(peer) + ": " + why + "\n"; }
};

static std::string unhex(const char *s) {
    std::string out;
    for (unsigned x; sscanf(s, "%2x", &x) == 1; s += 2) out += (char) x;
    return out;
}
static std::string hex(const std::string &s) { return toHex((const uint8_t *) s.data(), s.size()); }

// noise <shared key> <prologue> <secret> <first message> <content of the second> [<message to open> <content to seal>]...
static int noiseMain(int n, char **v) {
    Noise noise((const uint8_t *) unhex(v[2]).data(), unhex(v[3]));
    std::string hello = unhex(v[5]), content(hello.size(), 0), answer = std::string(32, 0) + unhex(v[6]);
    bool ok = noise.readHello((const uint8_t *) hello.data(), hello.size(), (uint8_t *) content.data());
    puts(ok ? hex(content.substr(0, hello.size() - NOISE_HELLO)).c_str() : "no");
    size_t size = answer.size() - 32;
    answer.resize(size + NOISE_HELLO);
    if (!ok || !noise.writeHello((const uint8_t *) unhex(v[4]).data(), (uint8_t *) answer.data(), size)) return puts("no"), 0;
    puts(hex(answer).c_str());
    for (int i = 7; i + 1 < n; i += 2) {
        std::string in = unhex(v[i]), out = unhex(v[i + 1]);
        ok = noise.open((uint8_t *) in.data(), in.size() - NOISE_TAG);
        puts(ok ? hex(in.substr(0, in.size() - NOISE_TAG)).c_str() : "no");
        size = out.size();
        out.resize(size + NOISE_TAG);
        noise.seal((uint8_t *) out.data(), size);
        puts(hex(out).c_str());
    }
    return 0;
}

// Prints the line of the first check that fails
#define CHECK(x) if (!(x)) return printf("line %d: %s\n", __LINE__, #x), 1
static int guardMain() {
    constexpr uint64_t MIN = 60000;
    Guard g;
    g.seen(59 * MIN); // the console was turned on 59 minutes ago
    CHECK(!g.viewOnly() && !g.viewOnly("update"));
    g.seen(118 * MIN);
    CHECK(!g.viewOnly());
    g.seen(178 * MIN); // an hour without any PC
    CHECK(g.paused && strstr(g.viewOnly("press"), "paused") && !g.viewOnly("update"));
    g.seen(179 * MIN); // connecting again does not bring it back
    CHECK(g.paused);
    g.paused = false; // somebody accepted on the console
    g.seen(180 * MIN);
    CHECK(!g.viewOnly());
    g.pauseMinutes = 15;
    g.seen(195 * MIN);
    CHECK(g.viewOnly());
    g.pauseMinutes = 0; // never
    g.seen(9999 * MIN);
    CHECK(!g.viewOnly());
    g.access = ACCESS_VIEW;
    CHECK(strstr(g.viewOnly("press"), "watch") && strstr(g.viewOnly("update"), "watch"));

    Random a, b;
    uint8_t x[80], y[80];
    a.take(x, 80);
    b.take(y, 80);
    CHECK(!memcmp(x, y, 80) && memcmp(x, x + 32, 32)); // same state, same bytes, and no repeated blocks
    a.take(x, 80);
    CHECK(memcmp(x, y, 80));
    b.mix("?", 1);
    b.take(y, 80);
    CHECK(memcmp(x, y, 80));
    puts("ok");
    return 0;
}

int main(int n, char **v) {
    if (!strcmp(v[1], "path")) {
        FilePath p;
        if (!parsePath(v[2], p)) puts("no");
        else printf("%s|%s|%d\n", p.volume.c_str(), p.rest.c_str(), isSecret(p));
        return 0;
    }
    if (!strcmp(v[1], "noise")) return noiseMain(n, v);
    if (!strcmp(v[1], "guard")) return guardMain();
    if (!strcmp(v[1], "hmac")) {
        HmacSha256 h(v[2]);
        std::string m(atoi(v[3]), 'z');
        h.update(m);
        printf("%s %s\n", sha256Hex(m.data(), m.size()).c_str(), h.finishHex().c_str());
        return 0;
    }
    if (!strcmp(v[1], "log")) {
        LogFile f{v[2], std::string(v[2]) + ".old", 500};
        for (int i = 0; i < 100; i++) if (!f.append("line " + std::to_string(i))) return 1;
        fputs(f.tail(40).c_str(), stdout);
        return 0;
    }
    if (n > 3) Mock::disk = v[3];
    if (n > 4) Mock::language = v[4];
    WSADATA w;
    WSAStartup(0x202, &w);
    SOCKET l = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_port        = htons((u_short) atoi(v[1]));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(l, (sockaddr *) &a, sizeof a) || listen(l, 8)) return 1;
    socketNoWait(l);
    puts("ready"); fflush(stdout);
    SimHost host;
    Gate gate(host, v[2]);
    while (gate.step(l, 200)) {}
    return 1;
}
