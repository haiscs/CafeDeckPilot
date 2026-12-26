// CafeDeckPilot: see and control a Wii U from a PC over the local network.
// Copyright (C) 2026 Hailey_SS (@HaiScS). License: GPL-3.0-only.
#include "backend.h"
#include "capture.h"
#include "i18n.h"
#include "input.h"
#include "log.h"
#include "server.h"
#include <coreinit/time.h>
#include <coreinit/title.h>
#include <iterator>
#include <mocha/mocha.h>
#include <notifications/notifications.h>
#include <wups.h>
#include <wups/config/WUPSConfigItemMultipleValues.h>
#include <wups/config_api.h>
#include <wups/storage.h>

WUPS_PLUGIN_NAME("CafeDeckPilot");
WUPS_PLUGIN_DESCRIPTION("See and control your Wii U from your PC over the local network");
WUPS_PLUGIN_VERSION("v" CDP_VERSION);
WUPS_PLUGIN_AUTHOR("Hailey_SS");
WUPS_PLUGIN_LICENSE("GPLv3");
WUPS_USE_WUT_DEVOPTAB();
WUPS_USE_STORAGE("cafedeckpilot");

// Minutes without any PC. 0: never
static constexpr uint32_t PAUSES[] = {15, 30, 60, 120, 240, 0};
static constexpr const char *PAUSE_NAMES[] = {"15 min", "30 min", "1 h", "2 h", "4 h", nullptr};

static int pauseIndex(uint32_t minutes) {
    for (size_t i = 0; i < std::size(PAUSES); i++) {
        if (PAUSES[i] == minutes) return (int) i;
    }
    return 2;
}

static void accessChanged(ConfigItemMultipleValues *, uint32_t value) {
    gGuard.access = (int32_t) value;
    LOG("PC access: %s", value == ACCESS_OFF ? "off" : value == ACCESS_VIEW ? "view only" : "view and control");
    WUPSStorageAPI::Store("access", (int32_t) value);
}

static void pauseChanged(ConfigItemMultipleValues *, uint32_t value) {
    gGuard.pauseMinutes = value;
    LOG("control is paused after %u minutes without a PC (0: never)", (unsigned) value);
    WUPSStorageAPI::Store("pause", (uint32_t) value);
}

static WUPSConfigAPICallbackStatus menuOpened(WUPSConfigCategoryHandle root) {
    ConfigItemMultipleValuesPair access[] = {{ACCESS_OFF, msg(Msg::Off)}, {ACCESS_VIEW, msg(Msg::View)}, {ACCESS_CONTROL, msg(Msg::Control)}};
    ConfigItemMultipleValuesPair pause[std::size(PAUSES)];
    for (size_t i = 0; i < std::size(PAUSES); i++) pause[i] = {PAUSES[i], PAUSE_NAMES[i] ? PAUSE_NAMES[i] : msg(Msg::Never)};
    WUPSConfigItemMultipleValues_AddToCategory(root, "access", msg(Msg::Access), ACCESS_CONTROL, gGuard.access, access, std::size(access), accessChanged);
    WUPSConfigItemMultipleValues_AddToCategory(root, "pause", msg(Msg::Pause), pauseIndex(60), pauseIndex(gGuard.pauseMinutes), pause, std::size(pause), pauseChanged);
    return WUPSCONFIG_API_CALLBACK_RESULT_SUCCESS;
}

static void menuClosed() {
    WUPSStorageAPI::SaveStorage();
    if (gGuard.access != ACCESS_OFF) serverStart();
    else serverStop();
}

static void loadSettings() {
    int32_t access = ACCESS_CONTROL;
    if (WUPSStorageAPI::Get("access", access) != WUPS_STORAGE_ERROR_SUCCESS) {
        // Up to version 1.0.0 it was a yes or no
        bool enabled = true;
        WUPSStorageAPI::Get("enabled", enabled);
        access = enabled ? ACCESS_CONTROL : ACCESS_OFF;
        WUPSStorageAPI::Store("access", access);
        WUPSStorageAPI::DeleteItem("enabled");
    }
    // A damaged setting must not leave the door more open than before
    gGuard.access = access == ACCESS_CONTROL || access == ACCESS_VIEW ? access : ACCESS_OFF;
    uint32_t pause = 60;
    WUPSStorageAPI::GetOrStoreDefault("pause", pause, (uint32_t) 60);
    gGuard.pauseMinutes = PAUSES[pauseIndex(pause)];
    gGuard.lastSeen     = OSTicksToMilliseconds(OSGetSystemTime());
    WUPSStorageAPI::SaveStorage();
}

INITIALIZE_PLUGIN() {
    logInit();
    LOG("===== CafeDeckPilot " CDP_VERSION " loaded (" __DATE__ " " __TIME__ ") =====");
    auto nm = NotificationModule_InitLibrary();
    if (nm != NOTIFICATION_MODULE_RESULT_SUCCESS) LOG("ERROR: on-screen messages are not available: %s", NotificationModule_GetStatusStr(nm));
    auto mr = Mocha_InitLibrary();
    if (mr != MOCHA_RESULT_SUCCESS) LOG("ERROR: the file explorer is not available: %s", Mocha_GetStatusStr(mr));
    WUPSConfigAPIOptionsV1 options = {.name = "CafeDeckPilot"};
    if (WUPSConfigAPI_Init(options, menuOpened, menuClosed) != WUPSCONFIG_API_RESULT_SUCCESS) LOG("ERROR: could not create the settings menu");
    loadSettings();
}

DEINITIALIZE_PLUGIN() {
    Mocha_DeInitLibrary();
    NotificationModule_DeInitLibrary();
}

ON_APPLICATION_START() {
    gAppStarts++;
    LOG("application started: %016llx (PC access: %s)", (unsigned long long) OSGetTitleID(), gGuard.access == ACCESS_OFF ? "off" : gGuard.access == ACCESS_VIEW ? "view only" : "view and control");
    languageRefresh();
    captureOnAppStart();
    inputRelease();
    serverSeed();
    if (gGuard.access != ACCESS_OFF) serverStart();
}

ON_APPLICATION_REQUESTS_EXIT() {
    serverRequestStop();
    LOG("the application asks to exit");
}

ON_APPLICATION_ENDS() {
    serverStop();
    LOG("application closed normally");
}
