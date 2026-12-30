// vi_emotes -- the VI Emotes wheel for Modern Warfare 3 (single player: Campaign, Spec Ops, Survival).
//
// A port of VI Emotes (github.com/skicarver522/VI-Emotes, MIT, see LICENSE-VI-Emotes.txt): hold B, or Back/View on a
// controller, for a wheel of emotes with music, dance while walking, and make everyone nearby dance along.
//
// The emotes are not part of this plugin or of NCP. The player downloads the latest VI Emotes release from the wheel,
// or puts its zip (or its unpacked "scripts" folder) in <game>\plugins\vi_emotes\. See media.hpp and README.md.
//
// Threads: this file runs on the render thread (input, wheel, menu) and only posts commands. emote.hpp runs on the
// game's client-frame thread and owns the emote. game.hpp's pose hook runs on the engine's animation workers.
#define NOMINMAX
#include "fx_common.h"
#include "emote.hpp"
#include "wheel_draw.hpp"

namespace {

using emote::Cmd;
using emote::Post;
using emote::RealTime;
using emote::Toast;

const MW3NCP_PluginAPI* g_api;
const MW3NCP_CoreAPI* g_core;

constexpr int kSlots = 8;
constexpr double kHoldOpen = 0.18;
constexpr int kModalTag = 0x56494D45, kExtraModalTag = 0x56494D46, kPropsModalTag = 0x56494D47;
constexpr WORD kPadLeft = 0x4, kPadRight = 0x8, kPadLB = 0x100, kPadRB = 0x200, kPadB = 0x2000, kPadX = 0x4000, kPadY = 0x8000;

std::vector<media::Emote> g_list;
int g_lastMediaState = -1;
bool g_extraOn = false; // what g_list was made for
bool g_propsAsked = false;
fx::Frame g_frame;
double g_nextIniCheck = 0;

bool g_open = false, g_holding = false, g_cancelled = false;
double g_holdSince = 0, g_graceUntil = 0, g_closedAt = 0;
int g_page = 0, g_slot = -1;

int g_rebind = 0; // 1 key, 2 controller button
double g_rebindArm = 0, g_rebindUntil = 0;

bool g_keys[256];
WORD g_padBefore = 0, g_padIgnored = 0; // ignored: held since before the wheel opened
bool g_triggerBefore[2];
float g_mouseX = 0, g_mouseY = 0; // from the wheel's centre
bool g_mouseKnown = false, g_mouseMoved = false;

// ---- Small helpers ---------------------------------------------------------------------------------------------------

bool KeyHit(int vk) { return fx::KeyPressed(g_api, vk, g_keys[vk & 255]); }
void ForgetKeys() { for (int k = 1; k < 255; ++k) KeyHit(k); } // what is down now is not a new press
bool Focused() { return GetForegroundWindow() == static_cast<HWND>(g_api->GetGameWindow()); }

void Sound(const wchar_t* name)
{
    if (!Get(UiSounds) || emote::g_eventLevel) return;
    std::lock_guard<std::mutex> l(emote::g_audioLock);
    emote::g_audio.Sound(name, 0.5f);
}

std::string KeyName(int vk)
{
    if (vk == VK_MBUTTON) return "Middle mouse";
    if (vk == VK_XBUTTON1) return "Mouse 4";
    if (vk == VK_XBUTTON2) return "Mouse 5";
    char name[40] = "";
    const UINT scan = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC_EX);
    GetKeyNameTextA(static_cast<LONG>((scan & 0xFF) << 16 | ((scan & 0xFF00) ? 1 << 24 : 0)), name, sizeof(name));
    return name[0] ? name : "Key " + std::to_string(vk);
}

const char* PadName(int bit)
{
    static const struct { int bit; const char* name; } names[] = {
        { 0x1, "D-pad up" }, { 0x2, "D-pad down" }, { 0x4, "D-pad left" }, { 0x8, "D-pad right" }, { 0x10, "Start" },
        { 0x20, "Back" }, { 0x40, "Left stick" }, { 0x80, "Right stick" }, { 0x100, "LB" }, { 0x200, "RB" },
        { 0x1000, "A" }, { 0x2000, "B" }, { 0x4000, "X" }, { 0x8000, "Y" },
    };
    for (const auto& n : names) if (n.bit == bit) return n.name;
    return "Button";
}

int Pages() { return std::max(1, (static_cast<int>(g_list.size()) + kSlots - 1) / kSlots); }
const media::Emote* Slot(int slot)
{
    const int i = g_page * kSlots + slot;
    return slot >= 0 && i < static_cast<int>(g_list.size()) ? &g_list[i] : nullptr;
}
void SelectSlot(int slot)
{
    if (slot == g_slot || (slot >= 0 && !Slot(slot))) return;
    g_slot = slot;
    if (slot >= 0) Sound(L"nav.wav");
}
// x right, y up.
int SlotAt(float x, float y)
{
    return (static_cast<int>(lroundf(atan2f(x, y) / 6.2831853f * kSlots)) + kSlots) % kSlots;
}
void TurnPage(int by)
{
    g_page = (g_page + by + Pages()) % Pages();
    if (!Slot(g_slot)) g_slot = -1;
    Sound(L"nav.wav");
}
// Among the extra emotes, the page where the next or previous letter starts.
char LetterOf(int i) { return i >= 0 && i < static_cast<int>(g_list.size()) && g_list[i].extra ? media::Letter(g_list[i]) : 0; }
void JumpLetter(int by)
{
    const int total = static_cast<int>(g_list.size());
    if (!total || !g_list.back().extra) return;
    int page = -1, last = 0;
    for (int i = 0; i < total; ++i) {
        if (i && LetterOf(i) == LetterOf(i - 1)) continue;
        last = i / kSlots;
        if (by > 0 ? last > g_page && page < 0 : last < g_page) page = last;
    }
    if (page < 0) page = by > 0 ? 0 : last;
    TurnPage(page - g_page);
}

// ---- Getting the emotes ----------------------------------------------------------------------------------------------

void AskForEmotes()
{
    g_core->ModalShow(kModalTag,
        "\x03" "EMOTES: STANDARD PACK\n\nNo emotes are installed yet. There are two packs. This is the standard one: over 150 emotes with their music.\n\n"
        "Download: 600 MB. Installed: 600 MB.\n\n"
        "Enter / A: yes, download it (you are asked about the large pack next)\n"
        "Esc / B: not now\n\n"
        "It comes from the VI Emotes project on GitHub, not from NCP. You can also put its zip in the game's plugins\\vi_emotes folder and restart.", MW3NCP_MODAL_CANCELABLE);
}

void AskForExtra()
{
    g_core->ModalShow(kExtraModalTag,
        "\x03" "EMOTES: LARGE PACK\n\nDo you want the large pack too? More than 1,100 more emotes, with the things they hold.\n\n"
        "Download: 3.4 GB. Installed: 3.6 GB (5.5 GB of free space is needed while it downloads).\n\n"
        "Enter / A: yes, download it too. You can play on, and it goes on by itself the next time you start the game.\n"
        "Esc / B: no thanks\n\n"
        "It is a fan-made release by CheesyPoofs346 on GitHub, not part of NCP or of VI Emotes itself.", MW3NCP_MODAL_CANCELABLE);
}

void AskForProps()
{
    g_core->ModalShow(kPropsModalTag,
        "\x03" "EMOTE PROPS\n\nThe extra emotes can now hold and ride things: instruments, vehicles, drinks and more.\n\n"
        "Enter / A: download them from GitHub. 1 GB to download and 1.4 GB installed.\n"
        "Esc / B: leave them out. They can be turned on later in the plugin menu (F8).\n\n"
        "They are part of the same fan-made release by CheesyPoofs346.", MW3NCP_MODAL_CANCELABLE);
}

// A no to the large pack is kept for a week, so the wheel does not ask every time it is opened.
bool MayAskForExtra()
{
    if (g_extraOn || media::HaveExtra() || (media::Wanted() & media::kWantExtra) || emote::g_eventLevel) return false;
    return static_cast<unsigned>(time(nullptr)) - GetPrivateProfileIntW(L"Emotes", L"LargeAsked", 0, media::StateFile().c_str()) > 7u * 24 * 3600;
}
void AskedForExtra() { WritePrivateProfileStringW(L"Emotes", L"LargeAsked", std::to_wstring(static_cast<unsigned>(time(nullptr))).c_str(), media::StateFile().c_str()); }

// Fetches what is wanted, one pack after the other. After a failure it tries again in a minute.
void FetchTick(double now)
{
    static double next = 0, after = 0;
    media::g_hold = emote::g_eventLevel && g_core->GetMapState() == 2;
    if (now < next || media::g_state == media::kWorking) return;
    next = now + 2;
    static int before = media::kIdle;
    if (const int s = media::g_state; s != before) { before = s; after = s == media::kFailed ? now + 60 : 0; }
    if (now < after) return;
    int want = media::Wanted();
    if (!want) return;
    if ((want & media::kWantStandard) && media::HaveStandard()) media::SetWanted(want &= ~media::kWantStandard);
    if ((want & media::kWantExtra) && media::detail::ExtraComplete()) media::SetWanted(want &= ~media::kWantExtra);
    if (want & media::kWantExtra) { if (!Get(ExtraEmotes)) Save(ExtraEmotes, 1); g_extraOn = true; }
    if (want) { before = media::kWorking; media::StartDownload(!(want & media::kWantStandard)); }
}

void MediaTick()
{
    FetchTick(RealTime());
    media::detail::g_wantProps = Get(Props) != 0;
    const int propsChoice = g_core->ModalTakeChoice(kPropsModalTag);
    if (propsChoice == MW3NCP_MODAL_CHOICE_CONFIRMED) media::StartDownload(true);
    if (propsChoice == MW3NCP_MODAL_CHOICE_CANCELLED) Save(Props, 0);
    const bool wantProps = Get(Props) && Get(ExtraEmotes) && media::g_state != media::kWorking;
    if (wantProps && !g_propsAsked && media::HaveExtra() && !media::detail::ExtraComplete() && !(media::Wanted() & media::kWantExtra)) AskForProps();
    if (wantProps || !Get(Props)) g_propsAsked = wantProps;
    if (g_core->ModalTakeChoice(kModalTag) == MW3NCP_MODAL_CHOICE_CONFIRMED) {
        media::SetWanted(media::Wanted() | media::kWantStandard);
        if (!media::HaveExtra()) AskForExtra();
    }
    const int extraChoice = g_core->ModalTakeChoice(kExtraModalTag);
    if (extraChoice == MW3NCP_MODAL_CHOICE_CONFIRMED) media::SetWanted(media::Wanted() | media::kWantExtra);
    if (extraChoice == MW3NCP_MODAL_CHOICE_CANCELLED) { Save(ExtraEmotes, 0); AskedForExtra(); }
    const bool extraOn = Get(ExtraEmotes) != 0;
    if (extraOn != g_extraOn && media::g_state != media::kWorking) {
        g_extraOn = extraOn;
        g_lastMediaState = -1; // read the list again
        if (extraOn && !media::HaveExtra()) AskForExtra();
    }
    const int state = media::g_state;
    if (state == g_lastMediaState) return;
    if (state == media::kDone || g_lastMediaState == -1) {
        g_list = media::LoadCatalog(g_extraOn);
        g_page = 0;
        g_slot = -1;
        if (const int left = media::g_unreadable; left > 0) {
            char s[160];
            sprintf_s(s, "VI Emotes: %d emotes need a newer version of MW32011NCP and are left out", left);
            g_api->Log((std::string("[vi_emotes] ") + s).c_str());
            g_core->ShowToast(s, 7000);
        }
    }
    if (state == media::kWorking) Toast("VI Emotes: getting the emotes...");
    if (state == media::kDone && g_lastMediaState != -1) Toast("VI Emotes: " + std::to_string(g_list.size()) + " emotes ready. Hold " + KeyName(Get(WheelKey)) + ".");
    if (state == media::kFailed && g_lastMediaState != -1) g_core->ShowToast(media::g_message, 6000);
    g_lastMediaState = state;
}

// ---- Input -----------------------------------------------------------------------------------------------------------

void Open(WORD pad)
{
    if (g_list.empty()) {
        g_cancelled = true;
        if (media::g_state == media::kWorking) Toast("The emotes are still on their way");
        else AskForEmotes();
        return;
    }
    if (media::g_state != media::kWorking && MayAskForExtra()) { // only the standard pack is here
        g_cancelled = true;
        AskedForExtra();
        AskForExtra();
        return;
    }
    g_open = true;
    g_slot = -1;
    g_padIgnored = pad;
    g_triggerBefore[0] = g_triggerBefore[1] = true;
    g_mouseKnown = g_mouseMoved = false;
    ForgetKeys();
    emote::g_wantSlow = Get(SlowWheel) != 0;
    Sound(L"open.wav");
}

void Close()
{
    if (!g_open) return;
    g_open = false;
    emote::g_wantSlow = false;
    g_closedAt = RealTime();
    g_graceUntil = g_closedAt + 0.2; // the release must not reach the game as a press
}

void RebindTick(double now, WORD pad)
{
    if (now < g_rebindArm) { ForgetKeys(); return; }
    std::string result;
    if (now > g_rebindUntil || KeyHit(VK_ESCAPE)) result = "Nothing changed";
    else {
        const int target = g_rebind == 1 ? WheelKey : PadButton;
        int hit = KeyHit(VK_BACK) ? g_set[target].fallback : 0;
        if (g_rebind == 1)
            for (int k = VK_MBUTTON; k < 255 && !hit; ++k) {
                if (k == VK_SHIFT || k == VK_CONTROL || k == VK_MENU) continue; // their left and right keys follow
                if (KeyHit(k)) hit = k;
            }
        else if (!hit) {
            hit = pad & ~g_padBefore;
            hit &= -hit; // one button
        }
        if (!hit) return;
        Save(target, hit);
        result = std::string("The wheel opens with ") + (g_rebind == 1 ? KeyName(hit) : PadName(hit));
    }
    g_rebind = 0;
    g_graceUntil = now + 0.35;
    Toast(result);
}

void WheelInput(const MW3NCP_ControllerState& cs, WORD pad, float w, float h, float scale)
{
    MW3NCP_UiMouse m = {};
    if (g_core->GetUiMouse(&m) && m.width > 0 && m.height > 0) {
        const float x = m.x * w / m.width - w / 2, y = m.y * h / m.height - h / 2;
        const bool changed = g_mouseKnown && (x != g_mouseX || y != g_mouseY);
        g_mouseMoved |= changed;
        g_mouseKnown = true;
        g_mouseX = x;
        g_mouseY = y;
        if (changed) SelectSlot(hypotf(x, y) > 70 * scale ? SlotAt(x, -y) : -1);
        if (m.wheel) TurnPage(m.wheel < 0 ? 1 : -1);
    }
    for (int i = 0; i < kSlots; ++i) if (KeyHit('1' + i)) SelectSlot(i);
    if (KeyHit('0')) SelectSlot(-1);

    const WORD hit = pad & ~g_padBefore & ~g_padIgnored;
    g_padIgnored &= pad;
    const bool trigger[2] = { cs.leftTrigger > 100, cs.rightTrigger > 100 };
    const bool byTrigger = Get(PadTriggers) != 0;
    const bool comma = KeyHit(VK_OEM_COMMA), up = KeyHit(VK_PRIOR), period = KeyHit(VK_OEM_PERIOD), down = KeyHit(VK_NEXT);
    if (comma || up || (byTrigger ? trigger[0] && !g_triggerBefore[0] : (hit & kPadLB) != 0)) TurnPage(-1);
    if (period || down || (byTrigger ? trigger[1] && !g_triggerBefore[1] : (hit & kPadRB) != 0)) TurnPage(1);
    if (KeyHit(VK_LEFT) || (hit & kPadLeft)) JumpLetter(-1);
    if (KeyHit(VK_RIGHT) || (hit & kPadRight)) JumpLetter(1);
    g_triggerBefore[0] = trigger[0];
    g_triggerBefore[1] = trigger[1];
    if (hypotf(cs.rightX, cs.rightY) > 0.6f) SelectSlot(SlotAt(cs.rightX, cs.rightY));

    if (KeyHit(Get(SyncKey)) || (hit & kPadY)) Post(Cmd::Sync);
    if (KeyHit(Get(ResetKey)) || (hit & kPadX)) Post(Cmd::Reset);
    if (KeyHit(VK_ESCAPE) || (hit & kPadB)) { g_cancelled = true; Close(); }
}

void InputTick(double now, const MW3NCP_ControllerState& cs, WORD pad, float w, float h, float scale)
{
    // The controller's button is the scoreboard until there are emotes here: this plugin comes with NCP, and who does not
    // want it should not notice it. The key and the plugin menu always lead to the download.
    static bool installed = false;
    static double looked = -10;
    if (!installed && now - looked > 2) { looked = now; installed = media::Exists(media::Data() + L"\\poses"); }
    const bool down = Focused() && ((GetAsyncKeyState(Get(WheelKey)) & 0x8000) || (installed && (pad & Get(PadButton))));
    if (down) {
        if (!g_holding) {
            if (now < g_graceUntil) return;
            g_holding = true;
            g_holdSince = now;
            g_cancelled = false;
        }
        if (!g_open && !g_cancelled && now - g_holdSince >= kHoldOpen) Open(pad);
        if (g_open) WheelInput(cs, pad, w, h, scale);
    } else if (g_holding) {
        g_holding = false;
        if (g_open) {
            Close();
            if (const media::Emote* e = Slot(g_slot)) { Post(Cmd::Play, *e); Sound(L"play.wav"); }
        } else if (!g_cancelled && Get(QuickTap)) Post(Cmd::Again);
    }
    if (!g_holding && !g_list.empty() && KeyHit(Get(SyncKey))) Post(Cmd::Sync);
}

// ---- Drawing ---------------------------------------------------------------------------------------------------------

void DrawWheel(IDirect3DDevice9* dev, float w, float h, float scale)
{
    using namespace draw;
    const float cx = w / 2, cy = h / 2, size = 512 * scale;
    const std::wstring dir = media::Data() + L"\\rdr\\";
    const auto px = [scale](float p) { return std::max(10, static_cast<int>(p * scale)); };
    Quad(dev, nullptr, 0, 0, w, h, 0x40000000);
    Centred(dev, Png(dev, dir + L"wheel_bg.png"), cx, cy, size, size, 0.96f);
    if (g_slot >= 0) Centred(dev, Png(dev, dir + L"wheel_sel" + std::to_wstring(g_slot) + L".png"), cx, cy, size, size, 1.0f);
    for (int i = 0; i < kSlots; ++i) {
        const media::Emote* e = Slot(i);
        if (!e) continue;
        const float a = i * 6.2831853f / kSlots, x = cx + sinf(a) * 178 * scale, y = cy - cosf(a) * 178 * scale;
        const float s = 104 * scale * (i == g_slot ? 1.12f : 1.0f);
        if (const Image* icon = Png(dev, media::EmoteFile(*e, L"icon.png"))) Centred(dev, icon, x, y, s, s, i == g_slot ? 1.0f : 0.72f);
        else Text(dev, e->label, x, y, px(13), 0xFFFFFFFF);
        if (e->move) Text(dev, "W", x + s * 0.36f, y + s * 0.36f, px(17), 0xFFFFD94D);
        if (e->experimental) Text(dev, "EXP", x, y - s * 0.46f, px(14), 0xFFFF7324);
        else if (e->isNew) Text(dev, "NEW", x, y - s * 0.46f, px(14), 0xFFFFD61F);
    }

    // The hub: the emote's name on one or two lines, shrunk if it is still too wide.
    const media::Emote* e = Slot(g_slot);
    const bool prop = e && e->experimental;
    std::string name = e ? e->label : "EMOTES";
    for (char& c : name) if (c >= 'a' && c <= 'z') c -= 32;
    const float most = 170 * scale;
    const int big = px(24);
    const auto line = [&](const std::string& s, float y) {
        const Image* i = TextImage(dev, s, big);
        Text(dev, s, cx, y, i && i->w > most ? std::max(9, static_cast<int>(big * most / i->w)) : big, 0xFFFFFFFF);
    };
    const Image* whole = TextImage(dev, name, big);
    const int middle = static_cast<int>(name.size()) / 2;
    int split = -1;
    if (whole && whole->w > most)
        for (int i = 1; i + 1 < static_cast<int>(name.size()); ++i)
            if (name[i] == ' ' && (split < 0 || abs(i - middle) < abs(split - middle))) split = i;
    if (split < 0) line(name, cy - 14 * scale);
    else {
        line(name.substr(0, split), cy - 27 * scale);
        line(name.substr(split + 1), cy - 3 * scale);
    }
    if (prop) Text(dev, "EXPERIMENTAL PROP", cx, cy + 18 * scale, px(12), 0xFFFF7324);
    char letter = 0;
    for (int i = 0; i < kSlots && !letter; ++i) letter = LetterOf(g_page * kSlots + i);
    Text(dev, "PAGE " + std::to_string(g_page + 1) + "/" + std::to_string(Pages()) + (letter ? std::string("   ") + letter : ""), cx, cy + (prop ? 34 : 24) * scale, px(15), 0xFFC8D0DC);

    const float under = cy + size / 2 + 12 * scale;
    MW3NCP_ControllerState cs;
    const bool pad = g_core->GetControllerState(&cs) != 0;
    const std::string choose = pad ? std::string("Right stick: choose    ") + (Get(PadTriggers) ? "LT / RT" : "LB / RB") + ": page    Release: play"
                                   : "Mouse or 1-8: choose    Scroll: page    Release: play";
    const bool letters = !g_list.empty() && g_list.back().extra;
    if (letters) Text(dev, pad ? "D-pad left / right: next letter" : "Left / Right: next letter", cx, under + 44 * scale, px(16), 0xFFC8D0DC);
    const std::string other = pad ? "Y: party    X: reset    B: cancel"
                                  : KeyName(Get(SyncKey)) + ": party    " + KeyName(Get(ResetKey)) + ": reset    Esc: cancel";
    Text(dev, choose, cx, under, px(16), 0xFFFFFFFF);
    Text(dev, other, cx, under + 22 * scale, px(16), 0xFFC8D0DC);
    if (g_mouseMoved) Quad(dev, nullptr, cx + g_mouseX - 3 * scale, cy + g_mouseY - 3 * scale, 6 * scale, 6 * scale, 0xFFFFFFFF);
}

std::string Status(bool inLevel)
{
    if (media::g_state == media::kWorking) {
        const int percent = media::g_percent;
        return percent > 0 && percent < 100 ? "VI Emotes: downloading " + std::to_string(percent) + "%" : "VI Emotes: unpacking or connecting...";
    }
    if (g_rebind == 1) return "Press a key for the emote wheel (Esc: cancel, Backspace: reset)";
    if (g_rebind == 2) return "Press a controller button for the emote wheel (Esc: cancel, Backspace: reset)";
    if (!Get(ShowStatus) || !inLevel || g_open) return "";
    std::lock_guard<std::mutex> l(emote::g_shared);
    std::string s = emote::g_statusEmote;
    if (emote::g_statusDancers) s += "   +" + std::to_string(emote::g_statusDancers) + " dancing";
    return s;
}

void OnFrame(void* device)
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(device);
    const double now = RealTime();
    if (now > g_nextIniCheck) {
        g_nextIniCheck = now + 0.5;
        if (g_ini.Changed()) LoadSettings();
    }
    MediaTick();
    propgpu::OnGpu(dev);

    const double sinceTick = now - emote::g_lastTick;
    const bool inLevel = sinceTick < 0.5, paused = g_core->IsGameplayPaused() != 0;
    {
        std::lock_guard<std::mutex> l(emote::g_audioLock);
        emote::g_audio.Pause(paused || !inLevel);
        emote::g_audio.Volume(emote::MusicVolume());
        if (!Get(MusicOn) || (!paused && sinceTick > 3.0)) emote::g_audio.Stop(); // turned off, or the level is gone
    }

    IDirect3DSurface9* target = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &target))) return;
    const bool ready = g_frame.Ensure(dev, target, false);
    target->Release();
    const float w = static_cast<float>(g_frame.width), h = static_cast<float>(g_frame.height);
    const float scale = std::min(w, h) * 0.62f / 512.0f;

    MW3NCP_ControllerState cs = {};
    if (!g_core->GetControllerState(&cs) || !Focused()) cs = {};
    const WORD pad = cs.buttons;
    if (g_rebind) RebindTick(now, pad);
    else if (!inLevel || paused || g_core->IsMenuActive()) {
        Close();
        g_holding = false;
    } else InputTick(now, cs, pad, w, h, scale);
    g_padBefore = pad;

    static bool captured = false; // the flag is shared by all plugins: only ever release our own
    const bool capture = g_open || g_rebind || now < g_graceUntil;
    if (capture || captured) g_core->SetUiCapture(capture);
    captured = capture;

    // Let go of the icons a while after the wheel closes.
    if (!g_open && g_closedAt && now - g_closedAt > 30.0) {
        draw::ReleaseAll();
        g_closedAt = 0;
    }

    const std::string status = Status(inLevel);
    if (!ready || (!g_open && status.empty())) return;
    g_frame.state->Capture();
    fx::Set2DStates(dev, g_frame.width, g_frame.height, true);
    draw::Begin(dev);
    draw::g_loadsLeft = 3;
    if (g_open) DrawWheel(dev, w, h, scale);
    if (!status.empty()) draw::Text(dev, status, w / 2, h * 0.80f, std::max(12, static_cast<int>(h / 54)), 0xFFFFFFFF);
    dev->SetTexture(0, nullptr);
    g_frame.state->Apply();
}

void OnDeviceReset(void*)
{
    beam::Release();
    draw::ReleaseAll();
    g_frame.Release();
}

// ---- The plugin menu (F8) --------------------------------------------------------------------------------------------

constexpr int kPerMenuPage = 25;

void Add(MW3NCP_UiSection& s, const std::string& key, const std::string& label, int type, int value = 0, int lo = 0, int hi = 1, int step = 1)
{
    if (s.count >= MW3NCP_UI_MAX_ITEMS) return;
    MW3NCP_UiItem& i = s.items[s.count++];
    strncpy_s(i.key, key.c_str(), _TRUNCATE);
    strncpy_s(i.label, label.c_str(), _TRUNCATE);
    i.type = type;
    i.value = value;
    i.minimum = lo;
    i.maximum = hi;
    i.step = step;
}

MW3NCP_UiSection Section(const std::string& title)
{
    MW3NCP_UiSection s = {};
    strcpy_s(s.plugin, "vi_emotes");
    strncpy_s(s.title, title.c_str(), _TRUNCATE);
    return s;
}

void OnQuery(const char*, const void*, unsigned int, const char*)
{
    MW3NCP_UiSection s = Section("VI Emotes");
    Add(s, "reset", "Stop everything", MW3NCP_UI_BUTTON);
    Add(s, "sync", "Party mode on/off", MW3NCP_UI_BUTTON);
    Add(s, "bindkey", "Wheel key: " + KeyName(Get(WheelKey)), MW3NCP_UI_BUTTON);
    Add(s, "bindpad", std::string("Wheel button: ") + PadName(Get(PadButton)), MW3NCP_UI_BUTTON);
    for (const Setting& x : g_set) if (x.label) Add(s, x.key, x.label, x.type, x.value, x.minimum, x.maximum, x.step);
    Add(s, "download", "Download the latest emotes (600 MB)", MW3NCP_UI_BUTTON);
    Add(s, "extra", "Download the extra emotes (3.4 GB)", MW3NCP_UI_BUTTON);
    Add(s, "import", "Import zips from plugins\\vi_emotes", MW3NCP_UI_BUTTON);
    g_core->PluginMessagePublish(MW3NCP_UI_SECTION, &s, sizeof(s));
    // Only the standard emotes: the menu has no room for pages and pages of the extra ones.
    const int total = static_cast<int>(std::count_if(g_list.begin(), g_list.end(), [](const media::Emote& e) { return !e.extra; }));
    for (int from = 0; from < total; from += kPerMenuPage) {
        const int to = std::min(from + kPerMenuPage, total);
        s = Section("Emotes " + std::to_string(from + 1) + "-" + std::to_string(to));
        for (int i = from; i < to; ++i) Add(s, "e" + std::to_string(i), g_list[i].label + (g_list[i].move ? " (W)" : ""), MW3NCP_UI_BUTTON);
        g_core->PluginMessagePublish(MW3NCP_UI_SECTION, &s, sizeof(s));
    }
}

void CloseMenu()
{
    const int close = 0;
    g_core->PluginMessagePublish(MW3NCP_UI_OPEN, &close, sizeof(close));
}
void StartRebind(int what)
{
    g_rebind = what;
    g_rebindArm = RealTime() + 0.35;
    g_rebindUntil = g_rebindArm + 8.0;
    CloseMenu();
}

void OnSet(const char*, const void* data, unsigned int size, const char*)
{
    MW3NCP_UiSet m;
    if (size != sizeof(m)) return;
    memcpy(&m, data, sizeof(m));
    m.plugin[sizeof(m.plugin) - 1] = m.key[sizeof(m.key) - 1] = 0;
    if (strcmp(m.plugin, "vi_emotes")) return;
    const std::string key = m.key;
    if (key == "reset") Post(Cmd::Reset);
    else if (key == "sync") Post(Cmd::Sync);
    else if (key == "bindkey") StartRebind(1);
    else if (key == "bindpad") StartRebind(2);
    else if (key == "download") media::StartDownload(false);
    else if (key == "extra") { if (!Get(ExtraEmotes)) Save(ExtraEmotes, 1); if (media::detail::ExtraComplete()) Toast("The extra emotes are installed"); else { g_extraOn = true; media::StartDownload(true); } }
    else if (key == "import") { if (!media::StartImport(true)) Toast("There is no zip in the plugins\\vi_emotes folder"); }
    else if (key.size() > 1 && key[0] == 'e' && key[1] >= '0' && key[1] <= '9') {
        const size_t i = strtoul(key.c_str() + 1, nullptr, 10);
        if (i < g_list.size()) { Post(Cmd::Play, g_list[i]); CloseMenu(); }
    } else
        for (int i = 0; i < kSettingCount; ++i) if (g_set[i].label && key == g_set[i].key) Save(i, m.value);
}

bool InstallHooks()
{
    game::Targets t;
    if (!game::Resolve(t)) return false;
    beam::Resolve(t.think);
    struct { void *target, *detour; void** original; } hooks[] = {
        { t.calcPose, reinterpret_cast<void*>(&game::Hook_CalcPose), reinterpret_cast<void**>(&game::o_CalcPose) },
        { t.calcView, reinterpret_cast<void*>(&emote::Hook_CalcView), reinterpret_cast<void**>(&game::o_CalcView) },
        { t.addViewmodel, reinterpret_cast<void*>(&emote::Hook_AddViewmodel), reinterpret_cast<void**>(&game::o_AddViewmodel) },
        { t.think, reinterpret_cast<void*>(&emote::Hook_Think), reinterpret_cast<void**>(&game::o_Think) },
        { t.animTime, reinterpret_cast<void*>(&emote::Hook_AnimTime), reinterpret_cast<void**>(&game::o_AnimTime) },
        { t.animMarks, reinterpret_cast<void*>(&emote::Hook_AnimMarks), reinterpret_cast<void**>(&game::o_AnimMarks) },
        { t.addPlayers, reinterpret_cast<void*>(&emote::Hook_AddPlayers), reinterpret_cast<void**>(&game::o_AddPlayers) }, // last: it starts emotes
    };
    for (auto& h : hooks)
        if (!g_api->InstallHook(h.target, h.detour, h.original)) {
            for (auto* u = hooks; u != &h; ++u) g_api->RemoveHook(u->target);
            return false;
        }
    return true;
}

} // namespace

extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = game::g_api = api;
    g_core = game::g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 4) { api->Log("[vi_emotes] needs a newer NCP: not loaded"); return 0; }
    if (g_core->GetGameExecutable() != MW3NCP_GAME_SP) { api->Log("[vi_emotes] single player only: not loaded"); return 0; }
    g_ini.Open("vi_emotes", kIniDefaults);
    LoadSettings();
    if (!propgpu::Resolve()) api->Log("[vi_emotes] props are not supported on this build of the game");
    if (!InstallHooks()) { api->Log("[vi_emotes] this build of the game is not supported: not loaded"); return 0; }
    CreateDirectoryW(media::Root().c_str(), nullptr);
    media::StartImport(false); // a zip the player added since last time
    g_core->AddPmoveTickListener(&emote::OnPmove);
    g_core->AddFrameCallback(&OnFrame);
    if (Get(BeamEffect)) g_core->RequestSceneAccess();
    g_core->AddScenePassCallback(&beam::OnScene);
    if (g_core->coreApiVersion >= 2) { const int draws = 1; g_core->SharedBlobSet("vi_emotes.beams", &draws, sizeof(draws)); } // friends' beams are drawn here: nobody else has to
    // NCP 7+: switch on the gun mask, so the beam stays off the first-person gun and hands.
    if (g_core->coreApiVersion >= 7) if (void* m = g_core->AcquireViewmodelMask()) static_cast<IUnknown*>(m)->Release();
    g_core->AddDeviceResetCallback(&OnDeviceReset);
    g_core->PluginMessageSubscribe(MW3NCP_UI_QUERY, &OnQuery);
    g_core->PluginMessageSubscribe(MW3NCP_UI_SET, &OnSet);
    api->Log("[vi_emotes] loaded");
    return 1;
}

extern "C" __declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    media::g_cancel = true;
    g_core->RemovePmoveTickListener(&emote::OnPmove);
    g_core->RemoveFrameCallback(&OnFrame);
    g_core->RemoveScenePassCallback(&beam::OnScene);
    g_core->RemoveDeviceResetCallback(&OnDeviceReset);
    g_core->PluginMessageUnsubscribe(MW3NCP_UI_QUERY, &OnQuery);
    g_core->PluginMessageUnsubscribe(MW3NCP_UI_SET, &OnSet);
}
