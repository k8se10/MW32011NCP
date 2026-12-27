// What the settings file says about itself: one row for every key, with what its comment tells about it (a switch, a list of
// choices, a number and its range, the default). Shared by the configurator and the settings pages in the game's own menus,
// so both always show the same. No key is named here: a new setting appears by itself.
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace settings_model {

enum class Kind { Check, Combo, Edit };

struct Row
{
    std::string section, key, orig, cur, help, group;
    Kind kind = Kind::Edit;
    std::vector<std::pair<std::string, std::string>> opts; // value, label (Combo)
    bool restart = false;
    // Read from the comment text (see Enrich): what the setting needs, its default and range, and short tags.
    std::string defVal;
    bool hasDef = false;
    double rmin = 0, rmax = 0;
    bool hasRange = false;
    std::vector<std::pair<std::string, std::string>> reqKeys; // "Needs X=Y" in the help: key, value
    std::vector<std::pair<int, std::string>> reqs;            // the same, resolved to a row index
    std::vector<std::string> tags;
    bool Dirty() const { return cur != orig; }
};

// Names of this machine's graphics cards, for PreferredGpuName. Set by whoever can tell; without it that row is plain text.
inline std::vector<std::string> (*g_gpuNames)() = nullptr;

inline std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

inline std::string Lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

inline bool IsInt(const std::string& s, long& out)
{
    if (s.empty()) return false;
    size_t i = (s[0] == '-') ? 1 : 0;
    if (i >= s.size()) return false;
    for (size_t k = i; k < s.size(); ++k)
        if (!isdigit(static_cast<unsigned char>(s[k]))) return false;
    out = atol(s.c_str());
    return true;
}

// "0 = Low, 1 = Medium" -> (0,Low),(1,Medium). A number only counts when it stands alone ("1.0 = x" and
// ">= 0.0" are not list entries).
inline void ParseOptionList(const std::string& h, std::vector<std::pair<std::string, std::string>>& out)
{
    for (size_t i = 0; i < h.size(); ++i) {
        if (h[i] != '=' || (i + 1 < h.size() && h[i + 1] == '=')) continue;
        size_t j = i;
        while (j > 0 && h[j - 1] == ' ') --j;
        const size_t end = j;
        while (j > 0 && isdigit(static_cast<unsigned char>(h[j - 1]))) --j;
        if (j == end) continue;
        if (j > 0 && std::string(" ,(:;").find(h[j - 1]) == std::string::npos) continue;
        const std::string num = h.substr(j, end - j);
        size_t k = i + 1;
        while (k < h.size() && h[k] == ' ') ++k;
        int depth = 0;
        size_t e = k;
        for (; e < h.size(); ++e) {
            const char c = h[e];
            if (c == '(') ++depth;
            else if (c == ')' && depth > 0) --depth;
            else if (depth == 0 && (c == ',' || c == ';')) break;
            else if (depth == 0 && c == '.' && (e + 1 >= h.size() || h[e + 1] == ' ')) break;
            else if (depth == 0 && c == ' ') { // "0=off 1=on": the next entry starts at " <digits> ="
                size_t q = e + 1;
                while (q < h.size() && isdigit(static_cast<unsigned char>(h[q]))) ++q;
                if (q > e + 1) { while (q < h.size() && h[q] == ' ') ++q; if (q < h.size() && h[q] == '=') break; }
            }
        }
        std::string label = Trim(h.substr(k, e - k));
        if (label.empty()) continue;
        if (label.size() > 44) label = label.substr(0, 41) + "...";
        bool dup = false;
        for (auto& o : out) if (o.first == num) dup = true;
        if (!dup) out.push_back({ num, label });
    }
}

inline bool HasNumericRange(const std::string& h)
{
    for (size_t i = 1; i + 1 < h.size(); ++i)
        if (h[i] == '-' && isdigit(static_cast<unsigned char>(h[i - 1])) && isdigit(static_cast<unsigned char>(h[i + 1]))) return true;
    return false;
}

// Word lists in the help ("One of: Default, Tactical or Lefty.") for text-valued keys. Only used when the
// current value is itself one of the words, so a free-text key is never turned into a fixed list.
inline bool ParseWordList(const std::string& help, const std::string& cur, std::vector<std::pair<std::string, std::string>>& out)
{
    if (cur.empty()) return false;
    std::vector<std::string> sentences;
    size_t a = 0;
    for (size_t i = 0; i <= help.size(); ++i) {
        const bool end = i == help.size() || (help[i] == '.' && (i + 1 >= help.size() || help[i + 1] == ' '));
        if (end) { sentences.push_back(help.substr(a, i - a)); a = i + 1; }
    }
    for (std::string sent : sentences) {
        const size_t colon = sent.rfind(':');
        if (colon != std::string::npos) sent = sent.substr(colon + 1);
        const size_t paren = sent.find(" (");
        if (paren != std::string::npos) sent = sent.substr(0, paren);
        std::string t;
        for (size_t i = 0; i < sent.size(); ++i) {
            if (sent.compare(i, 4, " or ") == 0) { t += ','; i += 3; } else t += sent[i];
        }
        std::vector<std::string> words;
        size_t st = 0;
        bool ok = true;
        for (size_t i = 0; i <= t.size(); ++i) {
            if (i == t.size() || t[i] == ',') {
                std::string w = Trim(t.substr(st, i - st));
                st = i + 1;
                if (w.empty()) continue;
                bool word = isalpha(static_cast<unsigned char>(w[0])) != 0 || (w.size() > 1 && w.back() == 'x' && isdigit(static_cast<unsigned char>(w[0]))); // "2x" too
                for (char c : w) if (!isalnum(static_cast<unsigned char>(c)) && c != '_') word = false;
                if (!word) { ok = false; break; }
                words.push_back(w);
            }
        }
        if (!ok || words.size() < 2) continue;
        bool has = false;
        for (auto& w : words) if (Lower(w) == Lower(cur)) has = true;
        if (!has) continue;
        out.clear();
        for (auto& w : words) out.push_back({ w, w });
        return true;
    }
    return false;
}

// A standalone number of 2 or more in the help ("up to 2", "default 3") means the key is not a plain switch.
inline bool HasNumberAtLeastTwo(const std::string& h)
{
    for (size_t i = 0; i < h.size();) {
        if (!isdigit(static_cast<unsigned char>(h[i]))) { ++i; continue; }
        size_t j = i;
        while (j < h.size() && isdigit(static_cast<unsigned char>(h[j]))) ++j;
        const bool glued = (i > 0 && (isalpha(static_cast<unsigned char>(h[i - 1])) || h[i - 1] == '.')) ||
                           (j < h.size() && (isalpha(static_cast<unsigned char>(h[j])) || h[j] == '.'));
        if (!glued && atol(h.substr(i, j - i).c_str()) >= 2) return true;
        i = j;
    }
    return false;
}

// Names that mean a quantity, so a current value of 0 or 1 is not a switch.
inline bool NameLooksNumeric(const std::string& key)
{
    static const char* hints[] = { "intensity", "strength", "scale", "percent", "count", "ms", "radius", "distance", "threshold",
                                   "step", "res", "pixel", "sensitivity", "magnitude", "degrees", "index", "threads", "value" };
    const std::string k = Lower(key);
    for (const char* h : hints) {
        const std::string hs = h;
        const size_t at = k.find(hs);
        if (at == std::string::npos) continue;
        if ((hs == "ms" || hs == "res") && k.size() != at + hs.size()) continue; // suffix only (FireDurationMs, not Resource)
        return true;
    }
    return false;
}

inline void Classify(Row& r)
{
    if (g_gpuNames && Lower(r.key) == "preferredgpuname") {
        r.opts.clear();
        r.opts.push_back({ "", "Default (OS/driver choice)" });
        for (const auto& name : g_gpuNames()) r.opts.push_back({ name, name });
        // This combo is CBS_DROPDOWNLIST (pick-only, not editable) -- if the saved value
        // doesn't match anything detected here (the ini was copied from a different
        // machine, or someone hand-edited it), add it as its own entry so it stays
        // visible and selected instead of silently falling out of the list.
        bool matches = false;
        for (const auto& o : r.opts) if (o.first == r.cur) matches = true;
        if (!matches && !r.cur.empty()) r.opts.push_back({ r.cur, "not detected on this machine" });
        r.kind = Kind::Combo;
        return;
    }
    long v = 0;
    const bool isInt = IsInt(r.cur, v);
    r.restart = Lower(r.help).find("restart") != std::string::npos;
    ParseOptionList(r.help, r.opts);
    if (isInt) {
        bool found = false;
        for (auto& o : r.opts) if (atol(o.first.c_str()) == v) found = true;
        bool has0 = false, has1 = false;
        for (auto& o : r.opts) { if (o.first == "0") has0 = true; if (o.first == "1") has1 = true; }
        // "0 = off, 1 = on" is a switch, whatever its name or other numbers in the text suggest
        const auto starts = [&](const char* value, const char* word) { for (auto& o : r.opts) if (o.first == value) return Lower(o.second).rfind(word, 0) == 0; return false; };
        if ((v == 0 || v == 1) && r.opts.size() == 2 && starts("0", "off") && starts("1", "on")) {
            r.kind = Kind::Check;
            r.opts.clear();
            return;
        }
        if ((v == 0 || v == 1) && r.opts.size() <= 2 && !NameLooksNumeric(r.key) && !HasNumericRange(r.help) &&
            ((has0 && has1) || !HasNumberAtLeastTwo(r.help))) {
            r.kind = Kind::Check;
            r.opts.clear();
            return;
        }
        if (found && r.opts.size() >= 3) {
            std::sort(r.opts.begin(), r.opts.end(),
                [](const auto& a, const auto& b) { return atol(a.first.c_str()) < atol(b.first.c_str()); });
            r.kind = Kind::Combo;
            return;
        }
    }
    r.opts.clear();
    if (!isInt && ParseWordList(r.help, r.cur, r.opts)) { r.kind = Kind::Combo; return; }
    r.opts.clear();
    r.kind = Kind::Edit;
}

template <class R>
void ParseIni(const std::string& data, std::vector<R>& rows, std::vector<std::string>& sections)
{
    rows.clear();
    sections.clear();
    std::string section, group;
    std::vector<std::string> comments;
    size_t pos = 0;
    while (pos <= data.size()) {
        size_t nl = data.find('\n', pos);
        if (nl == std::string::npos) nl = data.size();
        std::string line = Trim(data.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty()) { comments.clear(); continue; }
        if (line[0] == ';') {
            std::string t = Trim(line.substr(1));
            if (t.rfind("----", 0) == 0) {
                size_t a = t.find_first_not_of("- "), b = t.find_last_not_of("- ");
                group = a == std::string::npos ? "" : t.substr(a, b - a + 1);
                comments.clear();
            } else {
                comments.push_back(t);
            }
            continue;
        }
        if (line[0] == '[') {
            size_t e = line.find(']');
            section = line.substr(1, e == std::string::npos ? std::string::npos : e - 1);
            comments.clear();
            group.clear();
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos || section.empty()) continue;
        R r;
        r.section = section;
        r.key = Trim(line.substr(0, eq));
        r.orig = r.cur = Trim(line.substr(eq + 1));
        for (const std::string& c : comments) { if (!r.help.empty()) r.help += ' '; r.help += c; }
        r.group = group;
        comments.clear();
        if (section == "Meta") continue; // internal schema marker, not a setting
        Classify(r);
        if (std::find(sections.begin(), sections.end(), section) == sections.end()) sections.push_back(section);
        rows.push_back(std::move(r));
    }
}

inline bool EqNoCase(const std::string& a, const std::string& b) { return Lower(a) == Lower(b); }

inline bool ToNumber(const std::string& s, double& out)
{
    if (s.empty()) return false;
    char* e = nullptr;
    out = strtod(s.c_str(), &e);
    return e && *e == 0;
}

inline std::string FmtNum(double v)
{
    char b[48];
    if (std::fabs(v - std::round(v)) < 1e-9) sprintf_s(b, "%.0f", v);
    else sprintf_s(b, "%g", v);
    return b;
}

inline bool ValuesEqual(const std::string& a, const std::string& b)
{
    double x, y;
    if (ToNumber(a, x) && ToNumber(b, y)) return std::fabs(x - y) < 1e-9;
    return EqNoCase(a, b);
}

inline std::string StripDefaultTag(std::string s)
{
    const std::string l = Lower(s);
    const size_t p = l.find("(default)");
    if (p != std::string::npos) s = Trim(s.substr(0, p) + s.substr(p + 9));
    return s;
}

// What a stored value means to a person: "on", "3 = Max Quality", or the plain text.
inline std::string Display(const Row& r, const std::string& v)
{
    if (r.kind == Kind::Check) return v == "1" ? "on" : v == "0" ? "off" : v;
    if (r.kind == Kind::Combo)
        for (const auto& o : r.opts)
            if (EqNoCase(o.first, v)) {
                const std::string lab = StripDefaultTag(o.second);
                return (lab.empty() || EqNoCase(lab, o.first)) ? o.first : o.first + " = " + lab;
            }
    return v.empty() ? "(empty)" : v;
}

inline bool TokenChar(char c) { return isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_'; }

inline void FindDefault(Row& r)
{
    const std::string& h = r.help;
    const std::string lh = Lower(h);
    // "1 = on (default), 0 = off" and "3 = Max Quality (default)"
    std::vector<std::pair<std::string, std::string>> o;
    ParseOptionList(h, o);
    for (const auto& e : o)
        if (Lower(e.second).find("(default)") != std::string::npos) { r.defVal = e.first; r.hasDef = true; return; }
    for (const auto& e : r.opts)
        if (Lower(e.second).find("(default)") != std::string::npos) { r.defVal = e.first; r.hasDef = true; return; }
    // "Vulkan (default), LegacyD3D9": the word before the marker names an option
    for (size_t p = lh.find("(default)"); p != std::string::npos; p = lh.find("(default)", p + 1)) {
        size_t e = p;
        while (e > 0 && h[e - 1] == ' ') --e;
        size_t b = e;
        while (b > 0 && TokenChar(h[b - 1])) --b;
        const std::string tok = h.substr(b, e - b);
        for (const auto& op : r.opts)
            if (EqNoCase(op.first, tok)) { r.defVal = op.first; r.hasDef = true; return; }
        if (r.kind == Kind::Check && (tok == "on" || tok == "off")) { r.defVal = tok == "on" ? "1" : "0"; r.hasDef = true; return; }
    }
    // "(default 30)", "Default 145"
    for (size_t p = lh.find("default"); p != std::string::npos; p = lh.find("default", p + 1)) {
        size_t q = p + 7;
        while (q < h.size() && h[q] == ' ') ++q;
        size_t e = q;
        while (e < h.size() && TokenChar(h[e])) ++e;
        std::string tok = h.substr(q, e - q);
        while (!tok.empty() && (tok.back() == '.' || tok.back() == '-')) tok.pop_back();
        double d;
        if (!tok.empty() && ToNumber(tok, d)) { r.defVal = tok; r.hasDef = true; return; }
    }
}

inline void FindRange(Row& r)
{
    double orig;
    if (r.kind != Kind::Edit || !ToNumber(r.orig, orig)) return;
    const std::string& h = r.help;
    for (size_t i = 0; i < h.size(); ++i) {
        if (!isdigit(static_cast<unsigned char>(h[i]))) continue;
        if (i > 0 && (isalnum(static_cast<unsigned char>(h[i - 1])) || h[i - 1] == '.')) continue;
        char* e1 = nullptr;
        const double a = strtod(h.c_str() + i, &e1);
        if (!e1 || *e1 != '-' || !isdigit(static_cast<unsigned char>(e1[1]))) { i = static_cast<size_t>(e1 - h.c_str()); continue; }
        char* e2 = nullptr;
        const double b = strtod(e1 + 1, &e2);
        if (b > a && orig >= a - 1e-9 && orig <= b + 1e-9) { r.rmin = a; r.rmax = b; r.hasRange = true; return; }
        i = static_cast<size_t>((e2 ? e2 : e1) - h.c_str());
    }
}

inline void FindNeeds(Row& r)
{
    const std::string lh = Lower(r.help);
    for (const char* kw : { "needs ", "requires " }) {
        for (size_t p = lh.find(kw); p != std::string::npos; p = lh.find(kw, p + 1)) {
            size_t q = p + strlen(kw);
            size_t e = q;
            while (e < r.help.size() && (isalnum(static_cast<unsigned char>(r.help[e])) || r.help[e] == '_')) ++e;
            const std::string key = r.help.substr(q, e - q);
            size_t k = e;
            while (k < r.help.size() && r.help[k] == ' ') ++k;
            if (key.empty() || k >= r.help.size() || r.help[k] != '=') continue;
            ++k;
            while (k < r.help.size() && r.help[k] == ' ') ++k;
            size_t v = k;
            while (v < r.help.size() && TokenChar(r.help[v])) ++v;
            std::string val = r.help.substr(k, v - k);
            while (!val.empty() && (val.back() == '.' || val.back() == '-')) val.pop_back();
            if (!val.empty()) r.reqKeys.push_back({ key, val });
        }
    }
}

// Runs once after the file is loaded.
template <class R>
void Enrich(std::vector<R>& rows)
{
    // A list of like settings is explained once, above the first of them (the custom buttons): the rest know the same choices.
    for (size_t i = 1; i < rows.size(); ++i) {
        const R& p = rows[i - 1];
        R& r = rows[i];
        if (!r.help.empty() || r.section != p.section || p.kind != Kind::Combo) continue;
        for (const auto& o : p.opts) if (Lower(o.first) == Lower(r.cur)) { r.kind = Kind::Combo; r.opts = p.opts; r.help = p.help; break; }
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        Row& r = rows[i];
        FindDefault(r);
        FindRange(r);
        FindNeeds(r);
        const std::string lh = Lower(r.help);
        if (lh.find("campaign/survival only") != std::string::npos || lh.find("survival only") != std::string::npos)
            r.tags.push_back("Campaign/Survival only");
        // Stage tag from the comment's own leading marker ("BETA: ...", "PREVIEW: ...", "EXPERIMENTAL ...").
        {
            size_t p = 0;
            while (p < r.help.size() && (r.help[p] == ' ' || r.help[p] == ';')) ++p;
            const std::string head = Lower(r.help.substr(p, 14));
            if (head.rfind("beta", 0) == 0) r.tags.push_back("Beta");
            else if (head.rfind("preview", 0) == 0) r.tags.push_back("Preview");
            else if (head.rfind("experimental", 0) == 0) r.tags.push_back("Experimental");
        }
        if (lh.find("rtx") != std::string::npos) r.tags.push_back("RTX GPU");
        if (r.restart) r.tags.push_back("Restart");
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        Row& r = rows[i];
        for (const auto& rk : r.reqKeys)
            for (size_t j = 0; j < rows.size(); ++j)
                if (j != i && EqNoCase(rows[j].key, rk.first)) { r.reqs.push_back({ static_cast<int>(j), rk.second }); break; }
    }
}

} // namespace settings_model
