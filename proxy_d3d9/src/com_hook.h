// Hooks one method of a COM object (IDirect3D9, IDirect3DDevice9): MinHook where it can, as everywhere else. A graphics
// layer that is not x64 code cannot be hooked that way: on ARM devices the container's own DXVK is ARM64, MinHook answers
// MH_ERROR_UNSUPPORTED_FUNCTION and NCP had no overlay, no menus and no plugin callbacks there (seen on an Android phone,
// 2026-12-26). Then the entry in the object's method table is changed instead: no code is touched, and the emulator takes
// calls across as it does for every other one.
#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdio>
#include "../third_party/minhook/include/MinHook.h"

#ifndef NCP_COM_HOOK_TEST_ONLY_TABLE // the offline test sets this to 1
#define NCP_COM_HOOK_TEST_ONLY_TABLE 0
#endif

// Is the code at this address ARM? (ARM64, or the mixed kind that calls itself x64 but carries the hybrid metadata.) Asked
// of the whole module and first: some ARM code reads as valid x64, and MinHook would write over it.
inline bool IsArmCode(const void* at)
{
    HMODULE module = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const char*>(at), &module) || !module) return false;
    const auto* base = reinterpret_cast<const unsigned char*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return true;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG];
    if (!dir.VirtualAddress) return false;
    const auto* config = reinterpret_cast<const IMAGE_LOAD_CONFIG_DIRECTORY64*>(base + dir.VirtualAddress);
    return config->Size >= offsetof(IMAGE_LOAD_CONFIG_DIRECTORY64, CHPEMetadataPointer) + sizeof(config->CHPEMetadataPointer) && config->CHPEMetadataPointer != 0;
}

// Has this object still to be hooked although its class was? Windows' own Direct3D gives every device a table of its own, so
// with the table way a new device starts without our hooks. Never true where MinHook did it: that holds for all of them.
inline bool ComMethodLeftOut(void* object, int index, void* detour)
{
    void* target = (*reinterpret_cast<void***>(object))[index];
    return target != detour && (NCP_COM_HOOK_TEST_ONLY_TABLE || IsArmCode(target));
}

template <typename F>
MH_STATUS HookComMethod(void* object, int index, void* detour, F** original, const char* name, void (*log)(const char*))
{
    void** entry = *reinterpret_cast<void***>(object) + index;
    void* target = *entry;
    if (target == detour) return MH_ERROR_ALREADY_CREATED; // by the table, earlier: hooking that would be hooking ourselves
    MH_STATUS s = NCP_COM_HOOK_TEST_ONLY_TABLE || IsArmCode(target) ? MH_ERROR_UNSUPPORTED_FUNCTION : MH_CreateHook(target, detour, reinterpret_cast<void**>(original));
    if (s == MH_OK) s = MH_EnableHook(target);
    const char* how = "";
    if (s == MH_ERROR_UNSUPPORTED_FUNCTION || s == MH_ERROR_MEMORY_ALLOC) {
        DWORD was = 0;
        if (VirtualProtect(entry, sizeof(void*), PAGE_READWRITE, &was)) {
            *original = reinterpret_cast<F*>(target); // before the entry changes: another thread may call at once
            MemoryBarrier();
            InterlockedExchangePointer(entry, detour);
            VirtualProtect(entry, sizeof(void*), was, &was);
            s = MH_OK;
            how = " (through the method table: this graphics layer is not x64 code)";
        } else {
            how = " (and the method table cannot be written)";
        }
    }
    char line[220];
    sprintf_s(line, "[com-hook] %s @ %p = %d%s", name, target, static_cast<int>(s), how);
    log(line);
    return s;
}
