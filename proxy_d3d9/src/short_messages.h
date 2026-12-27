// The short messages at the top of the screen (ShowOverlayMessage), one after the other. Until 2026-12-27 a new one took the
// place of the one being read, and while a notice waited for an answer they were lost without a word. Plain memory only: used
// under overlay_hud.cpp's lock, also from DllMain. Tested by proxy_d3d9/tests/short_messages_test.cpp.
#pragma once
#include <cstring>

namespace short_messages {

struct Item { char text[512]; unsigned long ms; int style; };

// "Downloading 41%" and "Downloading 42%" are one message that changes, not two.
inline bool SameButNumbers(const char* a, const char* b)
{
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    for (;;) {
        const bool da = digit(*a), db = digit(*b);
        while (digit(*a)) ++a;
        while (digit(*b)) ++b;
        if (da != db || *a != *b) return false;
        if (!*a) return true;
        ++a;
        ++b;
    }
}

class Queue {
public:
    static constexpr int kMost = 16;
    int Count() const { return count_; }
    // One that is only a newer state of a waiting one takes its place in the row. With the row full the oldest goes.
    void Add(const char* text, unsigned long ms, int style)
    {
        for (int i = 0; i < count_; ++i) if (SameButNumbers(items_[i].text, text)) { Set(items_[i], text, ms, style); return; }
        if (count_ == kMost) Remove(0);
        Set(items_[count_++], text, ms, style);
    }
    void AddFirst(const char* text, unsigned long ms, int style) // one that a notice interrupted
    {
        if (count_ == kMost) --count_;
        memmove(items_ + 1, items_, sizeof(Item) * static_cast<size_t>(count_));
        Set(items_[0], text, ms, style);
        ++count_;
    }
    bool Take(Item& out)
    {
        if (!count_) return false;
        out = items_[0];
        Remove(0);
        return true;
    }

private:
    static void Set(Item& i, const char* text, unsigned long ms, int style)
    {
        size_t n = 0;
        for (; text[n] && n < sizeof(i.text) - 1; ++n) i.text[n] = text[n];
        i.text[n] = 0;
        i.ms = ms;
        i.style = style;
    }
    void Remove(int at) { memmove(items_ + at, items_ + at + 1, sizeof(Item) * static_cast<size_t>(count_ - at - 1)); --count_; }
    Item items_[kMost] = {};
    int count_ = 0;
};

// How long one stays when others wait: long enough to read, never longer than it asked for.
inline unsigned long ReadingMs(const char* text, unsigned long ms)
{
    const unsigned long read = 1800ul + 45ul * static_cast<unsigned long>(strlen(text));
    return read < ms ? read : ms;
}

} // namespace short_messages
