// based on
// https://github.com/atomic14/diy-esp32-epub-reader/blob/2c2f57fdd7e2a788d14a0bcb26b9e845a47aac42/lib/Epub/RubbishHtmlParser/htmlEntities.cpp

#pragma once
#include <cstdint>
#include <string>

// Lookup a single HTML entity (including & and ;) and return its UTF-8 value
// Returns nullptr if entity is not found
const char* lookupHtmlEntity(const char* entity, size_t len);

// The character that the number of a reference ("&#151;") stands for: the number itself, but for 128 to 159.
uint32_t characterOfNumber(uint32_t number);
