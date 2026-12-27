// NCP's settings as pages in the game's own Options, made of the game's own parts: an entry in the list of every Options
// page, and a page of ours with its own list of topics on the left and the settings on the right. Nothing is drawn here.
// The engine draws these items, moves the focus and plays the sounds as for its own; they are copies of the entries that
// are already there, kept outside the engine's asset pools.
//
// This file only knows the engine's structures (x64), so tools/native_settings_test can run it on the real menu files
// without the game. native_settings_x64.cpp has the rest.
//
// Keys: Menu_HandleKey (0x1402aac50) runs the menu's own key actions first, then those of the focused item, and only then
// moves the focus itself. So a row can do what it likes with left and right.
#pragma once
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace native_menu {

// ---- the engine's structures ------------------------------------------------------------------------------------------
struct Statement;
struct HandlerSet;
struct Menu;
struct Operand { int type; union { int i; float f; const char* s; Statement* fn; }; }; // 0 int, 1 float, 2 text, 3 expression
struct Entry { int operand; union { int op; Operand v; }; };                            // operand: 0 operator, 1 value
struct Statement { int count; Entry* entries; void* shared; int flags, key[4], when[4]; Operand last[4]; };
struct Conditional { HandlerSet* set; Statement* when; };
struct SetVar { const char* name; Statement* value; };
struct Handler { union { const char* script; Conditional* cond; HandlerSet* other; SetVar* var; }; unsigned char type; }; // 0 script, 1 if, 2 else, 3.. set a variable
struct HandlerSet { int count; Handler** list; };
struct Key { int key; HandlerSet* action; Key* next; };
struct Rect { float x, y, w, h; unsigned char horz, vert; };
struct Window
{
    const char* name; Rect rect, client; const char* group; int style, border, ownerDraw, ownerDrawFlags; float borderSize;
    int fixed, flags, nextTime; float fore[4], back[4], borderColor[4], outline[4], disable[4]; void* background;
};
struct FloatExp { int target; Statement* value; }; // 0 x, 1 y, 2 w, 3 h, 4 to 8 colour
struct Item
{
    Window window; Rect textRect; int type, dataType, alignment, font, textAlign; float textX, textY, textScale;
    int textStyle, msgWindow, msgMode; const char* text; int itemFlags; Menu* parent;
    HandlerSet *mouseEnterText, *mouseExitText, *mouseEnter, *mouseExit, *action, *accept, *onFocus, *hasFocus, *leaveFocus;
    const char *dvar, *dvarTest; Key* onKey; const char *enableDvar, *localVar; int dvarFlags; void* focusSound; float special;
    int cursor; void* data; int floats; FloatExp* floatExps; Statement *visible, *disabled, *textExp, *materialExp; float glow[4];
    bool decay; int fxBirth, fxLetter, fxDecayStart, fxDecayLong, lastSound; Statement* textYExp;
};
struct Data
{
    int fullScreen, fadeCycle; float fadeClamp, fadeAmount, fadeIn, blur;
    HandlerSet *onOpen, *onCloseRequest, *onClose, *onESC, *onBack; Key* onKey; Statement* visible;
    const char *allowed, *sound; unsigned char rest[0xC0];
};
struct Menu { Data* data; Window window; int count; Item** items; };

constexpr int kFocused = 2, kVisible = 4;
constexpr int kOpMultiply = 2;
constexpr int kKeyEscape = 0x1B, kKeyUp = 0x9A, kKeyDown = 0x9B, kKeyLeft = 0x9C, kKeyRight = 0x9D;

// ---- memory: everything of one build together, given back together -----------------------------------------------------
class Arena
{
public:
    template <class T> T* New(size_t n = 1) { return static_cast<T*>(Raw(n * sizeof(T))); }
    const char* Keep(const std::string& s) { char* p = New<char>(s.size() + 1); memcpy(p, s.c_str(), s.size()); return p; }
    size_t Bytes() const { return blocks_.size() * kBlock; } // about
private:
    void* Raw(size_t n)
    {
        n = (n + 15) & ~static_cast<size_t>(15);
        if (blocks_.empty() || used_ + n > size_) {
            size_ = n > kBlock ? n : kBlock;
            blocks_.emplace_back(static_cast<char*>(calloc(1, size_)), &free);
            used_ = 0;
        }
        void* p = blocks_.back().get() + used_;
        used_ += n;
        return p;
    }
    static constexpr size_t kBlock = 256 * 1024;
    std::vector<std::unique_ptr<char, decltype(&free)>> blocks_;
    size_t used_ = 0, size_ = 0;
};

// ---- copies ------------------------------------------------------------------------------------------------------------
// What changes from the original to its copy: names that begin with `name` begin with `to`, and what stood in row `from` of
// a list stands in row `now`.
struct Change { std::string name, to; int from = -1, now = -1; };

class Copier
{
public:
    explicit Copier(Arena& a) : a_(a) {}
    const char* Text(const char* s, const Change& c)
    {
        if (!s) return s;
        std::string t = s;
        bool any = false;
        for (size_t i = 0; (i = t.find(c.name, i)) != std::string::npos;) {
            size_t n = i + c.name.size();
            int row = -1;
            if (n + 1 < t.size() && t[n] == '_' && isdigit(static_cast<unsigned char>(t[n + 1]))) {
                row = atoi(&t[n + 1]);
                ++n;
                while (n < t.size() && isdigit(static_cast<unsigned char>(t[n]))) ++n;
            }
            const std::string put = c.to + (row < 0 ? "" : "_" + std::to_string(row == c.from ? c.now : row));
            any = any || t.compare(i, n - i, put) != 0;
            t.replace(i, n - i, put);
            i += put.size();
        }
        return any ? a_.Keep(t) : s;
    }
    // rows: every number that is the old row's becomes the new one's, not only those that work out a place ("20 * row")
    Statement* Copy(const Statement* s, const Change& c, bool rows)
    {
        if (!s) return nullptr;
        Statement* o = a_.New<Statement>();
        *o = *s;
        o->entries = a_.New<Entry>(s->count);
        memcpy(o->entries, s->entries, s->count * sizeof(Entry));
        for (int i = 0; i < o->count; ++i) {
            Entry& e = o->entries[i];
            if (!e.operand) continue;
            if (e.v.type == 2) e.v.s = Text(e.v.s, c);
            else if (e.v.type == 0 && c.from >= 0 && e.v.i == c.from) {
                const Entry* was = s->entries;
                const bool place = i >= 2 && !was[i - 1].operand && was[i - 1].op == kOpMultiply && was[i - 2].operand &&
                                   was[i - 2].v.type == 0 && was[i - 2].v.i == 20;
                if (rows || place) e.v.i = c.now;
            }
        }
        return o;
    }
    HandlerSet* Copy(const HandlerSet* s, const Change& c)
    {
        if (!s) return nullptr;
        HandlerSet* o = a_.New<HandlerSet>();
        o->count = s->count;
        o->list = a_.New<Handler*>(s->count);
        for (int i = 0; i < s->count; ++i) {
            const Handler& h = *s->list[i];
            Handler& n = *(o->list[i] = a_.New<Handler>());
            n = h;
            if (h.type == 0) n.script = Text(h.script, c);
            else if (h.type == 1) { n.cond = a_.New<Conditional>(); n.cond->set = Copy(h.cond->set, c); n.cond->when = Copy(h.cond->when, c, false); }
            else if (h.type == 2) n.other = Copy(h.other, c);
            else { n.var = a_.New<SetVar>(); n.var->name = h.var->name; n.var->value = Copy(h.var->value, c, !strcmp(h.var->name, "ui_buttonNavGroupCurrent")); }
        }
        return o;
    }
    Item* Copy(const Item* s, const Change& c)
    {
        Item* o = a_.New<Item>();
        *o = *s;
        o->window.name = Text(s->window.name, c);
        o->window.flags &= ~kFocused;
        for (HandlerSet* Item::*h : { &Item::action, &Item::accept, &Item::onFocus, &Item::leaveFocus, &Item::hasFocus, &Item::mouseEnter, &Item::mouseExit })
            o->*h = Copy(s->*h, c);
        o->onKey = nullptr;
        o->floatExps = a_.New<FloatExp>(s->floats + 1);
        for (int i = 0; i < s->floats; ++i) o->floatExps[i] = { s->floatExps[i].target, Copy(s->floatExps[i].value, c, false) };
        o->visible = Copy(s->visible, c, true);
        o->disabled = Copy(s->disabled, c, false);
        o->textExp = Copy(s->textExp, c, false);
        o->materialExp = Copy(s->materialExp, c, false);
        if (c.from >= 0) { const float down = 20.0f * (c.now - c.from); o->window.rect.y += down; o->window.client.y += down; }
        return o;
    }
    HandlerSet* Script(const std::string& text)
    {
        HandlerSet* s = a_.New<HandlerSet>();
        s->count = 1;
        s->list = a_.New<Handler*>(1);
        s->list[0] = a_.New<Handler>();
        s->list[0]->script = a_.Keep(text);
        return s;
    }
private:
    Arena& a_;
};

inline const char* Name(const Item* i) { return i->window.name ? i->window.name : ""; }
inline const char* Material(const void* m) { const char* n = m ? *static_cast<const char* const*>(m) : nullptr; return !n ? "" : *n == ',' ? n + 1 : n; }
inline int Find(const Menu* m, const std::string& name) { for (int i = 0; i < m->count; ++i) if (name == Name(m->items[i])) return i; return -1; }
inline bool Says(const Statement* s, const char* text) // is there a text in it that contains this one
{
    for (int i = 0; s && i < s->count; ++i) if (s->entries[i].operand && s->entries[i].v.type == 2 && s->entries[i].v.s && strstr(s->entries[i].v.s, text)) return true;
    return false;
}
inline void Place(Item* i, float x, float y, float w, float h)
{
    for (Rect* r : { &i->window.rect, &i->window.client }) { r->x = x; r->y = y; r->w = w; r->h = h; }
    int n = 0; // whatever works out a place goes, colours may stay
    for (int k = 0; k < i->floats; ++k) if (i->floatExps[k].target > 3) i->floatExps[n++] = i->floatExps[k];
    i->floats = n;
}
inline void Show(Item* i, bool on) { i->window.flags = on ? i->window.flags | kVisible : i->window.flags & ~(kVisible | kFocused); }

// A text that changes while the engine may be reading it: written beside, then handed over whole.
template <size_t N> struct Label
{
    char text[2][N] = {};
    int turn = 0;
    Item* on = nullptr;
    void Say(const std::string& s)
    {
        if (s == text[turn]) return;
        const int next = turn ^ 1;
        const size_t n = s.size() < N - 1 ? s.size() : N - 1;
        memcpy(text[next], s.c_str(), n);
        text[next][n] = 0;
        turn = next;
        if (on) on->text = text[turn];
    }
    void Take(Item* i) { on = i; i->textExp = nullptr; i->text = text[turn]; }
};

// ---- an entry in an Options page ---------------------------------------------------------------------------------------
constexpr const char* kList = "OPTIONS_LIST";
constexpr int kLikeRow = 2; // the entry that is copied (Controls): always there, never greyed out

struct Entered { Menu* menu = nullptr; Item** items = nullptr; int count = 0; Item** ours = nullptr; };

inline int Rows(const Menu* m) { int n = 0; while (Find(m, std::string(kList) + "_" + std::to_string(n)) >= 0) ++n; return n; }

inline bool Enter(Arena& a, Menu* m, const char* label, const std::string& action, Entered& was)
{
    Copier copy(a);
    const int rows = Rows(m);
    const int first = Find(m, std::string(kList) + "_" + std::to_string(kLikeRow)), end = Find(m, std::string(kList) + "_" + std::to_string(kLikeRow + 1));
    const int last = Find(m, std::string(kList) + "_" + std::to_string(rows - 1));
    if (rows <= kLikeRow + 1 || first < 0 || end <= first || last < end) return false;
    std::vector<Item*> out;
    bool worded = false;
    int put = last; // after what belongs to the last entry: its texts and lines stand to the left (horz 1)
    while (put + 1 < m->count && m->items[put + 1]->type == 0 && !Name(m->items[put + 1])[0] && !Says(m->items[put + 1]->textExp, "ui_options_hint_text") &&
           strcmp(Material(m->items[put + 1]->window.background), "navbar_tick")) ++put;
    for (int i = 0; i <= put; ++i) out.push_back(m->items[i]);
    for (int i = first; i < end; ++i) {
        Item* n = copy.Copy(m->items[i], { kList, kList, kLikeRow, rows });
        if (i == first) n->action = copy.Script(action);
        else if (n->textExp && !worded) { n->textExp = nullptr; n->text = a.Keep(label); worded = true; }
        n->parent = m;
        out.push_back(n);
    }
    if (!worded) return false;
    for (int i = put + 1; i < m->count; ++i) { // the hint under the list moves down by one
        const Item* s = m->items[i];
        const bool below = Says(s->textExp, "ui_options_hint_text");
        out.push_back(below ? copy.Copy(s, { kList, kList, rows, rows + 1 }) : m->items[i]);
        if (below) out.back()->parent = m;
    }
    Item** list = a.New<Item*>(out.size());
    memcpy(list, out.data(), out.size() * sizeof(Item*));
    was = { m, m->items, m->count, list };
    m->items = list; // the list first, then how long it is
    m->count = static_cast<int>(out.size());
    return true;
}
inline void Leave(Entered& e)
{
    if (e.menu && e.menu->items == e.ours) { e.menu->count = e.count; e.menu->items = e.items; }
    e = Entered{};
}

// ---- the page of ours --------------------------------------------------------------------------------------------------
constexpr int kRows = 15;    // settings a page shows at once (the controller's buttons need them all)
constexpr int kSliderType = 10;
struct SliderData { float min, max, step, range; int rest[4]; }; // what the engine knows about a slider beside its variable
constexpr float kRowWide = 380, kValueAt = 222, kSlideAt = 222, kSlideWide = 97, kNumberAt = 332; // within a row: a value's place, the slider's, and that of the number behind it
constexpr int kMaxTopics = 40;

struct SettingsPage
{
    Menu* menu = nullptr;
    int topics = 0;
    Item* topic[kMaxTopics] = {};
    Item *row[kRows] = {}, *shade[kRows] = {}, *caption[kRows] = {}, *slider[kRows] = {};
    SliderData* slide[kRows] = {};
    bool slides[kRows] = {};
    HandlerSet *toRow[kRows] = {}, *toTopic[kMaxTopics] = {};
    Key *up[kRows] = {}, *down[kRows] = {}, *back[kRows] = {};
    // What a row asks for, with a number that is never used twice, so the same request can come again (see Ask)
    Label<96> asks[kRows][2];
    HandlerSet* askSet[kRows][2] = {};
    Label<64> names[kRows], values[kRows], title;
    Label<700> about;
};

inline Key* On(Arena& a, int key, HandlerSet* action, Key* next) { Key* k = a.New<Key>(); k->key = key; k->action = action; k->next = next; return k; }

// The variables the sliders move, one for each row. The engine makes them when the page opens.
inline std::string SlideName(int row) { return "ncp_slide_" + std::to_string(row); }
inline std::string SlideVariables() { std::string s; for (int r = 0; r < kRows; ++r) s += "set " + SlideName(r) + " 0;"; return s; }

// The original's own word on whether the menu below shows its Back button (ui_hideBack), and then something of ours.
inline HandlerSet* Hiding(Arena& a, Copier& copy, const HandlerSet* from, HandlerSet* then)
{
    HandlerSet* o = a.New<HandlerSet>();
    o->list = a.New<Handler*>(2);
    for (int i = 0; from && i < from->count && !o->count; ++i)
        if (from->list[i]->type >= 3 && !strcmp(from->list[i]->var->name, "ui_hideBack")) o->list[o->count++] = copy.Copy(from, { "\x01", "" })->list[i];
    if (then) o->list[o->count++] = then->list[0];
    return o->count ? o : nullptr;
}

// options: the game's own video page, with its list, its texts and one row that is a name and a value (Color Blind Assist)
inline bool Build(Arena& a, const Menu* options, const char* name, const char* parent, const std::vector<std::string>& topics, SettingsPage& p)
{
    Copier copy(a);
    const int rows = Rows(options), first = Find(options, std::string(kList) + "_0"), right = Find(options, "video_mode"), sample = Find(options, "color_blind"), hint = Find(options, "color_blind_hint");
    const int like = Find(options, std::string(kList) + "_" + std::to_string(kLikeRow)), likeEnd = Find(options, std::string(kList) + "_" + std::to_string(kLikeRow + 1));
    const int last = Find(options, std::string(kList) + "_" + std::to_string(rows - 1));
    int slider = -1; // the game's own (Brightness)
    for (int i = 0; i < options->count && slider < 0; ++i) if (options->items[i]->type == kSliderType && options->items[i]->data) slider = i;
    if (slider < 0) return false;
    if (rows <= kLikeRow + 1 || first < 0 || right < last || sample < right || sample + 2 >= options->count || hint < 0 || like < 0 || likeEnd <= like || topics.empty()) return false;

    Menu* m = a.New<Menu>();
    *m = *options;
    m->data = a.New<Data>();
    *m->data = *options->data;
    m->window.name = a.Keep(name);
    m->window.flags &= ~7;
    m->data->onOpen = Hiding(a, copy, options->data->onOpen, copy.Script("\"exec\" \"" + SlideVariables() + "\" ; \"setfocus\" \"NCP_LIST_0\" ; "));
    m->data->onClose = Hiding(a, copy, options->data->onClose, nullptr);
    m->data->onCloseRequest = nullptr;
    m->data->onKey = nullptr;
    m->data->onESC = copy.Script("\"play\" \"mouse_click\" ; \"close\" \"self\" ; \"open\" \"" + std::string(parent) + "\" ; ");
    std::vector<Item*> out;
    const Change list{ kList, "NCP_LIST" };
    Item* heading = nullptr;

    for (int i = 0; i < first; ++i) { // what stands behind it all, the heading, the bar that marks the chosen entry
        Item* n = copy.Copy(options->items[i], list);
        if (Says(n->textExp, "MENU_OPTIONS")) { n->textExp = nullptr; n->text = "NCP SETTINGS"; heading = n; }
        out.push_back(n);
    }
    if (!heading) return false;

    p.topics = static_cast<int>(topics.size()) < kMaxTopics ? static_cast<int>(topics.size()) : kMaxTopics;
    for (int k = 0; k < p.topics; ++k) p.toTopic[k] = copy.Script("\"setfocus\" \"NCP_LIST_" + std::to_string(k) + "\" ; ");
    for (int r = 0; r < kRows; ++r) p.toRow[r] = copy.Script("\"setfocus\" \"NCP_SET_" + std::to_string(r) + "\" ; ");
    for (int k = 0; k < p.topics; ++k) {
        bool worded = false;
        for (int i = like; i < likeEnd; ++i) {
            Item* n = copy.Copy(options->items[i], { kList, "NCP_LIST", kLikeRow, k });
            if (i == like) {
                n->action = p.toRow[0];
                n->onKey = On(a, kKeyRight, p.toRow[0], On(a, kKeyLeft, p.toTopic[k], On(a, kKeyUp, p.toTopic[(k + p.topics - 1) % p.topics], On(a, kKeyDown, p.toTopic[(k + 1) % p.topics], nullptr))));
                p.topic[k] = n;
            } else if (n->textExp && !worded) { n->textExp = nullptr; n->text = a.Keep(topics[k]); worded = true; }
            out.push_back(n);
        }
        if (!worded) return false;
    }
    for (int i = last + 1; i < right; ++i) { // the bar's shadow, and Back in its corner
        const Item* s = options->items[i];
        const bool shadow = !strcmp(Material(s->window.background), "navbar_selection_bar_shadow");
        if (shadow || s->window.rect.horz == 3) out.push_back(copy.Copy(s, list));
    }

    Item* t = copy.Copy(heading, list);
    Place(t, 253.5f, heading->window.rect.y, 344, heading->window.rect.h);
    t->textAlign = 8; // to the left
    p.title.Take(t);
    out.push_back(t);
    for (int r = 0; r < kRows; ++r) {
        const float y = 33.334f + 20 * r;
        const Change c{ "color_blind", "NCP_SET_" + std::to_string(r) };
        Item *b = copy.Copy(options->items[sample], c), *s = copy.Copy(options->items[sample + 1], c), *n = copy.Copy(options->items[sample + 2], c);
        if (!b->onFocus || !b->leaveFocus) return false;
        for (HandlerSet* h : { b->onFocus, b->leaveFocus }) { // without the original's hint
            int k = 0;
            for (int i = 0; i < h->count; ++i) if (h->list[i]->type < 3) h->list[k++] = h->list[i];
            h->count = k;
        }
        Place(b, 253.5f, y, kRowWide, 20);
        Place(s, 253.5f, y + 18, kRowWide, 8.666f);
        Place(n, 253.5f, y, kValueAt - 6, 20);
        for (int w = 0; w < 2; ++w) {
            HandlerSet* h = p.askSet[r][w] = copy.Script("");
            p.asks[r][w].on = nullptr;
            h->list[0]->script = p.asks[r][w].text[0];
        }
        b->action = p.askSet[r][1];
        p.up[r] = On(a, kKeyUp, p.toRow[r ? r - 1 : 0], nullptr);
        p.down[r] = On(a, kKeyDown, p.toRow[r + 1 < kRows ? r + 1 : r], p.up[r]);
        p.back[r] = On(a, kKeyEscape, p.toTopic[0], p.down[r]);
        b->onKey = On(a, kKeyLeft, p.askSet[r][0], On(a, kKeyRight, p.askSet[r][1], p.back[r]));
        b->textScale = n->textScale = .33f;
        b->textX = kValueAt;
        n->textStyle = 0;
        p.row[r] = b;
        p.shade[r] = s;
        p.caption[r] = n;
        p.values[r].Take(b);
        p.names[r].Take(n);
        for (Item* i : { b, s, n }) out.push_back(i);

        // The game's own slider, over the row's right half. The mouse drags it as in the game's options; with a pad or keys the
        // row itself has the focus and left and right move the value.
        Item* z = copy.Copy(options->items[slider], { "\x01", "" });
        z->window.name = a.Keep("NCP_SLIDE_" + std::to_string(r));
        p.slide[r] = a.New<SliderData>();
        *p.slide[r] = *static_cast<const SliderData*>(options->items[slider]->data);
        z->data = p.slide[r];
        z->dvar = a.Keep(SlideName(r));
        z->visible = z->disabled = nullptr;
        Place(z, 253.5f + kSlideAt, y, kSlideWide, 20);
        for (Rect* q : { &z->window.rect, &z->window.client }) { q->horz = b->window.rect.horz; q->vert = b->window.rect.vert; }
        z->onFocus = copy.Copy(b->onFocus, { "\"self\"", "\"NCP_SET_" + std::to_string(r) + "\"" }); // the row lights up under it
        z->leaveFocus = copy.Copy(b->leaveFocus, { "\"self\"", "\"NCP_SET_" + std::to_string(r) + "\"" });
        z->action = nullptr;
        z->onKey = b->onKey;
        p.slider[r] = z;
        out.push_back(z);
    }
    Item* d = copy.Copy(options->items[hint], list);
    d->window.name = "ncp_about";
    d->visible = nullptr;
    d->window.rect.horz = d->window.client.horz = options->items[sample]->window.rect.horz;
    d->window.rect.vert = d->window.client.vert = options->items[sample]->window.rect.vert;
    Place(d, 255.5f, 33.334f + 20 * kRows + 8, kRowWide - 6, 110);
    d->textScale = .29f;
    d->type = 0;
    p.about.Take(d);
    out.push_back(d);

    m->items = a.New<Item*>(out.size());
    memcpy(m->items, out.data(), out.size() * sizeof(Item*));
    m->count = static_cast<int>(out.size());
    for (Item* i : out) i->parent = m;
    p.menu = m;
    return true;
}

// The text of a request: which row, which way. The number at the end tells one press from the next.
inline void Ask(SettingsPage& p, int row, int way, unsigned number)
{
    p.asks[row][way].Say("\"play\" \"mouse_click\" ; \"exec\" \"set ncp_menu_ask " + std::string(way ? "n" : "p") + "_" + std::to_string(row) + "_" + std::to_string(number) + "\" ; ");
    p.askSet[row][way]->list[0]->script = p.asks[row][way].text[p.asks[row][way].turn];
}
// Whether a row has a slider, and from where to where it goes. Before Use.
inline void Slide(SettingsPage& p, int row, bool on, double min, double max)
{
    p.slides[row] = on;
    if (!on) return;
    p.slide[row]->min = static_cast<float>(min);
    p.slide[row]->max = static_cast<float>(max);
}
// How many rows this page uses now, and which topic it belongs to: up and down stay among them, B goes back to the topic.
inline void Use(SettingsPage& p, int rows, int topic)
{
    for (int r = 0; r < kRows; ++r) {
        const bool on = r < rows;
        for (Item* i : { p.row[r], p.shade[r], p.caption[r] }) Show(i, on);
        Show(p.slider[r], on && p.slides[r]);
        if (!on) continue;
        p.row[r]->textX = p.slides[r] ? kNumberAt : kValueAt;
        p.up[r]->action = p.toRow[r ? r - 1 : rows - 1];
        p.down[r]->action = p.toRow[r + 1 < rows ? r + 1 : 0];
        p.back[r]->action = p.toTopic[topic];
    }
}

} // namespace native_menu
