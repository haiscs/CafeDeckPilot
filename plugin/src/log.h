#pragma once
#include <string>
// Log in sd:/wiiu/CafeDeckPilot/log.txt. Do not call it from the drawing or GamePad hooks: it writes to the SD card.
void logInit();
void logf_(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
std::string logTail(size_t bytes);
#define LOG(...) logf_(__VA_ARGS__)
