// Offline test of the short messages' queue (src/short_messages.h). Run by tools/run_offline_tests.bat.
#include <cstdio>
#include "../src/short_messages.h"
using namespace short_messages;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { ++bad; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
int main()
{
    CHECK(SameButNumbers("Downloading 9%", "Downloading 10%")); CHECK(SameButNumbers("a", "a")); CHECK(!SameButNumbers("Wave 1", "Wave"));
    CHECK(!SameButNumbers("Saved", "Saved.")); CHECK(!SameButNumbers("1", "")); CHECK(SameButNumbers("", "")); CHECK(!SameButNumbers("x1y", "x1z")); CHECK(SameButNumbers("3 of 12", "4 of 12"));
    static Queue q; static Item i; CHECK(!q.Take(i));
    q.Add("one", 5000, 1); q.Add("two 10%", 4000, 2); q.Add("three", 3000, 0); q.Add("two 20%", 4000, 2); CHECK(q.Count() == 3);
    q.AddFirst("zero", 900, 3);
    CHECK(q.Take(i) && !strcmp(i.text, "zero") && i.ms == 900 && i.style == 3); CHECK(q.Take(i) && !strcmp(i.text, "one")); CHECK(q.Take(i) && !strcmp(i.text, "two 20%")); CHECK(q.Take(i) && !strcmp(i.text, "three")); CHECK(!q.Take(i));
    char t[32]; for (int k = 0; k < 40; ++k) { sprintf(t, "m%c%c", 'a' + k / 26, 'a' + k % 26); q.Add(t, 1000, 0); } CHECK(q.Count() == Queue::kMost); q.AddFirst("first", 1, 0); CHECK(q.Count() == Queue::kMost);
    CHECK(q.Take(i) && !strcmp(i.text, "first")); CHECK(q.Take(i) && !strcmp(i.text, "may")); // the oldest had gone
    static char big[2000]; memset(big, 'x', sizeof(big) - 1); static Queue r; r.Add(big, 1000, 0); CHECK(r.Take(i) && strlen(i.text) == sizeof(i.text) - 1);
    CHECK(ReadingMs("short", 9000) < 2100); CHECK(ReadingMs("short", 500) == 500); CHECK(ReadingMs(big, 9000) == 9000);
    printf(bad ? "short messages: FAILED\n" : "short messages: all passed\n"); return bad;
}
