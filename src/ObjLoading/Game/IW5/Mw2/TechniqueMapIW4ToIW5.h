#pragma once

#include <cstddef>

namespace IW5::mw2
{
    // MW3 x64 fork: technique slot mapping MW2 (IW4, 48 slots) -> MW3 (IW5, 54 slots).
    //
    // Derived from data, not guessed: 275 technique sets that exist with the same name in MW2 (common, so_ghillies,
    // estate, favela, oilrig, code_post_gfx) and MW3 x64 (common, common_survival, code_post_gfx, paris_a, dubai,
    // london, so_survival_mp_dome, mp_dome) were compared slot by slot, counting only technique names that are
    // unique in both sets (e.g. LIT_OMNI 19 -> 21 in 112 sets, LIGHT_SPOT 37 -> 41 in 130, WIREFRAME_SOLID 44 -> 49
    // in 218, DEBUG_BUMPMAP 46 -> 52 in 134).
    // MW3 slots without an MW2 source, identified by their technique names in MW3:
    //   19/20 lit spot shadow cucoloris (+dfog) "lp_hsm_spot_cuc_*", 35/36 the same instanced "lp_hsm_i_spot_cuc_*",
    //   44 light spot shadow cucoloris "l_spot_shad_cuc_*", 51 thermal "thermal_dtex".
    inline constexpr size_t IW4_TECHNIQUE_COUNT = 48;
    inline constexpr size_t IW5_TECHNIQUE_COUNT = 54;

    constexpr size_t Iw4ToIw5TechniqueIndex(const size_t iw4)
    {
        if (iw4 <= 18)
            return iw4; // depth prepass .. lit spot shadow dfog
        if (iw4 <= 32)
            return iw4 + 2; // lit omni .. lit instanced spot shadow dfog
        if (iw4 <= 39)
            return iw4 + 4; // lit instanced omni .. light spot shadow
        if (iw4 <= 45)
            return iw4 + 5; // fakelight normal .. wireframe shaded
        return iw4 + 6;     // debug bumpmap (instanced)
    }

    // For MW3-only slots: the MW3 slot whose MW2 technique is the closest replacement, or -1 for none.
    constexpr int Iw5FallbackSlot(const size_t iw5)
    {
        switch (iw5)
        {
        case 19:
            return 17; // spot shadow cucoloris -> spot shadow
        case 20:
            return 18;
        case 35:
            return 33; // instanced spot shadow cucoloris -> instanced spot shadow
        case 36:
            return 34;
        case 44:
            return 43; // light spot shadow cucoloris -> light spot shadow
        default:
            return -1; // thermal (51): no MW2 equivalent
        }
    }
} // namespace IW5::mw2
