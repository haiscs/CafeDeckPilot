#include "paths.h"

static int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parsePath(const std::string &encoded, FilePath &out) {
    std::string s;
    for (size_t i = 0; i < encoded.size(); i++) {
        if (encoded[i] != '%') {
            s += encoded[i];
            continue;
        }
        if (i + 2 >= encoded.size()) return false;
        int a = hexValue(encoded[i + 1]), b = hexValue(encoded[i + 2]);
        if (a < 0 || b < 0 || (a == 0 && b == 0)) return false;
        s += (char) (a << 4 | b);
        i += 2;
    }
    if (s.empty() || s[0] != '/' || s.size() > 500) return false;
    out = {};
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find('/', i);
        if (j == std::string::npos) j = s.size();
        std::string part = s.substr(i, j - i);
        i                = j + 1;
        if (part.empty()) continue;
        if (part.find('\\') != std::string::npos || part == "." || part == "..") return false;
        if (out.volume.empty()) {
            out.volume = part;
            continue;
        }
        if (out.volume == "sd" && (part.find_first_of("~:") != std::string::npos || part.back() == '.' || part.back() == ' ')) return false;
        out.rest += "/" + part;
    }
    return true;
}

bool isSecret(const FilePath &p) {
    std::string r = p.rest;
    for (auto &c : r) if (c >= 'A' && c <= 'Z') c += 32;
    auto under = [&r](const char *dir) {
        std::string d = dir;
        return r.compare(0, d.size(), d) == 0 && (r.size() == d.size() || r[d.size()] == '/');
    };
    if (p.volume == "mlc") return under("/usr/save/system/act") || under("/sys/title/0005001b/10054000");
    if (p.volume == "slc") return under("/sys/security") || under("/sys/rights") || under("/sys/proc/prefs") || under("/sys/config");
    if (p.volume == "slccmpt") return under("/shared2/sys/net") || under("/sys/cert.sys") || under("/ticket");
    if (p.volume == "sd") {
        std::string name = r.substr(r.rfind('/') == std::string::npos ? 0 : r.rfind('/') + 1);
        for (auto *s : {"key.txt", "otp.bin", "seeprom.bin", "slc.bin", "slccmpt.bin", "keys.txt"}) if (name == s) return true;
    }
    return false;
}
