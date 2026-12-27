// A plugin's own INI file, next to its DLL: written with defaults when missing, re-read when it is edited.
#pragma once
#include <windows.h>
#include <stdio.h>
#include <string.h>

namespace fx {

class Ini {
public:
    // name without extension; `defaults` is the whole file written when there is none.
    void Open(const char* name, const char* defaults)
    {
        HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&Anchor), &self);
        GetModuleFileNameA(self, path_, MAX_PATH);
        char* slash = strrchr(path_, '\\');
        if (slash) slash[1] = 0;
        strcat_s(path_, name);
        strcat_s(path_, ".ini");
        if (GetFileAttributesA(path_) == INVALID_FILE_ATTRIBUTES) {
            FILE* f = nullptr;
            if (fopen_s(&f, path_, "w") == 0 && f) {
                fputs(defaults, f);
                fclose(f);
            }
        }
        Changed();
    }

    int Get(const char* section, const char* key, int fallback) const
    {
        return static_cast<int>(GetPrivateProfileIntA(section, key, fallback, path_));
    }

    void Set(const char* section, const char* key, int value)
    {
        char text[16];
        sprintf_s(text, sizeof(text), "%d", value);
        WritePrivateProfileStringA(section, key, text, path_);
    }

    // True once after the file's write time moves (and on the first call).
    bool Changed()
    {
        WIN32_FILE_ATTRIBUTE_DATA data = {};
        if (!GetFileAttributesExA(path_, GetFileExInfoStandard, &data)) return false;
        if (CompareFileTime(&data.ftLastWriteTime, &stamp_) == 0) return false;
        stamp_ = data.ftLastWriteTime;
        return true;
    }

private:
    static void Anchor() {}
    char path_[MAX_PATH] = {};
    FILETIME stamp_ = {};
};

} // namespace fx
