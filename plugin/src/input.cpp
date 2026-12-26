#include "input.h"
#include <coreinit/cache.h>
#include <coreinit/mutex.h>
#include <coreinit/time.h>
#include <cstring>
#include <vpad/input.h>
#include <wups.h>

namespace {
    struct Injected {
        uint32_t buttons = 0;
        VPADVec2D left{}, right{};
        bool useLeft = false, useRight = false, touch = false;
        int touchX = 0, touchY = 0;
        OSTime until = 0;
    };
    // A mutex here could slow the game down; a version counter (seqlock) is used instead
    volatile uint32_t sVersion = 0;
    Injected sInput;
    uint32_t sPreviousButtons   = 0;
    volatile uint32_t sReads    = 0;
    volatile int sBattery       = -1;

    constexpr uint32_t CONFIRM      = VPAD_BUTTON_L | VPAD_BUTTON_R | VPAD_BUTTON_PLUS;
    volatile uint32_t sQuestion     = 0;
    volatile uint32_t sConfirms     = 0;
    uint32_t sConfirmsSeen          = 0;

    void watchConfirm(uint32_t held) {
        static OSTime since      = 0;
        static uint32_t question = 0;
        static bool used         = false;
        if ((held & CONFIRM) != CONFIRM) {
            since    = 0;
            question = sQuestion;
            used     = false;
            return;
        }
        if (used || question != sQuestion) return;
        OSTime now = OSGetSystemTime();
        if (!since) since = now;
        if (now - since < (OSTime) OSMillisecondsToTicks(1500)) return;
        used      = true;
        sConfirms = sConfirms + 1;
    }

    void publish(const Injected &in) {
        sVersion = sVersion + 1;
        OSMemoryBarrier();
        sInput = in;
        OSMemoryBarrier();
        sVersion = sVersion + 1;
        OSMemoryBarrier();
    }

    bool snapshot(Injected &out) {
        for (int i = 0; i < 4; i++) {
            uint32_t v = sVersion;
            OSMemoryBarrier();
            if (v & 1) continue;
            out = sInput;
            OSMemoryBarrier();
            if (v == sVersion) return true;
        }
        return false;
    }

    OSTime deadline(uint32_t ms) { return OSGetTime() + (OSTime) OSMillisecondsToTicks(ms); }

    uint32_t stickBits(const VPADVec2D &v, uint32_t l, uint32_t r, uint32_t u, uint32_t d) {
        return (v.x < -0.5f ? l : 0) | (v.x > 0.5f ? r : 0) | (v.y > 0.5f ? u : 0) | (v.y < -0.5f ? d : 0);
    }

    uint16_t clampRaw(float v) { return v < 0 ? 0 : v > 4095 ? 4095 : (uint16_t) v; }

    // Works out the touch calibration from two known points and inverts it
    void toRaw(VPADChan chan, int x, int y, VPADTouchData &out) {
        VPADTouchData a = {1000, 1000, 1, VPAD_VALID}, b = {3000, 3000, 1, VPAD_VALID}, ca = {}, cb = {};
        VPADGetTPCalibratedPointEx(chan, VPAD_TP_1280X720, &ca, &a);
        VPADGetTPCalibratedPointEx(chan, VPAD_TP_1280X720, &cb, &b);
        float dx = (float) cb.x - (float) ca.x, dy = (float) cb.y - (float) ca.y;
        out.x        = dx != 0 ? clampRaw(1000.f + ((float) x - ca.x) * 2000.f / dx) : clampRaw(x * 3.2f);
        out.y        = dy != 0 ? clampRaw(1000.f + ((float) y - ca.y) * 2000.f / dy) : clampRaw(4095.f - y * 5.69f);
        out.touched  = 1;
        out.validity = VPAD_VALID;
    }
} // namespace

void inputPress(uint32_t mask, uint32_t ms) {
    Injected in;
    in.buttons = mask;
    in.until   = deadline(ms);
    publish(in);
}

void inputStick(Stick stick, float x, float y, uint32_t ms) {
    Injected in;
    if (stick == Stick::Left) {
        in.left    = {x, y};
        in.useLeft = true;
        in.buttons = stickBits(in.left, VPAD_STICK_L_EMULATION_LEFT, VPAD_STICK_L_EMULATION_RIGHT, VPAD_STICK_L_EMULATION_UP, VPAD_STICK_L_EMULATION_DOWN);
    } else {
        in.right    = {x, y};
        in.useRight = true;
        in.buttons  = stickBits(in.right, VPAD_STICK_R_EMULATION_LEFT, VPAD_STICK_R_EMULATION_RIGHT, VPAD_STICK_R_EMULATION_UP, VPAD_STICK_R_EMULATION_DOWN);
    }
    in.until = deadline(ms);
    publish(in);
}

void inputTouch(int x, int y, uint32_t ms) {
    Injected in;
    in.touch  = true;
    in.touchX = x;
    in.touchY = y;
    in.until  = deadline(ms);
    publish(in);
}

void inputRelease() { publish(Injected{}); }

bool inputActive() {
    Injected in;
    return snapshot(in) && in.until > OSGetTime();
}

uint32_t inputReads() { return sReads; }
int gamepadBattery() { return sBattery; }

void inputAsk() {
    sQuestion     = sQuestion + 1;
    sConfirmsSeen = sConfirms;
}

bool inputConfirmed() {
    uint32_t n    = sConfirms;
    bool answered = n != sConfirmsSeen;
    sConfirmsSeen = n;
    return answered;
}

DECL_FUNCTION(int32_t, VPADRead, VPADChan chan, VPADStatus *buffers, uint32_t count, VPADReadError *outError) {
    VPADReadError error = VPAD_READ_UNINITIALIZED;
    int32_t result      = real_VPADRead(chan, buffers, count, &error);

    if (chan == VPAD_CHAN_0 && buffers && count > 0) {
        if (error == VPAD_READ_SUCCESS) {
            sBattery = buffers[0].battery;
            watchConfirm(buffers[0].hold); // before adding anything from the PC
        }

        Injected in;
        bool active      = snapshot(in) && in.until > OSGetTime();
        uint32_t buttons = active ? in.buttons : 0;

        // With the GamePad off, a reading is made up so the console can still be controlled
        if (error == VPAD_READ_INVALID_CONTROLLER && (active || sPreviousButtons)) {
            memset(&buffers[0], 0, sizeof(VPADStatus));
            error  = VPAD_READ_SUCCESS;
            result = 1;
        }

        if (error == VPAD_READ_SUCCESS) {
            sReads             = sReads + 1;
            uint32_t physical  = buffers[0].hold;
            uint32_t pressed   = buttons & ~sPreviousButtons & ~physical;
            uint32_t released  = sPreviousButtons & ~buttons & ~physical;
            buffers[0].trigger |= pressed;
            buffers[0].release |= released;
            sPreviousButtons = buttons;

            if (active) {
                int32_t n = result > 0 && result <= (int32_t) count ? result : 1;
                for (int32_t i = 0; i < n; i++) {
                    buffers[i].hold |= buttons;
                    if (in.useLeft) buffers[i].leftStick = in.left;
                    if (in.useRight) buffers[i].rightStick = in.right;
                }
                if (in.touch) {
                    VPADTouchData raw;
                    toRaw(chan, in.touchX, in.touchY, raw);
                    for (int32_t i = 0; i < n; i++) {
                        buffers[i].tpNormal = buffers[i].tpFiltered1 = buffers[i].tpFiltered2 = raw;
                    }
                }
            }
        }
    }

    if (outError) *outError = error;
    return result;
}
WUPS_MUST_REPLACE(VPADRead, WUPS_LOADER_LIBRARY_VPAD, VPADRead);
