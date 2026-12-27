// The settings file as pages for the game's Options (native_settings_x64.cpp): which topics there are, what stands in a row,
// and what left and right do to a value. What there is comes from the file (settings_model.h). The table below only says how
// it is called in the menu, which page it is on and what its slider goes from and to; a key that is not in it still shows
// up, on the last page, under its own name.
#pragma once
#include <cstring>
#include "settings_model.h"

namespace native_settings {

using settings_model::Kind;
using settings_model::Row;

struct Topic { std::string title; std::vector<int> rows; };

// In the order of the menu. min < max: a slider, step: what one press does, unit: written behind the number.
struct Known { const char *page, *section, *key, *label; double min, max, step; const char* unit; };
inline const Known kKnown[] = {
    { "CONTROLLER", "Look", "SensitivityHorizontal", "LOOK SPEED LEFT/RIGHT", 50, 600, 10, "" },
    { "CONTROLLER", "Look", "SensitivityVertical", "LOOK SPEED UP/DOWN", 50, 600, 10, "" },
    { "CONTROLLER", "Look", "InvertLook", "INVERT LOOK", 0, 0, 0, "" },
    { "CONTROLLER", "Look", "AccelerationRampMs", "LOOK ACCELERATION", 0, 300, 10, " MS" },
    { "CONTROLLER", "Look", "AdsSlowdownStrength", "SLOWER WHILE ZOOMED IN", 0, 4, .05, "" },
    { "CONTROLLER", "Look", "AdsSlowdownBaseline", "LOOK SPEED WHILE AIMING", .1, 1.5, .05, "" },
    { "CONTROLLER", "Look", "AdsCloseRangeSlowdownStrength", "SLOWER WITH IRON SIGHTS", 0, 1, .05, "" },
    { "CONTROLLER", "Stance", "ProneHoldThresholdMs", "HOLD TO GO PRONE", 100, 1000, 20, " MS" },
    { "CONTROLLER", "Interact", "HoldThresholdMs", "HOLD TO USE OR PICK UP", 50, 1000, 20, " MS" },
    { "CONTROLLER", "Survival", "ReadyUpHoldThresholdMs", "HOLD TO READY UP", 100, 2000, 20, " MS" },
    { "CONTROLLER", "Movement", "AutoMantleEnabled", "CLIMB LEDGES BY SPRINTING", 0, 0, 0, "" },
    { "CONTROLLER", "Movement", "AutoMantleForwardConeDegrees", "CLIMBING: HOW STRAIGHT", 10, 180, 5, "" },
    { "CONTROLLER", "Movement", "AutoMantleMinStickMagnitude", "CLIMBING: HOW FAR PUSHED", .3, 1, .05, "" },
    { "CONTROLLER BUTTONS", "Bindings", "ButtonLayout", "BUTTON LAYOUT", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "Bindings", "StickLayout", "STICK LAYOUT", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "Bindings", "FlipTriggers", "SWAP TRIGGERS AND BUMPERS", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Fire", "FIRE", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Ads", "AIM", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Lethal", "LETHAL GRENADE", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Tactical", "TACTICAL GRENADE", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "ReloadUse", "RELOAD / USE", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "WeaponSwitch", "SWITCH WEAPON", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Jump", "JUMP / CLIMB", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "CrouchProne", "CROUCH / PRONE", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Sprint", "SPRINT / HOLD BREATH", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Melee", "MELEE", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Pause", "PAUSE", 0, 0, 0, "" },
    { "CONTROLLER BUTTONS", "CustomBinds", "Scoreboard", "SCOREBOARD", 0, 0, 0, "" },
    { "BUTTON ICONS", "Bindings", "GlyphStyleAuto", "ICONS OF THE CONNECTED PAD", 0, 0, 0, "" },
    { "BUTTON ICONS", "Bindings", "GlyphStyle", "ICONS", 0, 0, 0, "" },
    { "BUTTON ICONS", "Bindings", "EngineGlyphs", "ICONS INSIDE THE GAME'S TEXT", 0, 0, 0, "" },
    { "VIBRATION", "Vibration", "Enabled", "VIBRATION", 0, 0, 0, "" },
    { "VIBRATION", "Vibration", "FireIntensity", "FIRING: STRENGTH", 0, 1, .05, "" },
    { "VIBRATION", "Vibration", "FireDurationMs", "FIRING: LENGTH", 20, 500, 10, " MS" },
    { "VIBRATION", "Vibration", "DamageMaxIntensity", "BEING HIT: STRONGEST", 0, 1, .05, "" },
    { "VIBRATION", "Vibration", "DamagePerPoint", "BEING HIT: STRENGTH", 0, .5, .02, "" },
    { "VIBRATION", "Vibration", "DamageDurationMs", "BEING HIT: LENGTH", 20, 1000, 20, " MS" },
    { "GYRO (PLAYSTATION PADS)", "Gyro", "Enabled", "GYRO AIMING", 0, 0, 0, "" },
    { "GYRO (PLAYSTATION PADS)", "Gyro", "Sensitivity", "GYRO SPEED", .05, 2, .05, "" },
    { "GYRO (PLAYSTATION PADS)", "Gyro", "OnlyWhileAds", "ONLY WHILE AIMING", 0, 0, 0, "" },
    { "GYRO (PLAYSTATION PADS)", "Gyro", "InvertPitch", "INVERT UP/DOWN", 0, 0, 0, "" },
    { "GYRO (PLAYSTATION PADS)", "Gyro", "InvertYaw", "INVERT LEFT/RIGHT", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "GraphicsApi", "RENDERER", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "PreferredGpuName", "GRAPHICS CARD", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "StreamlineEnabled", "NVIDIA DLSS", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "DLSSModeX64", "DLSS QUALITY", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "InternalRenderScalePercent", "RENDER SCALE", 50, 300, 5, " %" },
    { "GRAPHICS", "Video", "FsrSharpenEnabled", "SHARPENING", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "FsrSharpenStrength", "SHARPENING STRENGTH", 0, 1, .05, "" },
    { "GRAPHICS", "Video", "ForceAnisotropicFiltering", "SHARP TEXTURES AT AN ANGLE", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "ForceHighQualityLighting", "HIGH QUALITY LIGHTING", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "ForceHighQualityShadows", "HIGH QUALITY SHADOWS", 0, 0, 0, "" },
    { "GRAPHICS", "Video", "SunShadowDetail", "SUN SHADOW DETAIL", 1, 4, .25, "X" },
    { "EFFECTS", "Video", "MotionBlurEnabled", "MOTION BLUR", 0, 0, 0, "" },
    { "EFFECTS", "Video", "MotionBlurStrength", "MOTION BLUR STRENGTH", 0, 2, .05, "" },
    { "EFFECTS", "Video", "MotionBlurCenterFalloff", "CLEAR IN THE MIDDLE", 0, 1, .05, "" },
    { "EFFECTS", "Video", "ModernizeSandstormFx", "NEW DUST AND SANDSTORMS", 0, 0, 0, "" },
    { "EFFECTS", "Video", "ReverbWetScale", "ECHO", 0, 1, .05, "" },
    { "TEXTURES", "Video", "TextureRenderRes", "AI TEXTURE UPSCALING", 0, 0, 0, "" },
    { "TEXTURES", "Video", "MaxUpscaledTextureSize", "LARGEST UPSCALED TEXTURE", 0, 0, 0, "" },
    { "TEXTURES", "Video", "CustomAssetOverrides", "OWN TEXTURES", 0, 0, 0, "" },
    { "TEXTURES", "Video", "MaxMemoryUsagePercentForProactiveFeatures", "MEMORY LIMIT FOR UPSCALING", 10, 99, 5, " %" },
    { "CURVED SURFACES", "Video", "CurvedSurfaces", "CURVED SURFACES", 0, 0, 0, "" },
    { "CURVED SURFACES", "Video", "CurvedSurfacesWorld", "THE WORLD AS WELL", 0, 0, 0, "" },
    { "CURVED SURFACES", "Video", "CurvedSurfacesStrength", "STRENGTH", 0, 1, .05, "" },
    { "CURVED SURFACES", "Video", "CurvedSurfacesMaxDetail", "DETAIL", 1, 16, 1, "" },
    { "CURVED SURFACES", "Video", "CurvedSurfacesFrameBudget", "LIMIT PER PICTURE (0: NONE)", 0, 2000, 50, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracing", "RAY TRACING", 0, 0, 0, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracingQuality", "QUALITY", 0, 0, 0, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracedAO", "CONTACT SHADOWS", 0, 0, 0, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracingAOStrength", "CONTACT SHADOWS: STRENGTH", 0, 100, 5, " %" },
    { "RAY TRACING (TEST)", "Video", "RayTracingAORadius", "CONTACT SHADOWS: REACH", 8, 200, 4, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracedGI", "BOUNCED LIGHT", 0, 0, 0, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracingGIStrength", "BOUNCED LIGHT: STRENGTH", 0, 300, 10, " %" },
    { "RAY TRACING (TEST)", "Video", "RayTracedSunShadows", "SUN SHADOWS", 0, 0, 0, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracedReflections", "REFLECTIONS", 0, 0, 0, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracingResolution", "RESOLUTION", 25, 100, 5, " %" },
    { "RAY TRACING (TEST)", "Video", "RayTracingRaysPerPixel", "RAYS PER PIXEL", 1, 8, 1, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracingMaxDistance", "HOW FAR RAYS GO", 100, 20000, 100, "" },
    { "RAY TRACING (TEST)", "Video", "RayTracingDenoiser", "SMOOTH OUT NOISE", 0, 0, 0, "" },
    { "PERFORMANCE", "Video", "FramePacingEnabled", "EVEN FRAME TIMES", 0, 0, 0, "" },
    { "PERFORMANCE", "Video", "WaitCoalescingEnabled", "SHORTER WAITS", 0, 0, 0, "" },
    { "PERFORMANCE", "Video", "IwdReadAccelEnabled", "FASTER FILE READING", 0, 0, 0, "" },
    { "PERFORMANCE", "Video", "LiveBlurStepCap", "BLUR STEPS IN GAME (0: ALL)", 0, 12, 1, "" },
    { "PERFORMANCE", "Video", "PauseBlurStepCap", "BLUR STEPS IN MENUS (0: ALL)", 0, 12, 1, "" },
    { "GENERAL", "General", "DisableControllerInput", "KEYBOARD AND MOUSE ONLY", 0, 0, 0, "" },
    { "GENERAL", "General", "CheckForUpdates", "LOOK FOR UPDATES", 0, 0, 0, "" },
    { "GENERAL", "General", "ModZones", "MAP AND LEVEL MODS", 0, 0, 0, "" },
    { "GENERAL", "Plugins", "Enabled", "PLUGINS FROM OTHERS", 0, 0, 0, "" },
    { "GENERAL", "Plugins", "EmotesEnabled", "EMOTE WHEEL", 0, 0, 0, "" },
    { "GENERAL", "Plugins", "NetcodeSecurityEnabled", "NETCODE SECURITY FIXES", 0, 0, 0, "" },
    { "GENERAL", "Firewall", "Mode", "CONNECTION FILTER", 0, 0, 0, "" },
};
constexpr const char* kLastPage = "ADVANCED";
inline int Place(const Row& r)
{
    for (size_t i = 0; i < sizeof(kKnown) / sizeof(kKnown[0]); ++i) if (r.key == kKnown[i].key && r.section == kKnown[i].section) return static_cast<int>(i);
    return -1;
}
inline bool IsBind(const Row& r) { return r.section == "CustomBinds"; }
// Whether it is a slider, and from where to where. A value somebody wrote into the file beyond the ends stretches it.
inline bool Slides(const Row& r, double& min, double& max, double& step)
{
    double v;
    const int k = Place(r);
    if (k < 0 || kKnown[k].min >= kKnown[k].max || !settings_model::ToNumber(r.cur, v)) return false;
    min = (std::min)(kKnown[k].min, v);
    max = (std::max)(kKnown[k].max, v);
    step = kKnown[k].step;
    return true;
}
// The nearest value a slider stops at, as it is written into the file
inline std::string Stop(const Row& r, double v)
{
    double min = 0, max = 0, step = 1;
    if (!Slides(r, min, max, step)) return r.cur;
    const double at = kKnown[Place(r)].min + std::round((v - kKnown[Place(r)].min) / step) * step;
    return settings_model::FmtNum(std::round((std::max)(min, (std::min)(max, at)) * 1000) / 1000);
}

inline std::string Upper(std::string s) { for (char& c : s) c = static_cast<char>(toupper(static_cast<unsigned char>(c))); return s; }

// "InternalRenderScalePercent" -> "INTERNAL RENDER SCALE PERCENT"
inline std::string Words(const std::string& key)
{
    std::string s;
    for (size_t i = 0; i < key.size(); ++i) {
        const bool up = isupper(static_cast<unsigned char>(key[i])) != 0;
        const bool afterLow = i && !isupper(static_cast<unsigned char>(key[i - 1]));
        const bool beforeLow = i + 1 < key.size() && islower(static_cast<unsigned char>(key[i + 1]));
        if (i && up && (afterLow || beforeLow)) s += ' ';
        s += key[i];
    }
    return Upper(s);
}
inline bool EndsWith(const std::string& s, const char* e) { const size_t n = strlen(e); return s.size() >= n && s.compare(s.size() - n, n, e) == 0; }

inline std::string Caption(const Row& r)
{
    if (const int k = Place(r); k >= 0) return kKnown[k].label;
    std::string s = r.key;
    if (EndsWith(s, "X64")) s.resize(s.size() - 3);
    if (s == "Enabled") return Words(r.section);
    if (EndsWith(s, "Enabled")) s.resize(s.size() - 7);
    // names that say nothing without their section
    return (r.section == "Interact" || r.section == "Firewall" ? Words(r.section) + " " : "") + Words(s);
}
inline std::string Shorter(std::string s, size_t most)
{
    if (s.size() <= most) return s;
    const size_t cut = s.rfind(' ', most - 3);
    s.resize(cut == std::string::npos || cut < most / 2 ? most - 3 : cut);
    while (!s.empty() && (s.back() == ' ' || s.back() == ',')) s.pop_back();
    return s + "...";
}
inline std::string Value(const Row& r)
{
    if (r.kind == Kind::Check) return r.cur == "1" ? "ON" : r.cur == "0" ? "OFF" : r.cur;
    if (r.kind == Kind::Combo)
        for (const auto& o : r.opts)
            if (settings_model::EqNoCase(o.first, r.cur)) {
                std::string label = settings_model::StripDefaultTag(o.second);
                const size_t aside = label.find(" (");
                if (aside != std::string::npos && aside > 1) label.resize(aside);
                return Upper(Shorter(label.empty() ? o.first : label, 20));
            }
    double min, max, step;
    if (Slides(r, min, max, step)) { double v = 0; settings_model::ToNumber(r.cur, v); return settings_model::FmtNum(v) + kKnown[Place(r)].unit; }
    return r.cur.empty() ? "DEFAULT" : Shorter(r.cur, 20);
}
// The comment from the settings file, without what only somebody who edits the file needs ("0 = off, 1 = on.")
inline std::string About(const Row& r)
{
    std::string s;
    for (size_t a = 0; a < r.help.size();) {
        size_t b = r.help.find(". ", a);
        b = b == std::string::npos ? r.help.size() : b + 1;
        std::string one = settings_model::Trim(r.help.substr(a, b - a));
        a = b + 1;
        if (r.kind == Kind::Check) {
            const std::string low = settings_model::Lower(one);
            size_t at = low.find("0 = off"), other = low.find("1 = on");
            if (at == std::string::npos || (other != std::string::npos && other < at)) at = other;
            if (at != std::string::npos && at < 3) continue;
            if (at != std::string::npos) { one.resize(at); while (!one.empty() && strchr(" ,(:;", one.back())) one.pop_back(); if (!one.empty() && one.back() != '.') one += '.'; }
        }
        for (size_t i; (i = one.find(" -- ")) != std::string::npos;) one.replace(i, 4, ": ");
        if (!one.empty()) s += (s.empty() ? "" : " ") + one;
    }
    if (!s.empty()) s[0] = static_cast<char>(toupper(static_cast<unsigned char>(s[0])));
    if (r.hasDef && settings_model::Lower(s).find("default") == std::string::npos) s += " Default " + r.defVal + ".";
    if (s.size() <= 660) return s;
    const size_t end = s.rfind(". ", 659); // whole sentences
    s.resize(end == std::string::npos || end < 200 ? 656 : end + 1);
    return end == std::string::npos || end < 200 ? s + "..." : s;
}

inline double NiceStep(double range)
{
    const double raw = range / 20, ten = std::pow(10.0, std::floor(std::log10(raw))), k = raw / ten;
    return (k < 1.5 ? 1 : k < 3.5 ? 2 : k < 7.5 ? 5 : 10) * ten;
}
// What comes after (way 1) or before (way 0) the present value. False when there is nothing to choose (free text).
inline bool Step(const Row& r, int way, std::string& out)
{
    if (r.kind == Kind::Check) { out = r.cur == "1" ? "0" : "1"; return true; }
    if (r.kind == Kind::Combo) {
        const int n = static_cast<int>(r.opts.size());
        if (n < 2) return false;
        int at = -1;
        for (int i = 0; i < n; ++i) if (settings_model::EqNoCase(r.opts[i].first, r.cur)) at = i;
        out = r.opts[at < 0 ? 0 : (at + (way ? 1 : n - 1)) % n].first;
        return true;
    }
    double v, min, max, by;
    if (!settings_model::ToNumber(r.cur, v)) return false;
    if (Slides(r, min, max, by)) { // to the next stop, and no further than the end
        const double from = kKnown[Place(r)].min, at = (v - from) / by;
        const double to = from + (way ? std::floor(at + 1e-6) + 1 : std::ceil(at - 1e-6) - 1) * by;
        out = settings_model::FmtNum(std::round((std::max)(min, (std::min)(max, to)) * 1000) / 1000);
        return true;
    }
    const bool whole = r.cur.find('.') == std::string::npos && (!r.hasRange || (r.rmin == std::floor(r.rmin) && r.rmax == std::floor(r.rmax) && r.rmax - r.rmin >= 2));
    double step;
    if (r.hasRange) step = NiceStep(r.rmax - r.rmin);
    else if (whole) { const double big = std::fabs(v); step = big < 20 ? 1 : big < 200 ? 5 : big < 1000 ? 25 : 100; }
    else step = std::fabs(v) < 2 ? 0.05 : 0.5;
    if (whole && step < 1) step = 1;
    // to the next round place, so 145 goes to 150 and 140 when steps are 10
    const double slack = step * 1e-6;
    double to = way ? (std::floor(v / step + slack) + 1) * step : (std::ceil(v / step - slack) - 1) * step;
    if (r.hasRange) {
        if (to > r.rmax + 1e-9) to = v < r.rmax - 1e-9 ? r.rmax : r.rmin; // round once more past the end
        else if (to < r.rmin - 1e-9) to = v > r.rmin + 1e-9 ? r.rmin : r.rmax;
    } else if (to < 0 && v >= 0) to = 0;
    out = settings_model::FmtNum(whole ? std::round(to) : std::round(to * 1000) / 1000);
    return true;
}

inline bool Hidden(const Row& r) // not for a player's menu: the developer's own (read from a test file only), and what is no setting
{
    return r.section == "Developer" || r.section == "Meta" || r.section == "State" || r.section == "Options" ||
        r.key == "DropTextureCopies"; // only ever wanted off to find a fault
}
inline std::vector<Topic> Topics(const std::vector<Row>& rows, int most)
{
    std::vector<Topic> all, out;
    const auto put = [&](const char* page, size_t row) {
        size_t k = 0;
        while (k < all.size() && all[k].title != page) ++k;
        if (k == all.size()) all.push_back({ page, {} });
        all[k].rows.push_back(static_cast<int>(row));
    };
    for (const Known& k : kKnown)
        for (size_t i = 0; i < rows.size(); ++i) if (rows[i].key == k.key && rows[i].section == k.section) { put(k.page, i); break; }
    for (size_t i = 0; i < rows.size(); ++i) if (!Hidden(rows[i]) && Place(rows[i]) < 0) put(kLastPage, i);
    for (const Topic& t : all)
        for (size_t at = 0, n = 1; at < t.rows.size(); at += most, ++n)
            out.push_back({ n == 1 ? t.title : t.title + " " + std::to_string(n), std::vector<int>(t.rows.begin() + at, t.rows.begin() + (std::min)(t.rows.size(), at + most)) });
    return out;
}

} // namespace native_settings
