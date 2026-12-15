// glyph_editor -- dev-only F2/F3 drag calibration tool for controller-glyph positions, moved out of the core
// mod (2026-12-15) into dev_plugins/ -- see dev_plugins/README.md for why. Covers both halves of the original
// editor: menu-item glyph icons (kManualGlyphPositions) and gameplay-hint nudges (Interact/ReadyUp/Reload/
// Mantle/Qte). Everything the core mod used to compute itself (which item is focused, where a hint is about to
// draw, the existing calibrated position) is now read through Core API v5; everything interactive (drag math,
// hit-testing, the on-screen handles, F2/F3, file export) lives here instead.
//
// F2 toggles editing on/off. While on, the currently focused menu item's glyph (if any) gets two draggable
// handles (icon, text); every known gameplay-hint slot that is drawing this frame gets the same. F3 writes
// everything touched this session to exported_glyph_positions.txt next to the DLL, in two ready-to-paste
// blocks (one per editor half), same format and workflow the core mod's own version used.
//
// Build: dev_plugins\glyph_editor\build.bat (x64 Developer Command Prompt). Copy glyph_editor.dll to
// <game>\plugins\ and set [Plugins] Enabled=1 (UNSECURED MODE). Never ship this.

#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

static const MW3NCP_PluginAPI* g_api;
static const MW3NCP_CoreAPI* g_core;

static int g_editOn;
static int g_f2Held, g_f3Held;
static int g_mouseLeftHeld;

// ---- Menu-item editor state -------------------------------------------------------------------------------

typedef struct {
    int used;
    char groupName[64];
    int depth;
    int maxIndexSeen;
    float iconX[32], iconY[32];
    float textX[32], textY[32];
    int captured[32], textCaptured[32];
} MenuGroup;
#define MAX_MENU_GROUPS 24
static MenuGroup g_menuGroups[MAX_MENU_GROUPS];
static int g_draggingMenuGroup = -1, g_draggingMenuIndex = -1, g_draggingMenuIsText = 0;

static MenuGroup* FindOrCreateMenuGroup(const char* groupName, int depth)
{
    int i;
    for (i = 0; i < MAX_MENU_GROUPS; ++i) {
        if (g_menuGroups[i].used && g_menuGroups[i].depth == depth && _stricmp(g_menuGroups[i].groupName, groupName) == 0)
            return &g_menuGroups[i];
    }
    for (i = 0; i < MAX_MENU_GROUPS; ++i) {
        if (!g_menuGroups[i].used) {
            memset(&g_menuGroups[i], 0, sizeof(g_menuGroups[i]));
            g_menuGroups[i].used = 1;
            strncpy_s(g_menuGroups[i].groupName, sizeof(g_menuGroups[i].groupName), groupName, _TRUNCATE);
            g_menuGroups[i].depth = depth;
            return &g_menuGroups[i];
        }
    }
    return NULL;
}

// ---- Gameplay-hint editor state ---------------------------------------------------------------------------

static const char* const kHintSlots[] = { "Interact", "ReadyUp", "Reload", "Mantle", "Qte" };
static const char* const kHintRoles[] = { "Default", "Condensed" };
#define HINT_SLOT_COUNT 5
#define HINT_ROLE_COUNT 2
static int g_draggingHintSlot = -1, g_draggingHintRole = -1, g_draggingHintIsIcon = 0;
static int g_hintTouchedThisSession[HINT_SLOT_COUNT][HINT_ROLE_COUNT];

// ---- Shared helpers ----------------------------------------------------------------------------------------

static void DesignSpaceFromClient(int clientX, int clientY, int width, int height, float* outX, float* outY)
{
    *outX = (width > 0) ? (float)clientX * (1920.0f / (float)width) : (float)clientX;
    *outY = (height > 0) ? (float)clientY * (1080.0f / (float)height) : (float)clientY;
}

static void DrawHandleBox(IDirect3DDevice9* dev, float x, float y, float radius, int dragging, int widthPx,
                           int heightPx)
{
    DWORD color = dragging ? 0x9000FF00u : 0x90FFA000u;
    float scaleX = widthPx > 0 ? (float)widthPx / 1920.0f : 1.0f;
    float scaleY = heightPx > 0 ? (float)heightPx / 1080.0f : 1.0f;
    float x0 = (x - radius) * scaleX, y0 = (y - radius) * scaleY;
    float x1 = (x + radius) * scaleX, y1 = (y + radius) * scaleY;
    float quad[4][5] = {
        { x0, y0, 0.0f, 1.0f, 0 }, { x1, y0, 0.0f, 1.0f, 0 },
        { x0, y1, 0.0f, 1.0f, 0 }, { x1, y1, 0.0f, 1.0f, 0 },
    };
    DWORD cv = color;
    memcpy(&quad[0][4], &cv, sizeof(cv));
    memcpy(&quad[1][4], &cv, sizeof(cv));
    memcpy(&quad[2][4], &cv, sizeof(cv));
    memcpy(&quad[3][4], &cv, sizeof(cv));
    IDirect3DDevice9_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    IDirect3DDevice9_SetTexture(dev, 0, NULL);
    IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
}

static void ExportToFile(void)
{
    char exeDir[MAX_PATH];
    char outPath[MAX_PATH];
    FILE* f = NULL;
    int i, s, r, exported = 0;
    GetModuleFileNameA(NULL, exeDir, sizeof(exeDir));
    {
        char* lastSlash = strrchr(exeDir, '\\');
        if (lastSlash) *lastSlash = '\0';
    }
    sprintf_s(outPath, sizeof(outPath), "%s\\exported_glyph_positions.txt", exeDir);
    if (fopen_s(&f, outPath, "w") != 0 || !f) {
        g_api->Log("[glyph_editor] failed to open exported_glyph_positions.txt for writing");
        return;
    }
    fprintf(f, "// ---- Menu-item glyph positions (F2/F3, same session) ----\n");
    for (i = 0; i < MAX_MENU_GROUPS; ++i) {
        MenuGroup* g = &g_menuGroups[i];
        int idx;
        if (!g->used) continue;
        for (idx = 0; idx <= g->maxIndexSeen; ++idx) {
            if (!g->captured[idx]) continue;
            fprintf(f, "// %s (depth %d) index %d: icon=(%.1ff, %.1ff)\n", g->groupName, g->depth, idx,
                    g->iconX[idx], g->iconY[idx]);
            ++exported;
        }
    }
    if (exported == 0) fprintf(f, "// (nothing dragged yet this session)\n");

    fprintf(f, "\n// ---- Gameplay hint icon/text nudges (F2/F3, same session) ----\n");
    exported = 0;
    for (s = 0; s < HINT_SLOT_COUNT; ++s) {
        for (r = 0; r < HINT_ROLE_COUNT; ++r) {
            float tnx, tny, inx, iny;
            if (!g_hintTouchedThisSession[s][r]) continue;
            if (!g_core->GetGameplayHintNudge(kHintSlots[s], kHintRoles[r], &tnx, &tny, &inx, &iny)) continue;
            fprintf(f, "// %s + %s: textNudge=(%.1ff, %.1ff) iconNudge=(%.1ff, %.1ff)\n", kHintSlots[s],
                    kHintRoles[r], tnx, tny, inx, iny);
            ++exported;
        }
    }
    if (exported == 0) fprintf(f, "// (nothing dragged yet this session)\n");
    fclose(f);

    {
        char msg[128];
        sprintf_s(msg, sizeof(msg), "[glyph_editor] exported to exported_glyph_positions.txt");
        g_api->Log(msg);
        g_core->ShowToast("Exported to exported_glyph_positions.txt", 3000);
    }
}

static void TickMenuItemEditor(IDirect3DDevice9* dev, float mouseDesignX, float mouseDesignY, int clickEdge,
                                int widthPx, int heightPx)
{
    char groupName[64];
    int depth = 0, index = 0, siblingCount = 0;
    MenuGroup* group;
    float iconX, iconY, textX, textY;
    const float kHitRadius = 32.0f;

    if (!g_core->GetFocusedGlyphHint(groupName, sizeof(groupName), &depth, &index, &siblingCount)) return;
    if (index < 0 || index >= 32) return;
    group = FindOrCreateMenuGroup(groupName, depth);
    if (!group) return;
    if (index > group->maxIndexSeen) group->maxIndexSeen = index;

    if (!group->captured[index]) {
        float seedX = 960.0f, seedY = 400.0f;
        g_core->GetManualGlyphPosition(groupName, depth, index, siblingCount, &seedX, &seedY);
        group->iconX[index] = seedX;
        group->iconY[index] = seedY;
        group->captured[index] = 1;
    }
    if (!group->textCaptured[index]) {
        group->textX[index] = group->iconX[index];
        group->textY[index] = group->iconY[index] - 40.0f;
        group->textCaptured[index] = 1;
    }
    iconX = group->iconX[index]; iconY = group->iconY[index];
    textX = group->textX[index]; textY = group->textY[index];

    if (!g_mouseLeftHeld) { g_draggingMenuGroup = -1; g_draggingMenuIndex = -1; }
    {
        int isDraggingIcon = (g_draggingMenuGroup == (int)(group - g_menuGroups) && g_draggingMenuIndex == index &&
                               !g_draggingMenuIsText);
        int isDraggingText = (g_draggingMenuGroup == (int)(group - g_menuGroups) && g_draggingMenuIndex == index &&
                               g_draggingMenuIsText);
        if (clickEdge && g_draggingMenuIndex < 0) {
            float idx2 = (mouseDesignX - iconX) * (mouseDesignX - iconX) + (mouseDesignY - iconY) * (mouseDesignY - iconY);
            float tdx2 = (mouseDesignX - textX) * (mouseDesignX - textX) + (mouseDesignY - textY) * (mouseDesignY - textY);
            if (idx2 <= kHitRadius * kHitRadius) {
                g_draggingMenuGroup = (int)(group - g_menuGroups); g_draggingMenuIndex = index; g_draggingMenuIsText = 0;
                isDraggingIcon = 1;
            } else if (tdx2 <= kHitRadius * kHitRadius) {
                g_draggingMenuGroup = (int)(group - g_menuGroups); g_draggingMenuIndex = index; g_draggingMenuIsText = 1;
                isDraggingText = 1;
            }
        }
        if (isDraggingIcon && g_mouseLeftHeld) {
            group->iconX[index] = mouseDesignX; group->iconY[index] = mouseDesignY;
            iconX = mouseDesignX; iconY = mouseDesignY;
        }
        if (isDraggingText && g_mouseLeftHeld) {
            group->textX[index] = mouseDesignX; group->textY[index] = mouseDesignY;
            textX = mouseDesignX; textY = mouseDesignY;
        }
        DrawHandleBox(dev, iconX, iconY, kHitRadius, isDraggingIcon, widthPx, heightPx);
        DrawHandleBox(dev, textX, textY, kHitRadius, isDraggingText, widthPx, heightPx);
    }
}

static void TickOneGameplayHint(IDirect3DDevice9* dev, int slot, int role, float mouseDesignX, float mouseDesignY,
                                 int clickEdge, int widthPx, int heightPx)
{
    float textX, textY, iconX, iconY;
    const float kHitRadius = 32.0f;
    int slotKey = slot * HINT_ROLE_COUNT + role;

    if (!g_core->GetGameplayHintDrawPosition(kHintSlots[slot], kHintRoles[role], &textX, &textY, &iconX, &iconY))
        return;

    if (!g_mouseLeftHeld) { g_draggingHintSlot = -1; g_draggingHintRole = -1; }
    {
        int isDraggingText = (g_draggingHintSlot == slot && g_draggingHintRole == role && !g_draggingHintIsIcon);
        int isDraggingIcon = (g_draggingHintSlot == slot && g_draggingHintRole == role && g_draggingHintIsIcon);
        float tnx = 0, tny = 0, inx = 0, iny = 0;
        int haveNudge = g_core->GetGameplayHintNudge(kHintSlots[slot], kHintRoles[role], &tnx, &tny, &inx, &iny);

        if (clickEdge && g_draggingHintSlot < 0) {
            float tdx2 = (mouseDesignX - textX) * (mouseDesignX - textX) + (mouseDesignY - textY) * (mouseDesignY - textY);
            float idx2 = (mouseDesignX - iconX) * (mouseDesignX - iconX) + (mouseDesignY - iconY) * (mouseDesignY - iconY);
            if (tdx2 <= kHitRadius * kHitRadius) {
                g_draggingHintSlot = slot; g_draggingHintRole = role; g_draggingHintIsIcon = 0;
                isDraggingText = 1;
            } else if (idx2 <= kHitRadius * kHitRadius) {
                g_draggingHintSlot = slot; g_draggingHintRole = role; g_draggingHintIsIcon = 1;
                isDraggingIcon = 1;
            }
        }
        if ((isDraggingText || isDraggingIcon) && g_mouseLeftHeld && haveNudge) {
            // Nudge is additive on top of the UN-nudged base, which this draw position already has baked in from
            // last frame's nudge -- back it out first so the new nudge is computed from the real base, not from
            // an already-offset position (base = current - old nudge).
            float baseTextX = textX - tnx, baseTextY = textY - tny;
            float baseIconX = iconX - inx, baseIconY = iconY - iny;
            if (isDraggingText) { tnx = mouseDesignX - baseTextX; tny = mouseDesignY - baseTextY; textX = mouseDesignX; textY = mouseDesignY; }
            if (isDraggingIcon) { inx = mouseDesignX - baseIconX; iny = mouseDesignY - baseIconY; iconX = mouseDesignX; iconY = mouseDesignY; }
            g_core->SetGameplayHintNudge(kHintSlots[slot], kHintRoles[role], tnx, tny, inx, iny);
            g_hintTouchedThisSession[slot][role] = 1;
        }
        DrawHandleBox(dev, textX, textY, kHitRadius, isDraggingText, widthPx, heightPx);
        DrawHandleBox(dev, iconX, iconY, kHitRadius, isDraggingIcon, widthPx, heightPx);
        (void)slotKey;
    }
}

static void OnFrame(void* device)
{
    IDirect3DDevice9* dev = (IDirect3DDevice9*)device;
    int f2Down, f3Down;
    MW3NCP_UiMouse mouse;
    float mouseDesignX = 0.0f, mouseDesignY = 0.0f;
    int clickEdge = 0;
    int s, r;

    f2Down = (GetAsyncKeyState(VK_F2) & 0x8000) != 0;
    if (f2Down && !g_f2Held) {
        g_editOn = !g_editOn;
        g_core->SetSwallowMouseClicks(g_editOn ? 1 : 0);
        g_core->ShowToast(g_editOn ? "Glyph editor ON (F3 to export)" : "Glyph editor off", 2000);
    }
    g_f2Held = f2Down;
    if (!g_editOn) return;
    g_core->SetSwallowMouseClicks(1); // renew every frame -- lapses after 1s without a call

    f3Down = (GetAsyncKeyState(VK_F3) & 0x8000) != 0;
    if (f3Down && !g_f3Held) ExportToFile();
    g_f3Held = f3Down;

    if (g_core->GetUiMouse(&mouse)) {
        DesignSpaceFromClient(mouse.x, mouse.y, mouse.width, mouse.height, &mouseDesignX, &mouseDesignY);
        clickEdge = mouse.leftDown && !g_mouseLeftHeld;
        g_mouseLeftHeld = mouse.leftDown;
        TickMenuItemEditor(dev, mouseDesignX, mouseDesignY, clickEdge, mouse.width, mouse.height);
        for (s = 0; s < HINT_SLOT_COUNT; ++s)
            for (r = 0; r < HINT_ROLE_COUNT; ++r)
                TickOneGameplayHint(dev, s, r, mouseDesignX, mouseDesignY, clickEdge, mouse.width, mouse.height);
    } else {
        g_mouseLeftHeld = 0;
    }
}

__declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 5) {
        api->Log("[glyph_editor] needs NCP core API v5 or newer -- not loaded");
        return 0;
    }
    g_core->AddFrameCallback(&OnFrame);
    g_core->ShowToast("glyph_editor loaded (dev plugin) -- F2 toggles the editor, F3 exports", 4000);
    return 1;
}

__declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    g_core->RemoveFrameCallback(&OnFrame);
    if (g_editOn) g_core->SetSwallowMouseClicks(0);
}
