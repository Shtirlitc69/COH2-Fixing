#pragma once

#include <cstddef>
#include <cstdint>
#include <windows.h>

// Searches the `.text` section of `module` for `pattern` using `mask` ('x' = exact, '?' = wildcard).
// Returns the matching address ONLY when exactly one match is found (outMatchCount == 1).
void* FindUniquePatternInTextSection(
    HMODULE module,
    const uint8_t* pattern,
    const char* mask,
    size_t& outMatchCount
);
