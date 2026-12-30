#include "iat_hook.h"

#include <cstdint>
#include <cstring>

bool HookModuleIAT(
    HMODULE module,
    const char* targetDll,
    const char* targetFunc,
    void* hookFunc,
    void** outOriginal
) {
    if (!module || !targetDll || !targetFunc || !hookFunc) {
        return false;
    }

    auto* base = reinterpret_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return false;
    }

    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return false;
    }

    const IMAGE_DATA_DIRECTORY& impDir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (impDir.VirtualAddress == 0 || impDir.Size == 0) {
        return false;
    }

    auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
    for (; desc->Name != 0; ++desc) {
        const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(dllName, targetDll) != 0) {
            continue;
        }

        if (desc->FirstThunk == 0) {
            return false;
        }

        const uintptr_t oftRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
        auto* origThunk = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + oftRva);
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);

        for (; origThunk->u1.AddressOfData != 0; ++origThunk, ++iatThunk) {
            if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) {
                continue;
            }

            auto* ibn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + origThunk->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(ibn->Name), targetFunc) != 0) {
                continue;
            }

            DWORD oldProtect = 0;
            if (!VirtualProtect(&iatThunk->u1.Function, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
                return false;
            }

            if (outOriginal) {
                *outOriginal = reinterpret_cast<void*>(iatThunk->u1.Function);
            }
            iatThunk->u1.Function = reinterpret_cast<ULONG_PTR>(hookFunc);

            DWORD dummy = 0;
            VirtualProtect(&iatThunk->u1.Function, sizeof(void*), oldProtect, &dummy);
            return true;
        }
    }

    return false;
}
