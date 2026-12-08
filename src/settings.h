// EEPROM layout shared by all modules. Every EEPROM.begin() must use
// EEPROM_SIZE: a commit writes back only that many bytes, so a smaller size
// would wipe whatever lives past it.
#pragma once
#include <stddef.h>

constexpr size_t EEPROM_SIZE = 256;
constexpr int EE_WIFI = 0;  // net.cpp, 104 bytes
