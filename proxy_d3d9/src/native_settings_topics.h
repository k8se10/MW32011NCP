// The settings file as pages for the game's Options (native_settings_x64.cpp): which topics there are, what stands in a row,
// and what left and right do to a value. Knows no single key; everything comes from the file (settings_model.h).
#pragma once
#include "settings_model.h"

namespace native_settings {

using settings_model::Kind;
using settings_model::Row;

struct Topic { std::string title; std::vector<int> rows; };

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
    return r.cur.empty() ? "DEFAULT" : Shorter(r.cur, 20);
}
inline std::string About(const Row& r)
{
    std::string s = r.help;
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
    double v;
    if (!settings_model::ToNumber(r.cur, v)) return false;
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

// Sections that make one page together. Anything the file has that is not listed gets a page of its own.
inline std::string Page(const Row& r)
{
    static const struct { const char *section, *page; } kPages[] = {
        { "Look", "CONTROLLER" }, { "Movement", "CONTROLLER" }, { "Stance", "CONTROLLER" }, { "Interact", "CONTROLLER" }, { "Survival", "CONTROLLER" },
        { "Bindings", "BUTTONS" }, { "CustomBinds", "CUSTOM BUTTONS" }, { "Gyro", "GYRO" }, { "Vibration", "VIBRATION" },
        { "General", "GENERAL" }, { "Overlay", "GENERAL" }, { "Plugins", "GENERAL" }, { "Firewall", "SECURITY" },
    };
    for (const auto& p : kPages) if (r.section == p.section) return p.page;
    if (!r.group.empty()) {
        std::string g = r.group;
        for (const char* stop : { " (", " - ", ", " }) { const size_t at = g.find(stop); if (at != std::string::npos) g.resize(at); }
        return Upper(g);
    }
    return Words(r.section);
}
inline bool Hidden(const Row& r) // not for a player's menu: the developer's own (read from a test file only), and what is no setting
{
    return r.section == "Developer" || r.section == "Meta" || r.section == "State" || r.section == "Options";
}
inline std::vector<Topic> Topics(const std::vector<Row>& rows, int most)
{
    std::vector<Topic> all, out;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (Hidden(rows[i])) continue;
        const std::string page = Page(rows[i]);
        size_t k = 0;
        while (k < all.size() && all[k].title != page) ++k;
        if (k == all.size()) all.push_back({ page, {} });
        all[k].rows.push_back(static_cast<int>(i));
    }
    for (const Topic& t : all)
        for (size_t at = 0, n = 1; at < t.rows.size(); at += most, ++n)
            out.push_back({ n == 1 ? t.title : t.title + " " + std::to_string(n), std::vector<int>(t.rows.begin() + at, t.rows.begin() + (std::min)(t.rows.size(), at + most)) });
    return out;
}

} // namespace native_settings
