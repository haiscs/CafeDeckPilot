#include "screen.h"
#include "input.h"
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <notifications/notifications.h>

static std::string named(const std::string &text) { return "CafeDeckPilot: " + text; }

bool screenSay(const std::string &text, float seconds) {
    return NotificationModule_AddInfoNotificationEx(named(text).c_str(), seconds, {255, 255, 255, 255}, {60, 60, 60, 255}, nullptr, nullptr, true) == NOTIFICATION_MODULE_RESULT_SUCCESS;
}

Answer screenAsk(Msg question, volatile bool &stop) {
    auto wait = [&](int seconds, auto done) {
        for (int i = 0; i < seconds * 20 && !stop; i++) {
            if (done()) return true;
            OSSleepTicks(OSMillisecondsToTicks(50));
        }
        return false;
    };
    // Nothing can be shown yet while an application starts
    NotificationModuleHandle handle;
    bool shown = wait(10, [&] { return NotificationModule_AddDynamicNotification(named(msg(question)).c_str(), &handle) == NOTIFICATION_MODULE_RESULT_SUCCESS; });
    if (!shown) return Answer::NotShown;
    inputAsk();
    bool yes = wait(60, inputConfirmed);
    NotificationModule_FinishDynamicNotification(handle, 0);
    return yes ? Answer::Yes : Answer::No;
}
