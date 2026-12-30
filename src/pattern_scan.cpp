#include "pattern_scan.h"

#include <cstring>

void* FindUniquePatternInTextSection(
    HMODULE module,
    const uint8_t* pattern,
    const char* mask,
    size_t& outMatchCount
) {
    outMatchCount = 0;
    if (!module || !pattern || !mask) {
        return nullptr;
    }

    const size_t patLen = strlen(mask);
    if (patLen == 0) {
        return nullptr;
    }

    auto* base = reinterpret_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return nullptr;
    }

    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return nullptr;
    }

    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        char secName[IMAGE_SIZEOF_SHORT_NAME + 1] = {};
        memcpy(secName, section->Name, IMAGE_SIZEOF_SHORT_NAME);
        if (strcmp(secName, ".text") != 0) {
            continue;
        }

        const size_t scanSize = section->Misc.VirtualSize ? section->Misc.VirtualSize : section->SizeOfRawData;
        if (scanSize < patLen) {
            return nullptr;
        }

        uint8_t* start = base + section->VirtualAddress;
        uint8_t* uniqueMatch = nullptr;

        for (size_t offset = 0; offset <= scanSize - patLen; ++offset) {
            bool matched = true;
            for (size_t j = 0; j < patLen; ++j) {
                if (mask[j] == 'x' && start[offset + j] != pattern[j]) {
                    matched = false;
                    break;
                }
            }

            if (matched) {
                ++outMatchCount;
                if (outMatchCount == 1) {
                    uniqueMatch = start + offset;
                } else {
                    return nullptr;
                }
            }
        }

        return (outMatchCount == 1) ? uniqueMatch : nullptr;
    }

    return nullptr;
}
