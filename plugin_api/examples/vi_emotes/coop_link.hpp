// A line to the co-op partner's copy of this plugin, over Steam's peer-to-peer messages on a channel of our own.
// Both players mark themselves in the Steam lobby the game keeps for the session; without that mark nothing is sent.
#pragma once
#include <cstring>
#include "game.hpp"

namespace coop {

using game::u8;
typedef unsigned long long u64;

constexpr int kChannel = 7761;
inline const char kMark[] = "ncp_vi_emotes", kVersion[] = "2"; // raise the version when Wire changes

// Virtual functions by position, as in the game's own calls on the same interfaces.
template <class F> F Method(void* object, int index) { return reinterpret_cast<F>((*static_cast<void***>(object))[index]); }

class Link {
public:
    u64 partner = 0;

    // Call now and then: finds the partner, or notices that they left.
    void Refresh(bool wanted)
    {
        partner = 0;
        if (!Init()) return;
        u8* session = game::g_session ? *game::g_session : nullptr;
        const u64 lobby = session ? game::At<u64>(session, 0x178) : 0;
        void* rooms = lobby ? matchmaking_() : nullptr;
        void* user = lobby ? user_() : nullptr;
        if (!rooms || !user) return;
        u64 me = 0;
        Method<u64* (*)(void*, u64*)>(user, 2)(user, &me);
        const auto Mark = [&](u64 who) {
            const char* m = Method<const char* (*)(void*, u64, u64, const char*)>(rooms, 24)(rooms, lobby, who, kMark);
            return m ? m : "";
        };
        const char* mine = wanted ? kVersion : "";
        if (strcmp(Mark(me), mine)) Method<void (*)(void*, u64, const char*, const char*)>(rooms, 25)(rooms, lobby, kMark, mine);
        if (!wanted) return;
        const int members = Method<int (*)(void*, u64)>(rooms, 17)(rooms, lobby);
        for (int i = 0; i < members && i < 8; ++i) {
            u64 who = 0;
            Method<u64* (*)(void*, u64*, u64, int)>(rooms, 18)(rooms, &who, lobby, i);
            if (who && who != me && !strcmp(Mark(who), kVersion)) partner = who;
        }
    }
    void Send(const void* data, unsigned size, bool reliable)
    {
        void* net = partner ? networking_() : nullptr;
        if (net) Method<bool (*)(void*, u64, const void*, unsigned, int, int)>(net, 0)(net, partner, data, size, reliable ? 2 : 1, kChannel);
    }
    // The next message from the partner. 0 when there is none; messages from anybody else are dropped.
    unsigned Receive(void* data, unsigned room)
    {
        void* net = ready_ ? networking_() : nullptr;
        if (!net) return 0;
        for (int i = 0; i < 32; ++i) {
            unsigned size = 0;
            u64 from = 0;
            if (!Method<bool (*)(void*, unsigned*, int)>(net, 1)(net, &size, kChannel)) return 0;
            if (!Method<bool (*)(void*, void*, unsigned, unsigned*, u64*, int)>(net, 2)(net, data, room, &size, &from, kChannel)) return 0;
            if (partner && from == partner && size && size <= room) return size;
        }
        return 0;
    }

private:
    typedef void* (*Interface)();
    bool Init()
    {
        if (ready_ || tried_) return ready_;
        HMODULE steam = GetModuleHandleW(L"steam_api64.dll");
        if (!steam) return false;
        tried_ = true;
        matchmaking_ = reinterpret_cast<Interface>(GetProcAddress(steam, "SteamMatchmaking"));
        networking_ = reinterpret_cast<Interface>(GetProcAddress(steam, "SteamNetworking"));
        user_ = reinterpret_cast<Interface>(GetProcAddress(steam, "SteamUser"));
        return ready_ = matchmaking_ && networking_ && user_;
    }
    Interface matchmaking_ = nullptr, networking_ = nullptr, user_ = nullptr;
    bool ready_ = false, tried_ = false;
};

// Everything one player tells the other, whole each time, so a lost message does not matter.
enum { kEmoting = 1, kWalking = 2, kParty = 4 };
constexpr size_t kMaxId = 72;     // with its ending zero; media.hpp drops longer ids
constexpr int kMaxGuests = 500; // keeps a message within Steam's 1200 bytes
#pragma pack(push, 1)
struct Wire {
    char magic[4];
    unsigned sequence;
    u8 flags, control, partyOwner; // partyOwner: the slot of the player the party is around
    signed char forward, right;    // movement while walking
    float yaw, elapsed, partyElapsed;
    unsigned partySerial; // counts party changes; the highest wins
    char emote[kMaxId], party[kMaxId];
    unsigned short guestCount, guests[kMaxGuests]; // entity numbers, from the host
};
#pragma pack(pop)
constexpr unsigned kHeader = offsetof(Wire, guests);
static_assert(sizeof(Wire) <= 1200, "too large for one message");

// Nothing from the network is used before it passed this.
inline bool Valid(Wire& w, unsigned size)
{
    if (size < kHeader || memcmp(w.magic, "VIE2", 4) || w.guestCount > kMaxGuests || size != kHeader + w.guestCount * 2u) return false;
    if (w.control > 2 || w.partyOwner > 1 || w.partySerial > 1000000000u) return false;
    for (float f : { w.yaw, w.elapsed, w.partyElapsed }) if (!(f > -1e6f && f < 1e6f)) return false;
    if (w.elapsed < 0 || w.partyElapsed < 0) return false;
    w.emote[kMaxId - 1] = w.party[kMaxId - 1] = 0;
    w.forward = std::max<signed char>(w.forward, -127);
    w.right = std::max<signed char>(w.right, -127);
    return true;
}

} // namespace coop
