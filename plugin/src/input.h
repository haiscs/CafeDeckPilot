#pragma once
#include <cstdint>

enum class Stick { Left, Right };

// They add input to the next GamePad readings for ms milliseconds.
void inputPress(uint32_t mask, uint32_t ms);
void inputStick(Stick stick, float x, float y, uint32_t ms);
// GamePad screen coordinates in 1280x720
void inputTouch(int x, int y, uint32_t ms);
void inputRelease();
bool inputActive();
// How many times the game has read the GamePad: tells whether the command could arrive
uint32_t inputReads();
int gamepadBattery();
// L, R and + held for a second and a half on the GamePad itself: the way to say yes on the console. Buttons sent by the
// PC do not count, so nobody can answer from far away. True once for each time it happened since the last call
bool inputConfirmed();
// Only what happens from now on is an answer, not something that was already being held
void inputAsk();
