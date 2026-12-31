// The second copy of the game on one PC (second_copy.h): its save, and a window that always believes it is in front.
//
// The save: the engine has the name of its save folder once in the whole program ("players2"), and everything it reads or
// writes there goes by that name. For the guest it becomes "ncpguest", a copy of the main save made at the start and deleted
// at the end, as the consoles do for a second player. The main save is never opened for writing by this copy.
//
// The window: the way Nucleus Co-op does it for other games, only from inside. The game asks Windows which window is in
// front, and hears when it no longer is; it gets the answer it wants, and does not hear the rest. The mouse belongs to the
// copy whose window really is in front: behind it, this one neither moves it nor holds it.
#include "second_copy.h"

#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "second_copy_files.h"

void LogFromController(const char* msg);

namespace {

SecondCopy::GuestSave g_save;
HWND (*g_window)() = nullptr;

HWND(WINAPI* g_realGetForegroundWindow)() = nullptr;
HWND(WINAPI* g_realGetActiveWindow)() = nullptr;
HWND(WINAPI* g_realGetFocus)() = nullptr;
SHORT(WINAPI* g_realGetAsyncKeyState)(int) = nullptr;
// Asks for the keys of the whole PC, whoever they are meant for: while another window is really in front, not for this copy.
SHORT WINAPI Hook_GetAsyncKeyState(int key) { return SecondCopy::MouseIsOurs() ? g_realGetAsyncKeyState(key) : 0; }
HWND WINAPI Hook_GetForegroundWindow() { HWND w = g_window(); return w ? w : g_realGetForegroundWindow(); }
HWND WINAPI Hook_GetActiveWindow() { HWND w = g_window(); return w ? w : g_realGetActiveWindow(); }
HWND WINAPI Hook_GetFocus() { HWND w = g_window(); return w ? w : g_realGetFocus(); }

// The one place in the program's data where the folder's name stands, or null.
char* FindSavesName()
{
    auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    const size_t n = strlen(SecondCopy::kSaves);
    char* found = nullptr;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
        if (memcmp(s->Name, ".rdata", 6) != 0) continue;
        char* p = reinterpret_cast<char*>(base + s->VirtualAddress);
        for (size_t k = 1; k + n < s->Misc.VirtualSize; ++k) {
            if (p[k] != 'p' || p[k - 1] != 0 || memcmp(p + k, SecondCopy::kSaves, n + 1) != 0) continue;
            if (found) return nullptr; // which one?
            found = p + k;
        }
    }
    return found;
}

} // namespace

bool SecondCopy::BeginGuest(const char** why)
{
    char* name = FindSavesName();
    DWORD old = 0;
    if (!name || !VirtualProtect(name, strlen(kSaves), PAGE_READWRITE, &old)) {
        *why = "The game's save folder could not be set aside for the guest.";
        return false;
    }
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::filesystem::path game = std::filesystem::path(exe).parent_path();
    const std::string folder = GuestFolder(Number());
    const bool ok = g_save.Begin(game, why, folder);
    if (ok) WriteSettings(game / folder / "config.cfg", WindowSettings(GetCommandLineA()));
    if (ok) memcpy(name, folder.c_str(), strlen(kSaves));
    VirtualProtect(name, strlen(kSaves), old, &old);
    if (ok) LogFromController("[second-copy] a guest on a copy of the main save (a folder of its own, deleted when this copy closes)");
    return ok;
}

void SecondCopy::EndGuest() { g_save.End(); }

bool SecondCopy::MouseIsOurs()
{
    if (!IsSecond()) return true;
    if (IsSmall() || !g_window) return false; // nobody sits at it; or it has no window yet
    const HWND w = g_window();
    return w && (g_realGetForegroundWindow ? g_realGetForegroundWindow() : GetForegroundWindow()) == w;
}

void SecondCopy::InstallAlwaysInFront(HWND (*gameWindow)())
{
    if (!IsSecond() || g_window) return;
    g_window = gameWindow;
    HMODULE user32 = GetModuleHandleA("user32.dll");
    const struct { const char* name; void* ours; void** real; } hooks[] = {
        { "GetForegroundWindow", reinterpret_cast<void*>(&Hook_GetForegroundWindow), reinterpret_cast<void**>(&g_realGetForegroundWindow) },
        { "GetActiveWindow", reinterpret_cast<void*>(&Hook_GetActiveWindow), reinterpret_cast<void**>(&g_realGetActiveWindow) },
        { "GetFocus", reinterpret_cast<void*>(&Hook_GetFocus), reinterpret_cast<void**>(&g_realGetFocus) },
        { "GetAsyncKeyState", reinterpret_cast<void*>(&Hook_GetAsyncKeyState), reinterpret_cast<void**>(&g_realGetAsyncKeyState) },
    };
    for (const auto& h : hooks) {
        void* target = user32 ? reinterpret_cast<void*>(GetProcAddress(user32, h.name)) : nullptr;
        const bool ok = target && MH_CreateHook(target, h.ours, h.real) == MH_OK && MH_EnableHook(target) == MH_OK;
        char line[120];
        sprintf_s(line, "[second-copy] %s: %s", h.name, ok ? "answered for this copy" : "could not be hooked");
        LogFromController(line);
    }
}
