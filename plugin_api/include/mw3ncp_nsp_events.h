// mw3ncp_nsp_events.h -- what the netcode security plugin (mw32011nsp_security.dll) puts on the plugin bus.
//
// Other plugins and the main mod can use it without linking anything: subscribe to the topic with
// PluginMessageSubscribe, read the stats blob with SharedBlobGet. Both exist only while NSP and the main mod
// are both loaded; NSP works the same without either (it just publishes nothing).
//
//   topic  "nsp.event"  -- one MW3NCP_NspEvent each time a protection acts. Rate limited to a few a second
//                          per kind; the counts in nsp.stats are exact.
//   blob   "nsp.stats"  -- one MW3NCP_NspStats, rewritten whenever an event is published.
//
// 2026-12-12.
#pragma once

#define MW3NCP_TOPIC_NSP_EVENT "nsp.event"
#define MW3NCP_BLOB_NSP_STATS "nsp.stats"

enum MW3NCP_NspEventKind {
    MW3NCP_NSP_P2P_CLAMP = 1,            // Steam P2P read size larger than the real buffer (a = original size, b = clamped size)
    MW3NCP_NSP_MATCHDATADONE_CLAMP = 2,  // matchdatadone length over the real buffer (a = original, b = clamped)
    MW3NCP_NSP_MEMBERJOIN_CLAMP = 3,     // memberjoin length over the real buffer (a = original, b = clamped)
    MW3NCP_NSP_FRAGMENT_BLOCKED = 4,     // fragment reassembly write outside its buffer (a = original, b = allowed, 0 = refused)
    MW3NCP_NSP_UNSCOPED_BOUND = 5,       // a copy that would run past its memory region (a = length, b = bytes left)
    MW3NCP_NSP_FIREWALL_OVER_LIMIT = 6,  // rate limit exceeded (a = rule: 0 getinfo, 1 getchallenge, 2 mrules; b = 1 if dropped)
    MW3NCP_NSP_KIND_COUNT = 7
};

struct MW3NCP_NspEvent {
    unsigned int structSize;   // sizeof(MW3NCP_NspEvent)
    unsigned int kind;         // MW3NCP_NspEventKind
    int a;
    int b;
    unsigned int enforced;     // 1 if the packet or copy was actually changed or dropped, 0 if only logged
    unsigned int totalOfKind;  // how many of this kind so far this session
};

struct MW3NCP_NspStats {
    unsigned int structSize;                          // sizeof(MW3NCP_NspStats)
    unsigned int counts[MW3NCP_NSP_KIND_COUNT];       // events seen, indexed by kind (index 0 unused)
    unsigned int enforcedCounts[MW3NCP_NSP_KIND_COUNT];
};
