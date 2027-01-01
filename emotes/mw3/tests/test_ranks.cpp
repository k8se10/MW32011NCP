// The engine's ranking of sounds, as it is in iw5sp.exe (0x14027ad90 and 0x14026fb00), against the emote music: once at the bottom as until v0.0.9, once as engine_sound.hpp does it now.
// cl /nologo /std:c++17 /EHsc /I"..\..\..\plugin_api\include" /I"..\..\..\plugin_api\examples\common" test_ranks.cpp /Fe:%TEMP%\test_ranks.exe ole32.lib xaudio2.lib
#define NOMINMAX
#include "../engine_sound.hpp"
#include <cstdio>
struct Sound { bool live; unsigned char rank; float asks, left, hushed = 0; }; // asks: +0x5c of its entry, what it takes from others; left: +0x60, what is left of it then
static float g_taken = 0;
static void Frame(Sound (&s)[esound::kVoices], float step)
{
    unsigned char most = 0; float asked = 0; for (const Sound& x : s) if (x.live && x.rank) { if (x.rank > most) { most = x.rank; asked = x.asks; } else if (x.rank == most && x.asks > asked) asked = x.asks; }
    g_taken = g_taken < asked ? std::min(asked, g_taken + step) : std::max(asked, g_taken - step);
    for (Sound& x : s) if (x.live) x.hushed = !most || most <= x.rank ? std::max(0.0f, x.hushed - step) : std::min(1.0f, x.hushed + step);
}
static float Loud(const Sound& x) { return (1 - g_taken) * x.left * x.hushed + (1 - x.hushed); }
int main()
{
    int bad = 0; for (int now = 0; now < 2; ++now) {
        Sound s[esound::kVoices] = {}; g_taken = 0; s[3] = { true, 0, 0, now ? 1.0f : 0.0f }; s[20] = { true, 40, .5f, .2f }; s[30] = { true, 10, .3f, .6f }; float music = 1, other = 1; // the music; the radio; a helicopter
        for (int f = 0; f < 240; ++f) { if (now) { s[3].rank = esound::Highest(3, [&](int i) { return s[i].live; }, [&](int i) { return s[i].rank; }); s[3].hushed = 0; } if (f == 120) s[20].live = false; Frame(s, 1 / 30.f); if (f > 30) { music = std::min(music, Loud(s[3])); } if (f == 239) other = Loud(s[30]); }
        printf("%s: the music goes down to %.0f %%, the helicopter is at %.0f %% once the radio is silent\n", now ? "now   " : "before", music * 100, other * 100); if (now) bad += music < .999f || other < .999f; else bad += music > .01f;
    }
    puts(bad ? "WRONG" : "good"); return bad;
}
