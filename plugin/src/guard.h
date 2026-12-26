// Decides whether the PC controls the console or only watches. Independent from the Wii U: the simulator tests it.
#pragma once
#include <cstdint>
#include <cstring>

// Setting of the Aroma menu
enum Access : int32_t { ACCESS_OFF, ACCESS_VIEW, ACCESS_CONTROL };

struct Guard {
    volatile int32_t access        = ACCESS_CONTROL;
    volatile uint32_t pauseMinutes = 60; // 0: never
    volatile bool paused           = false;
    uint64_t lastSeen              = 0; // milliseconds since the console was turned on

    // A PC with the key is here. After too long without any, control waits until somebody allows it on the console
    void seen(uint64_t now) {
        if (!pauseMinutes) paused = false;
        else if (now - lastSeen >= pauseMinutes * 60000ull) paused = true;
        lastSeen = now;
    }

    // Why the PC may only watch, or null
    const char *viewOnly(const char *command = "") const {
        if (access != ACCESS_CONTROL) return "the console only lets the PC watch: change it in the Aroma plugin menu";
        // An update asks for permission by itself
        if (paused && strcmp(command, "update") != 0) return "control is paused: hold L, R and + on the GamePad to allow it";
        return nullptr;
    }
};
