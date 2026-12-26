// On-screen messages, and questions that only somebody at the console can answer.
#pragma once
#include "i18n.h"
#include <string>

// False if it could not be shown
bool screenSay(const std::string &text, float seconds = 4);

enum class Answer { Yes, No, NotShown };
// Waits up to a minute for L, R and + to be held on the GamePad. The buttons that the PC sends do not count.
Answer screenAsk(Msg question, volatile bool &stop);
