// Log file with a size limit. Independent from the Wii U: the simulator tests this same code.
#pragma once
#include <cstddef>
#include <string>

struct LogFile {
    std::string path, oldPath;
    size_t maxSize;
    // Opens, writes and closes for every line: if the console freezes, everything before it is already on the SD card
    bool append(const std::string &line) const;
    // Last bytes, starting at a complete line
    std::string tail(size_t bytes) const;
};
