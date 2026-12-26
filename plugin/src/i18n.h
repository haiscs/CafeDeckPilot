// Console language: used for on-screen messages, for title names and to tell the PC app which language to use.
#pragma once
#include <nn/acp/title.h>

enum class Msg {
    Access, Off, View, Control, Pause, Never, // settings menu
    Connected, KeyMissing,
    UpdateQuestion, ControlQuestion, Updated, ControlAllowed,
    Count
};

// Reads the language and region again. Called every time an application starts.
void languageRefresh();
// Language tag such as "en-US", "es-419" or "ja"
const char *languageCode();
const char *msg(Msg m);
// Title name in the console language; falls back to English and then to any language available
const char *localizedName(const ACPMetaXml *meta);
