// Several plugins on one game function (Process API 3). MinHook takes one hook per function, so a second plugin asking
// for the same one used to be refused. Here MinHook jumps to a small stub of ours, and the stub to the newest detour;
// what each plugin gets as its "original" is a stub too, leading to the next older detour and at last to the game's own
// code. Taking one out only turns the stubs around: nothing is ever written into a plugin's own memory again, and no
// stub is ever freed, so a thread that is just inside one stays safe.
#pragma once
#include <windows.h>
#include <mutex>
#include <vector>
#include "MinHook.h"

namespace ncp_loader {

class HookChains {
public:
    // owner: the module the call came from. One hook per plugin and function. MH_OK or why not.
    MH_STATUS Install(void* target, void* detour, void** outOriginal, HMODULE owner)
    {
        std::lock_guard<std::mutex> hold(m_);
        Chain* c = Find(target);
        if (c && FindLink(*c, owner)) return MH_ERROR_ALREADY_CREATED;
        if (!c) {
            Chain n;
            n.target = target;
            n.head = NewStub(nullptr);
            if (!n.head) return MH_ERROR_MEMORY_ALLOC;
            const MH_STATUS s = MH_CreateHook(target, n.head, &n.game);
            if (s != MH_OK) return s;
            Aim(n.head, n.game);
            chains_.push_back(n);
            c = &chains_.back();
        }
        Link l;
        l.owner = owner;
        l.detour = detour;
        l.next = NewStub(Top(*c)); // where it belongs from the start: a call still inside this plugin's last detour may use it at once
        if (!l.next) return MH_ERROR_MEMORY_ALLOC;
        if (outOriginal) *outOriginal = l.next; // before anything can call the detour
        c->links.push_back(l);
        Relink(*c);
        if (!c->enabled) {
            const MH_STATUS s = MH_EnableHook(target);
            if (s != MH_OK) { c->links.pop_back(); Relink(*c); return s; }
            c->enabled = true;
        }
        return MH_OK;
    }

    // The caller's own hook; one that was installed by somebody else is left alone.
    bool Remove(void* target, HMODULE owner)
    {
        std::lock_guard<std::mutex> hold(m_);
        Chain* c = Find(target);
        Link* l = c ? FindLink(*c, owner) : nullptr;
        if (!l) return false;
        c->links.erase(c->links.begin() + (l - c->links.data()));
        Relink(*c);
        if (c->links.empty() && c->enabled && MH_DisableHook(target) == MH_OK) c->enabled = false; // the game's own bytes are back
        return true;
    }

    bool Enable(void* target, bool on, HMODULE owner)
    {
        std::lock_guard<std::mutex> hold(m_);
        Chain* c = Find(target);
        Link* l = c ? FindLink(*c, owner) : nullptr;
        if (!l) return false;
        l->on = on;
        Relink(*c);
        return true;
    }

    // Everything of a plugin that is about to be unloaded.
    void RemoveAllOf(HMODULE owner)
    {
        std::vector<void*> targets;
        { std::lock_guard<std::mutex> hold(m_); for (Chain& c : chains_) if (FindLink(c, owner)) targets.push_back(c.target); }
        for (void* t : targets) Remove(t, owner);
    }

    size_t Count(void* target)
    {
        std::lock_guard<std::mutex> hold(m_);
        const Chain* c = Find(target);
        return c ? c->links.size() : 0;
    }

private:
    struct Link { HMODULE owner = nullptr; void* detour = nullptr; void* next = nullptr; bool on = true; };
    struct Chain { void* target = nullptr; void* head = nullptr; void* game = nullptr; bool enabled = false; std::vector<Link> links; };

    Chain* Find(void* target) { for (Chain& c : chains_) if (c.target == target) return &c; return nullptr; }
    static Link* FindLink(Chain& c, HMODULE owner) { for (Link& l : c.links) if (l.owner == owner) return &l; return nullptr; }

    static void* Top(const Chain& c) // what the head leads to
    {
        for (size_t i = c.links.size(); i-- > 0;) if (c.links[i].on) return c.links[i].detour;
        return c.game;
    }

    // Oldest first: each one's "original" leads to the newest older one that is on, the head to the newest of all.
    static void Relink(Chain& c)
    {
        void* below = c.game;
        for (Link& l : c.links) {
            Aim(l.next, below);
            if (l.on) below = l.detour;
        }
        Aim(c.head, below);
    }

    // jmp qword ptr [rip+2]; int3; int3; <address>. 16 bytes on a 16-byte line, so the address changes in one step.
    static constexpr size_t kStub = 16, kPage = 65536;
    void* NewStub(void* to)
    {
        if (!page_ || used_ + kStub > kPage) {
            page_ = static_cast<unsigned char*>(VirtualAlloc(nullptr, kPage, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
            used_ = 0;
            if (!page_) return nullptr;
        }
        unsigned char* s = page_ + used_;
        used_ += kStub;
        static const unsigned char code[8] = { 0xFF, 0x25, 0x02, 0x00, 0x00, 0x00, 0xCC, 0xCC };
        memcpy(s, code, sizeof(code));
        Aim(s, to);
        FlushInstructionCache(GetCurrentProcess(), s, kStub);
        return s;
    }
    static void Aim(void* stub, void* to) { InterlockedExchangePointer(reinterpret_cast<void* volatile*>(static_cast<unsigned char*>(stub) + 8), to); }

    std::mutex m_;
    std::vector<Chain> chains_;
    unsigned char* page_ = nullptr;
    size_t used_ = 0;
};

} // namespace ncp_loader
