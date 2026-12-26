// Simulator for the PC: it uses the same session.cpp and crypto.cpp as the console.
//   sim <port> <key> [folder] [language]   answers like a console; the folder plays the role of its storage.
//                                          Optional files in it: screen.jpg (image it sends), language.txt,
//                                          title.txt (running app) and titles.json (installed apps).
#include "../plugin/src/crypto.h"
#include "../plugin/src/logfile.h"
#include "../plugin/src/paths.h"
#include "../plugin/src/session.h"
#include <winsock2.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
namespace fs = std::filesystem;

struct SockIo : Io {
    SOCKET s;
    bool readExact(void *d, size_t n, int secs) override {
        DWORD ms = secs * 1000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *) &ms, sizeof ms);
        for (auto *p = (char *) d; n;) {
            int r = recv(s, p, (int) n, 0);
            if (r <= 0) return false;
            p += r; n -= r;
        }
        return true;
    }
    bool writeAll(const void *d, size_t n) override {
        for (auto *p = (const char *) d; n;) {
            int r = send(s, p, (int) n, 0);
            if (r <= 0) return false;
            p += r; n -= r;
        }
        return true;
    }
};
struct Mock : Backend {
    static inline std::string reasons, disk, language = "en-US", id = "0005000010101d00", next, mode;
    static inline int starts = 1;
    static inline ULONGLONG at = 0;
    void onReject(const char *why) override { reasons += std::string(why) + "\n"; }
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
        if (a[0] == "status") return okText("{\"title\":\"" + jsonEscape(title.c_str()) + "\",\"title_id\":\"" + id + "\",\"app_starts\":" + std::to_string(starts) + ",\"system\":\"5.5.6U\",\"gamepad_battery\":4,\"language\":\"" + language + "\"}");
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
int main(int n, char **v) {
    if (!strcmp(v[1], "path")) {
        FilePath p;
        if (!parsePath(v[2], p)) puts("no");
        else printf("%s|%s|%d\n", p.volume.c_str(), p.rest.c_str(), isSecret(p));
        return 0;
    }
    if (n > 3) Mock::disk = v[3];
    if (n > 4) Mock::language = v[4];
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
    WSADATA w;
    WSAStartup(0x202, &w);
    SOCKET l = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_port        = htons((u_short) atoi(v[1]));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(l, (sockaddr *) &a, sizeof a) || listen(l, 4)) return 1;
    puts("ready"); fflush(stdout);
    for (int i = 0;; i++) {
        SockIo io;
        io.s = accept(l, nullptr, nullptr);
        Mock m;
        runSession(io, v[2], sha256Hex(&i, sizeof i).substr(0, 32), m);
        shutdown(io.s, SD_BOTH);
        closesocket(io.s);
    }
}
