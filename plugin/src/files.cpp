#include "files.h"
#include "paths.h"
#include <coreinit/filesystem_fsa.h>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <mocha/mocha.h>

namespace {
    struct Volume {
        const char *name;
        const char *device; // only if it has to be mounted
        const char *path;
    };
    constexpr Volume VOLUMES[] = {
            {"slc", "/dev/slc01", "/vol/storage_cdp_slc"},
            {"mlc", nullptr, "/vol/storage_mlc01"},
            {"usb", nullptr, "/vol/storage_usb01"},
            {"slccmpt", "/dev/slccmpt01", "/vol/storage_cdp_cmpt"},
            {"disc", nullptr, "/vol/storage_odd03"},
            {"sd", nullptr, "/vol/external01"},
    };

    // Client with permissions that exists only during the command; closing it unmounts what it mounted
    class Client {
    public:
        Client() {
            FSAInit();
            mHandle = FSAAddClient(nullptr);
            if (mHandle < 0) return;
            auto r = Mocha_UnlockFSClientEx(mHandle);
            if (r != MOCHA_RESULT_SUCCESS) mError = std::string("Aroma did not grant access: ") + Mocha_GetStatusStr(r);
        }
        ~Client() {
            if (mMounted) FSAUnmount(mHandle, mMounted, FSA_UNMOUNT_FLAG_NONE);
            if (mHandle >= 0) FSADelClient(mHandle);
        }
        Client(const Client &)            = delete;
        Client &operator=(const Client &) = delete;

        bool open(const Volume &v) {
            if (mHandle < 0) mError = "the console did not grant access to its files";
            if (!mError.empty()) return false;
            if (!v.device) return true;
            FSError e = FSAMount(mHandle, v.device, v.path, FSA_MOUNT_FLAG_GLOBAL_MOUNT, nullptr, 0);
            // If it was already mounted, use it, and never unmount what was not mounted here
            if (e == FS_ERROR_ALREADY_EXISTS) return true;
            if (e < 0) {
                mError = std::string("could not open ") + v.name + ": " + FSAGetStatusStr(e);
                return false;
            }
            mMounted = v.path;
            return true;
        }
        FSAClientHandle handle() const { return mHandle; }
        const std::string &error() const { return mError; }

    private:
        FSAClientHandle mHandle = -1;
        const char *mMounted    = nullptr;
        std::string mError;
    };

    const Volume *findVolume(const std::string &name) {
        for (auto &v : VOLUMES) if (name == v.name) return &v;
        return nullptr;
    }

    Response error(const char *what, FSError e) {
        if (e == FS_ERROR_NOT_FOUND) return fail("that path does not exist");
        if (e == FS_ERROR_NOT_DIR) return fail("that path is not a folder");
        return fail(std::string(what) + ": " + FSAGetStatusStr(e));
    }

    // Every path goes through here: valid syntax and a known drive
    const Volume *resolve(const std::string &path, FilePath &p, std::string &why) {
        if (!parsePath(path, p)) {
            why = "invalid path";
            return nullptr;
        }
        const Volume *v = findVolume(p.volume);
        if (!v) why = "that drive does not exist";
        return v;
    }

    Response listVolumes() {
        std::string out = "[";
        for (auto &v : VOLUMES) {
            Client c;
            FSADirectoryHandle d;
            if (!c.open(v) || FSAOpenDir(c.handle(), v.path, &d) < 0) continue;
            FSACloseDir(c.handle(), d);
            out += std::string(out.size() > 1 ? "," : "") + "{\"n\":\"" + v.name + "\",\"d\":1,\"s\":0}";
        }
        return okText(out + "]");
    }
} // namespace

Response filesList(const std::string &path, volatile bool &stop) {
    FilePath p;
    std::string why;
    if (path == "/") return listVolumes();
    const Volume *v = resolve(path, p, why);
    if (!v) return fail(why);
    Client c;
    if (!c.open(*v)) return fail(c.error());
    FSADirectoryHandle d;
    FSError e = FSAOpenDir(c.handle(), (v->path + p.rest).c_str(), &d);
    if (e < 0) return error("could not open the folder", e);
    auto *entry     = (FSADirectoryEntry *) memalign(0x40, sizeof(FSADirectoryEntry));
    std::string out = "[";
    int count       = 0;
    // Generous limit: the largest system folder has a few hundred items
    while (entry && count < 4000 && !stop && (e = FSAReadDir(c.handle(), d, entry)) >= 0) {
        entry->name[sizeof(entry->name) - 1] = 0;
        bool dir                             = entry->info.flags & FS_STAT_DIRECTORY;
        char tail[48];
        snprintf(tail, sizeof(tail), "\",\"d\":%d,\"s\":%u}", dir ? 1 : 0, dir ? 0u : (unsigned) entry->info.size);
        out += std::string(count++ ? "," : "") + "{\"n\":\"" + jsonEscape(entry->name) + tail;
    }
    bool complete = entry && e == FS_ERROR_END_OF_DIR;
    free(entry);
    FSACloseDir(c.handle(), d);
    if (!complete) return count >= 4000 ? fail("the folder has too many items") : error("the listing is incomplete", e);
    return okText(out + "]");
}

Response filesStat(const std::string &path) {
    FilePath p;
    std::string why;
    const Volume *v = resolve(path, p, why);
    if (!v) return fail(why);
    Client c;
    if (!c.open(*v)) return fail(c.error());
    if (p.rest.empty()) return okText("{\"d\":1,\"s\":0}");
    auto *st = (FSAStat *) memalign(0x40, sizeof(FSAStat));
    if (!st) return fail("out of memory");
    FSError e = FSAGetStat(c.handle(), (v->path + p.rest).c_str(), st);
    bool dir  = st->flags & FS_STAT_DIRECTORY;
    char buf[160];
    snprintf(buf, sizeof(buf), "{\"d\":%d,\"s\":%u,\"mode\":\"%03x\",\"owner\":\"%08x\",\"group\":\"%08x\",\"secret\":%s}", dir ? 1 : 0, dir ? 0u : (unsigned) st->size,
             (unsigned) st->mode & 0xFFF, (unsigned) st->owner, (unsigned) st->group, isSecret(p) ? "true" : "false");
    free(st);
    return e < 0 ? error("could not read the details", e) : okText(buf);
}

Response filesRead(const std::string &path, uint32_t offset, uint32_t size) {
    FilePath p;
    std::string why;
    const Volume *v = resolve(path, p, why);
    if (!v) return fail(why);
    if (isSecret(p)) return fail("it contains accounts or keys: it can be listed, but not copied over the network");
    Client c;
    if (!c.open(*v)) return fail(c.error());
    FSAFileHandle f;
    FSError e = FSAOpenFileEx(c.handle(), (v->path + p.rest).c_str(), "r", (FSMode) 0, FS_OPEN_FLAG_NONE, 0, &f);
    if (e < 0) return error("could not open the file", e);
    Response r;
    r.data = (uint8_t *) memalign(0x40, (size + 0x3F) & ~0x3F);
    if (r.data) e = FSAReadFileWithPos(c.handle(), r.data, 1, size, offset, f, 0);
    FSACloseFile(c.handle(), f);
    if (!r.data) return fail("out of memory");
    if (e < 0) return error("could not read the file", e);
    r.size = (size_t) e; // bytes read; fewer than requested at the end of the file
    return r;
}
