// NCP's settings in the game's own Options pages, checked on the game's real menu files without the game: the zone tool reads
// them into the engine's own structures, NCP's code (native_settings_menu.h, native_settings_topics.h) works on those, and
// everything that stands on the pages afterwards is looked at, and written out for tools that draw it.
//   native_settings_test <zone> <"" or _ingame> <settings.ini> [out.json]          built by run.bat with tools/iw5oat's libraries
#include "Game/IW5/GameAssetPoolIW5.h"
#include "Game/IW5/IW5.h"
#include "ZoneLoading.h"
#include <cstddef>
#include <fstream>
#include <iterator>
#include <set>
#include "../../proxy_d3d9/src/native_settings_menu.h"
#include "../../proxy_d3d9/src/native_settings_topics.h"
namespace e = IW5;
using namespace native_menu;
#define SAME(A, a, B, b) static_assert(offsetof(native_menu::A, a) == offsetof(e::B, b))
static_assert(sizeof(native_menu::Item) == sizeof(e::itemDef_s) && sizeof(native_menu::Menu) == sizeof(e::menuDef_t) && sizeof(Data) == sizeof(e::menuData_t));
static_assert(sizeof(native_menu::Statement) == sizeof(e::Statement_s) && sizeof(native_menu::Entry) == sizeof(e::expressionEntry) && sizeof(Handler) == sizeof(e::MenuEventHandler));
static_assert(sizeof(HandlerSet) == sizeof(e::MenuEventHandlerSet) && sizeof(Key) == sizeof(e::ItemKeyHandler) && sizeof(FloatExp) == sizeof(e::ItemFloatExpression) && sizeof(Window) == sizeof(e::windowDef_t));
SAME(Item, text, itemDef_s, text); SAME(Item, action, itemDef_s, action); SAME(Item, onKey, itemDef_s, onKey); SAME(Item, onFocus, itemDef_s, onFocus); SAME(Item, leaveFocus, itemDef_s, leaveFocus);
SAME(Item, floatExps, itemDef_s, floatExpressions); SAME(Item, visible, itemDef_s, visibleExp); SAME(Item, disabled, itemDef_s, disabledExp); SAME(Item, textExp, itemDef_s, textExp); SAME(Item, materialExp, itemDef_s, materialExp);
SAME(Item, textAlign, itemDef_s, textAlignMode); SAME(Item, textScale, itemDef_s, textscale); SAME(Item, textStyle, itemDef_s, textStyle); SAME(Item, parent, itemDef_s, parent); SAME(Item, type, itemDef_s, type);
SAME(Window, flags, windowDef_t, dynamicFlags); SAME(Window, fixed, windowDef_t, staticFlags); SAME(Window, background, windowDef_t, background);
SAME(Data, onOpen, menuData_t, onOpen); SAME(Data, onClose, menuData_t, onClose); SAME(Data, onESC, menuData_t, onESC); SAME(Data, onKey, menuData_t, onKey);
static_assert(offsetof(SliderData, min) == offsetof(e::editFieldDef_s, minVal) && offsetof(SliderData, max) == offsetof(e::editFieldDef_s, maxVal) && sizeof(SliderData) == sizeof(e::editFieldDef_s)); SAME(Item, dvar, itemDef_s, dvar); SAME(Item, data, itemDef_s, typeData);
static_assert(offsetof(native_menu::Menu, items) == 0xC0 && offsetof(native_menu::Menu, count) == 0xB8 && offsetof(native_menu::Item, onKey) == 0x160 && offsetof(Data, onKey) == 0x40 && offsetof(Data, onESC) == 0x30);

static int g_failed = 0, g_passed = 0;
static void Check(bool ok, const std::string& what) { ++(ok ? g_passed : g_failed); if (!ok) printf("FAILED: %s\n", what.c_str()); }
static FILE* g;
static void Str(const char* s) { if (!s) { fputs("null", g); return; } fputc('"', g); for (; *s; ++s) if (*s == '"' || *s == '\\') fprintf(g, "\\%c", *s); else if (static_cast<unsigned char>(*s) < 32) fprintf(g, "\\u%04x", *s); else fputc(*s, g); fputc('"', g); }
static void St(const native_menu::Statement* s)
{
    if (!s) { fputs("null", g); return; }
    fputc('[', g);
    for (int i = 0; i < s->count; ++i) { if (i) fputc(',', g); const native_menu::Entry& t = s->entries[i]; if (!t.operand) fprintf(g, "{\"o\":%d}", t.op); else if (t.v.type == 0) fprintf(g, "%d", t.v.i); else if (t.v.type == 1) fprintf(g, "%.6f", t.v.f); else if (t.v.type == 2) Str(t.v.s); else { fputs("{\"f\":", g); St(t.v.fn); fputc('}', g); } }
    fputc(']', g);
}
static void Out(const native_menu::Menu* m)
{
    Str(m->window.name); fputs(":{\"items\":[\n", g);
    for (int i = 0; i < m->count; ++i) {
        const native_menu::Item& t = *m->items[i]; const Window& w = t.window;
        fprintf(g, "%s{\"name\":", i ? ",\n" : ""); Str(w.name);
        fprintf(g, ",\"rect\":[%g,%g,%g,%g,%d,%d],\"style\":%d,\"type\":%d,\"fixed\":%d,\"flags\":%d,\"fore\":[%g,%g,%g,%g],\"back\":[%g,%g,%g,%g],\"font\":%d,\"align\":%d,\"scale\":%g,\"tx\":%g,\"ty\":%g,\"bg\":", w.rect.x, w.rect.y, w.rect.w, w.rect.h, w.rect.horz, w.rect.vert, w.style, t.type, w.fixed, w.flags, w.fore[0], w.fore[1], w.fore[2], w.fore[3], w.back[0], w.back[1], w.back[2], w.back[3], t.font, t.textAlign, t.textScale, t.textX, t.textY);
        Str(Material(w.background)); fputs(",\"text\":", g); Str(t.text); fputs(",\"textExp\":", g); St(t.textExp); fputs(",\"visible\":", g); St(t.visible); fputs(",\"disabled\":", g); St(t.disabled);
        fputs(",\"floats\":[", g); for (int k = 0; k < t.floats; ++k) { fprintf(g, "%s[%d,", k ? "," : "", t.floatExps[k].target); St(t.floatExps[k].value); fputc(']', g); } fputs("]}", g);
    }
    fputs("]}", g);
}
static const char* Action(const Key* k, int key) { for (; k; k = k->next) if (k->key == key) return k->action && k->action->count ? k->action->list[0]->script : ""; return ""; }

int main(int c, char** v)
{
    if (c < 4) return 2;
    auto zone = ZoneLoading::LoadZone(v[1], std::nullopt);
    if (!zone) { printf("cannot read %s\n", v[1]); return 1; }
    auto* pool = dynamic_cast<GameAssetPoolIW5*>((*zone)->m_pools.get());
    const std::string end = v[2];
    const auto known = [&](const std::string& n) -> native_menu::Menu* { for (const auto* a : *pool->m_menu_def) { auto* m = reinterpret_cast<native_menu::Menu*>(const_cast<e::menuDef_t*>(a->Asset())); if (n == m->window.name) return m; } return nullptr; };
    std::ifstream f(v[3], std::ios::binary);
    const std::string ini((std::istreambuf_iterator<char>(f)), {});
    std::vector<settings_model::Row> rows; std::vector<std::string> sections;
    settings_model::ParseIni(ini, rows, sections); settings_model::Enrich(rows);
    const auto topics = native_settings::Topics(rows, kRows);
    std::vector<std::string> titles; size_t shown = 0;
    for (const auto& t : topics) { titles.push_back(t.title); shown += t.rows.size(); printf("  %-28s %2zu:", t.title.c_str(), t.rows.size()); for (int r : t.rows) { std::string next = "-"; native_settings::Step(rows[r], 1, next); printf(" %s=%s>%s", native_settings::Caption(rows[r]).c_str(), native_settings::Value(rows[r]).c_str(), next.c_str()); } printf("\n"); }
    printf("%zu settings in the file, %zu on %zu pages\n", rows.size(), shown, topics.size());
    Check(shown > 40 && topics.size() <= static_cast<size_t>(kMaxTopics), "all pages fit");
    for (const auto& r : rows) { // round and round: every value a step gives must be one the setting knows, and there must be a way back
        std::string to;
        if (native_settings::Hidden(r) || !native_settings::Step(r, 1, to)) continue;
        settings_model::Row n = r; n.cur = to;
        std::string back; Check(native_settings::Step(n, 0, back), r.key + " steps back");
        if (r.kind != settings_model::Kind::Edit) Check(settings_model::EqNoCase(back, r.cur), r.key + ": there and back again is " + back + ", was " + r.cur);
        for (int i = 0; i < 60; ++i) { double d; Check(native_settings::Step(n, i % 2 ? 1 : i < 30, to), r.key + " goes on"); n.cur = to; if (r.hasRange && settings_model::ToNumber(to, d)) Check(d >= r.rmin - 1e-9 && d <= r.rmax + 1e-9, r.key + " stays in its range: " + to); }
    }

    static Arena arena;
    static Entered was[5];
    const char* const names[5] = { "pc_options_video", "pc_options_audio", "pc_options_controls", "pc_options_voice", "pc_options_chat" };
    native_menu::Menu* video = known(names[0] + end);
    if (!video) { printf("no Options in this file\n"); return 1; }
    static SettingsPage page;
    Check(Build(arena, video, ("ncp_settings" + end).c_str(), (names[0] + end).c_str(), titles, page), "the page is built");
    if (!page.menu) return 1;
    if (c > 4) { g = fopen(v[4], "w"); fputs("{\"before\":{", g); Out(video); fputs("},\"after\":{", g); }
    for (int i = 0; i < 5; ++i) {
        native_menu::Menu* m = known(names[i] + end);
        if (!m) { printf("%s%s is not in this file\n", names[i], end.c_str()); continue; }
        const int before = m->count, old = Rows(m);
        Check(Enter(arena, m, "NCP SETTINGS", "\"play\" \"mouse_click\" ; \"close\" \"self\" ; \"open\" \"ncp_settings" + end + "\" ; ", was[i]), std::string("entry in ") + names[i]);
        Check(Rows(m) == old + 1 && m->count > before, std::string("one more entry in ") + names[i]);
        const native_menu::Item* n = m->items[Find(m, std::string(kList) + "_" + std::to_string(old))];
        const native_menu::Item* p = m->items[Find(m, std::string(kList) + "_" + std::to_string(old - 1))];
        Check(n->window.rect.y == p->window.rect.y + 20, "it stands right below the last one");
        printf("%s%s: %d things, now %d; entry %d at %g\n", names[i], end.c_str(), before, m->count, old, n->window.rect.y);
    }

    std::set<std::string> have; for (int i = 0; i < page.menu->count; ++i) { const auto* t = page.menu->items[i]; Check(t->parent == page.menu, "every thing belongs to our page"); if (Name(t)[0]) have.insert(Name(t)); Check(!strstr(Name(t), "OPTIONS_LIST") && !strstr(Name(t), "color_blind"), std::string("no name of the original is left: ") + Name(t)); }
    unsigned number = 100;
    for (int t = 0; t < page.topics; ++t) {
        const int n = static_cast<int>(topics[t].rows.size());
        Use(page, n, t);
        for (int r = 0; r < kRows; ++r) Check(((page.row[r]->window.flags & kVisible) != 0) == (r < n), "rows in use are the ones that show");
        for (int r = 0; r < n; ++r) {
            const Key* k = page.row[r]->onKey;
            Check(std::string(Action(k, kKeyDown)).find("NCP_SET_" + std::to_string(r + 1 < n ? r + 1 : 0) + "\"") != std::string::npos, "down stays on the page");
            Check(std::string(Action(k, kKeyUp)).find("NCP_SET_" + std::to_string(r ? r - 1 : n - 1) + "\"") != std::string::npos, "up stays on the page");
            Check(std::string(Action(k, kKeyEscape)).find("NCP_LIST_" + std::to_string(t) + "\"") != std::string::npos, "B goes back to the topic");
            for (int w = 0; w < 2; ++w) { Ask(page, r, w, ++number); Check(std::string(Action(k, w ? kKeyRight : kKeyLeft)).find(std::string("set ncp_menu_ask ") + (w ? "n_" : "p_") + std::to_string(r) + "_" + std::to_string(number)) != std::string::npos, "left and right ask for the row"); }
            Check(page.row[r]->action == page.askSet[r][1], "A goes on to the next value");
        }
    }
    // the sliders: the game's own kind, each with a variable of its own, lighting its row up, with the row's keys
    std::set<std::string> knobs; int sliders = 0, binds = 0;
    for (int r = 0; r < kRows; ++r) { const auto* z = page.slider[r]; Check(z->type == kSliderType && z->dvar && knobs.insert(z->dvar).second && z->data == page.slide[r], "a slider of its own"); Check(z->onKey == page.row[r]->onKey, "with the row's keys"); const std::string on = z->onFocus && z->onFocus->count ? z->onFocus->list[0]->script : ""; Check(on.find("NCP_SET_" + std::to_string(r) + "\"") != std::string::npos && on.find("\"self\"") == std::string::npos, "it lights its row up: " + on); Check(std::string(page.menu->data->onOpen->list[page.menu->data->onOpen->count - 1]->script).find("set " + std::string(z->dvar) + " 0") != std::string::npos, "its variable is made when the page opens"); }
    for (int t = 0; t < page.topics; ++t) {
        for (size_t r = 0; r < topics[t].rows.size(); ++r) { double a = 0, b = 0, s = 0; const bool on = native_settings::Slides(rows[topics[t].rows[r]], a, b, s); Slide(page, static_cast<int>(r), on, a, b); sliders += on; binds += native_settings::IsBind(rows[topics[t].rows[r]]); if (on) { double v = 0; settings_model::ToNumber(rows[topics[t].rows[r]].cur, v); Check(a < b && v >= a && v <= b && s > 0, "the value is on the slider"); settings_model::Row n = rows[topics[t].rows[r]]; for (int i = 0; i <= 40; ++i) { double d = 0; const std::string at = native_settings::Stop(n, a + (b - a) * i / 40); Check(settings_model::ToNumber(at, d) && d >= a - 1e-6 && d <= b + 1e-6, n.key + " dragged to " + at); } } }
        Use(page, static_cast<int>(topics[t].rows.size()), t);
        for (int r = 0; r < kRows; ++r) Check(((page.slider[r]->window.flags & kVisible) != 0) == (r < static_cast<int>(topics[t].rows.size()) && page.slides[r]), "a slider shows where there is one");
    }
    Check(sliders > 25 && binds == 12, "sliders and buttons are there"); printf("%d sliders, %d buttons\n", sliders, binds);
    for (const auto& k : native_settings::kKnown) { bool there = false; for (const auto& r : rows) there = there || (r.key == k.key && r.section == k.section); Check(there, std::string("in the settings file: ") + k.key); Check(strlen(k.label) <= 32, std::string("fits: ") + k.label); }
    for (int t = 0; t < page.topics; ++t) Check(have.count("NCP_LIST_" + std::to_string(t)) == 1, "every topic has its entry");
    // as somebody would see it: a page of video settings, the third row chosen
    int look = 0; if (c > 5) for (int t = 0; t < page.topics; ++t) if (topics[t].title == v[5]) look = t;
    for (size_t r = 0; r < topics[look].rows.size(); ++r) { double a = 0, b = 0, s = 0; const bool on = native_settings::Slides(rows[topics[look].rows[r]], a, b, s); Slide(page, static_cast<int>(r), on, a, b); }
    Use(page, static_cast<int>(topics[look].rows.size()), look); page.title.Say(topics[look].title);
    for (size_t r = 0; r < topics[look].rows.size(); ++r) { page.names[r].Say(native_settings::Caption(rows[topics[look].rows[r]])); page.values[r].Say(native_settings::Value(rows[topics[look].rows[r]])); }
    page.about.Say(native_settings::About(rows[topics[look].rows[2]]));
    if (g) { Out(video); fputs(",\n", g); Out(page.menu); fputs("}}", g); fclose(g); }
    for (Entered& w : was) { native_menu::Menu* m = w.menu; const int n = w.count; Leave(w); if (m) Check(m->count == n, "taken out again, the page is as it was"); }
    printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
