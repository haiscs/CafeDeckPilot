#include "log.h"
#include "logfile.h"
#include <coreinit/mutex.h>
#include <coreinit/time.h>
#include <cstdarg>
#include <cstdio>

static OSMutex sMutex;
static const LogFile &file() {
    static const LogFile f = {"fs:/vol/external01/wiiu/CafeDeckPilot/log.txt", "fs:/vol/external01/wiiu/CafeDeckPilot/log.old.txt", 512 * 1024};
    return f;
}

void logInit() { OSInitMutex(&sMutex); }

void logf_(const char *fmt, ...) {
    char msg[700];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    OSCalendarTime t;
    OSTicksToCalendarTime(OSGetTime(), &t);
    char stamp[40];
    snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d.%03d ", t.tm_year, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, t.tm_msec);
    OSLockMutex(&sMutex);
    file().append(std::string(stamp) + msg);
    OSUnlockMutex(&sMutex);
}

std::string logTail(size_t bytes) {
    OSLockMutex(&sMutex);
    std::string s = file().tail(bytes);
    OSUnlockMutex(&sMutex);
    return s;
}
