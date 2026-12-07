#pragma once

#include "Zone/Zone.h"

namespace diag
{
    // MW3 x64 fork, diagnostics: with the environment variable OAT_TECHSET_INFO set, prints every technique set of a
    // loaded IW4/IW5 zone as "TS <techset> <index>=<technique name> ...". Used to derive the MW2 -> MW3 technique
    // index table from techsets that exist in both games.
    bool IsTechsetInfoRequested();
    void PrintTechsetInfo(const Zone& zone);
} // namespace diag
