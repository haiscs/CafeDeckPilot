// Read-only explorer. On purpose, there is no function that writes, deletes or changes permissions.
#pragma once
#include "session.h"

Response filesList(const std::string &path, volatile bool &stop);
Response filesStat(const std::string &path);
Response filesRead(const std::string &path, uint32_t offset, uint32_t size);
