#pragma once
#include "session.h"

// Blocks until the image (JPEG) is ready or time runs out. Only called from the server thread.
Response captureScreen(bool gamepad, int quality);
void captureOnAppStart();
