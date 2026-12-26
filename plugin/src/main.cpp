// CafeDeckPilot: see and control a Wii U from a PC over the local network.
// Copyright (C) 2026 Hailey_SS (@HaiScS). License: GPL-3.0-only.
#include "backend.h"
#include "capture.h"
#include "i18n.h"
#include "input.h"
#include "log.h"
#include "server.h"
#include <coreinit/title.h>
#include <mocha/mocha.h>
#include <notifications/notifications.h>
#include <wups.h>
#include <wups/config/WUPSConfigItemBoolean.h>
#include <wups/config_api.h>
#include <wups/storage.h>

WUPS_PLUGIN_NAME("CafeDeckPilot");
WUPS_PLUGIN_DESCRIPTION("See and control your Wii U from your PC over the local network");
WUPS_PLUGIN_VERSION("v" CDP_VERSION);
WUPS_PLUGIN_AUTHOR("Hailey_SS");
WUPS_PLUGIN_LICENSE("GPLv3");
WUPS_USE_WUT_DEVOPTAB();
WUPS_USE_STORAGE("cafedeckpilot");

static bool sEnabled = true;

static void enabledChanged(ConfigItemBoolean *, bool value) {
    sEnabled = value;
    LOG("control from the PC: %s", value ? "on" : "off");
    WUPSStorageAPI::Store("enabled", value);
}

static WUPSConfigAPICallbackStatus menuOpened(WUPSConfigCategoryHandle root) {
    WUPSConfigItemBoolean_AddToCategory(root, "enabled", msg(Msg::AllowControl), true, sEnabled, enabledChanged);
    return WUPSCONFIG_API_CALLBACK_RESULT_SUCCESS;
}

static void menuClosed() {
    WUPSStorageAPI::SaveStorage();
    if (sEnabled) serverStart();
    else serverStop();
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
    WUPSStorageAPI::GetOrStoreDefault("enabled", sEnabled, true);
    WUPSStorageAPI::SaveStorage();
}

DEINITIALIZE_PLUGIN() {
    Mocha_DeInitLibrary();
    NotificationModule_DeInitLibrary();
}

ON_APPLICATION_START() {
    gAppStarts++;
    LOG("application started: %016llx (control %s)", (unsigned long long) OSGetTitleID(), sEnabled ? "on" : "off");
    languageRefresh();
    captureOnAppStart();
    inputRelease();
    if (sEnabled) serverStart();
}

ON_APPLICATION_REQUESTS_EXIT() {
    serverRequestStop();
    LOG("the application asks to exit");
}

ON_APPLICATION_ENDS() {
    serverStop();
    LOG("application closed normally");
}
