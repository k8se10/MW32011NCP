// vi_emotes.ini, next to the DLL. Every setting is also in the plugin menu or the rebind buttons there.
#pragma once
#include <algorithm>
#include "mw3ncp_ui_protocol.h"
#include "plugin_ini.h"

inline const char kIniDefaults[] =
    "; VI Emotes for Modern Warfare 3. Changes apply while the game runs. All of this is also in the plugin menu (F8).\n"
    "[Controls]\n"
    "; Windows virtual-key codes: 66 = B, 89 = Y, 82 = R\n"
    "WheelKey=66\nSyncKey=89\nResetKey=82\n"
    "; Controller button that opens the wheel: 32 = Back/View, 4 = D-pad left\n"
    "PadButton=32\n"
    "; 1 = LT and RT turn the wheel's pages, 0 = LB and RB\n"
    "PadTriggersTurnPages=0\n"
    "; Tapping the wheel button stops the emote or repeats the last one\n"
    "QuickTap=0\n"
    "[Emotes]\n"
    "; The extra Fortnite emotes, a separate download of 3.4 GB with the props (3.6 GB installed)\n"
    "ExtraEmotes=0\n"
    "; The things the extra emotes hold or ride (1 GB of that download). 0 = leave them out\n"
    "Props=1\n"
    "; Miku Miku Beam fires a real beam. BeamDamage is its damage per second to enemies and objects, 0 to 1000 (0 = none)\n"
    "BeamEffect=1\nBeamDamage=300\n"
    "; Separate hits the beam lands on each target every tenth of a second, each doing the full damage step, 1 to 10\n"
    "BeamHits=3\n"
    "; Moving, jumping or firing stops the emote (walking emotes keep going while you walk forward)\n"
    "MovementCancels=1\n"
    "; Keep facing the same way while you turn the camera\n"
    "LockRotation=1\n"
    "; Inches\n"
    "CameraDistance=110\n"
    "SlowMotionWheel=0\n"
    "ShowStatus=0\n"
    "[Music]\n"
    "Enabled=1\n"
    "; Percent, 0 to 200\n"
    "Volume=100\n"
    "; Party music comes from the dancers, is muffled by walls and echoes in rooms\n"
    "Spatial=1\n"
    "WheelSounds=1\n"
    "[Party]\n"
    "; Characters join in without pressing the party key\n"
    "AutoJoin=0\n"
    "; Metres\n"
    "Radius=500\n"
    "MaxDancers=500\n"
    "[Coop]\n"
    "; Share emotes and parties with a co-op partner who also has this plugin\n"
    "Share=1\n";

// label: its name in the plugin menu, null when the menu handles it another way.
struct Setting {
    const char *section, *key, *label;
    int type, fallback, minimum, maximum, step;
    volatile int value; // written by the render thread, read by the game's
};
enum {
    WheelKey, SyncKey, ResetKey, PadButton, PadTriggers, QuickTap, ExtraEmotes, Props, BeamEffect, BeamDamage, BeamHits, MoveCancels, LockRotation, CamDistance, SlowWheel,
    ShowStatus, MusicOn, Volume, Spatial, UiSounds, AutoJoin, Radius, MaxDancers, CoopShare, kSettingCount
};
inline Setting g_set[kSettingCount] = {
    { "Controls", "WheelKey", nullptr, 0, 'B', 1, 254, 1 },
    { "Controls", "SyncKey", nullptr, 0, 'Y', 1, 254, 1 },
    { "Controls", "ResetKey", nullptr, 0, 'R', 1, 254, 1 },
    { "Controls", "PadButton", nullptr, 0, 0x20, 1, 0xFFFF, 1 },
    { "Controls", "PadTriggersTurnPages", "Turn pages with LT and RT", MW3NCP_UI_TOGGLE, 0, 0, 1, 1 },
    { "Controls", "QuickTap", "Tap to stop or repeat", MW3NCP_UI_TOGGLE, 0, 0, 1, 1 },
    { "Emotes", "ExtraEmotes", "Extra emotes (3.4 GB download)", MW3NCP_UI_TOGGLE, 0, 0, 1, 1 },
    { "Emotes", "Props", "Props for the extra emotes", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
    { "Emotes", "BeamEffect", "Miku Miku Beam effect", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
    { "Emotes", "BeamDamage", "Miku Miku Beam damage per second", MW3NCP_UI_SLIDER, 300, 0, 1000, 50 },
    { "Emotes", "BeamHits", "Miku Miku Beam hits per tick", MW3NCP_UI_SLIDER, 3, 1, 10, 1 },
    { "Emotes", "MovementCancels", "Movement cancels the emote", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
    { "Emotes", "LockRotation", "Keep facing the same way", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
    { "Emotes", "CameraDistance", "Camera distance", MW3NCP_UI_SLIDER, 110, 60, 250, 10 },
    { "Emotes", "SlowMotionWheel", "Slow motion while choosing", MW3NCP_UI_TOGGLE, 0, 0, 1, 1 },
    { "Emotes", "ShowStatus", "Show what is playing", MW3NCP_UI_TOGGLE, 0, 0, 1, 1 },
    { "Music", "Enabled", "Emote music", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
    { "Music", "Volume", "Music volume", MW3NCP_UI_SLIDER, 100, 0, 200, 25 },
    { "Music", "Spatial", "3D party music", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
    { "Music", "WheelSounds", "Wheel sounds", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
    { "Party", "AutoJoin", "Others join automatically", MW3NCP_UI_TOGGLE, 0, 0, 1, 1 },
    { "Party", "Radius", "Party radius (metres)", MW3NCP_UI_SLIDER, 500, 10, 500, 10 },
    { "Party", "MaxDancers", "Most dancers", MW3NCP_UI_SLIDER, 500, 10, 500, 10 },
    { "Coop", "Share", "Share with a co-op partner who has NCP", MW3NCP_UI_TOGGLE, 1, 0, 1, 1 },
};
inline fx::Ini g_ini;

inline int Get(int s) { return g_set[s].value; }
inline int Clamped(const Setting& s, int v) { return std::max(s.minimum, std::min(s.maximum, v)); }
inline void LoadSettings()
{
    for (Setting& s : g_set) s.value = Clamped(s, g_ini.Get(s.section, s.key, s.fallback));
}
inline void Save(int i, int value)
{
    g_set[i].value = Clamped(g_set[i], value);
    g_ini.Set(g_set[i].section, g_set[i].key, g_set[i].value);
}
