#include "logfile.h"
#include <cstdio>

bool LogFile::append(const std::string &line) const {
    FILE *f = fopen(path.c_str(), "ab");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    if (size > 0 && (size_t) size + line.size() + 1 > maxSize) {
        fclose(f);
        remove(oldPath.c_str());
        rename(path.c_str(), oldPath.c_str());
        f = fopen(path.c_str(), "ab");
        if (!f) return false;
    }
    std::string out = line + "\n";
    bool ok         = fwrite(out.data(), 1, out.size(), f) == out.size();
    return fclose(f) == 0 && ok;
}

std::string LogFile::tail(size_t bytes) const {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return "";
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    if (size < 0) size = 0;
    bool cut   = (size_t) size > bytes;
    size_t len = cut ? bytes : (size_t) size;
    std::string s(len, '\0');
    fseek(f, size - (long) len, SEEK_SET);
    s.resize(fread(s.data(), 1, len, f));
    fclose(f);
    if (cut) {
        size_t nl = s.find('\n');
        s.erase(0, nl == std::string::npos ? s.size() : nl + 1);
    }
    return s;
}
