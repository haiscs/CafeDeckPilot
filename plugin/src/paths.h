// Explorer paths: /slc/..., /mlc/..., /usb/... Independent from the Wii U, so it can be tested on the PC.
#pragma once
#include <string>

struct FilePath {
    std::string volume; // "mlc"; empty at the root
    std::string rest;   // "/usr/title"; empty at the root of the drive
};

// Decodes %XX and normalizes. Rejects "..", "." and names that could point to another file on FAT.
bool parsePath(const std::string &encoded, FilePath &out);
// Accounts, keys and certificates: they can be listed but not read, because the connection is not encrypted
bool isSecret(const FilePath &p);
