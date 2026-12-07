#pragma once

#include "IW5_Assets.h"
#include "Utils/MemoryManager.h"

#include <vector>

namespace IW5
{
    // MW3 x64 fork: water H0 is one complex_s array in MW3 x86 and two float arrays (H0X/H0Y) in MW3 x64.
    // The material json always stores it as the interleaved complex_s array.
    inline std::vector<complex_s> GetWaterH0(const water_t& water)
    {
        std::vector<complex_s> h0;
        const auto count = water.M > 0 && water.N > 0 ? static_cast<size_t>(water.M * water.N) : 0u;
#ifdef ARCH_x64
        if (!water.H0X || !water.H0Y)
            return h0;
        h0.resize(count);
        for (auto i = 0u; i < count; i++)
        {
            h0[i].real = water.H0X[i];
            h0[i].imag = water.H0Y[i];
        }
#else
        if (!water.H0)
            return h0;
        h0.assign(water.H0, water.H0 + count);
#endif
        return h0;
    }

    inline void SetWaterH0(water_t& water, const std::vector<complex_s>& h0, MemoryManager& memory)
    {
#ifdef ARCH_x64
        water.H0X = memory.Alloc<float>(h0.size());
        water.H0Y = memory.Alloc<float>(h0.size());
        for (auto i = 0u; i < h0.size(); i++)
        {
            water.H0X[i] = h0[i].real;
            water.H0Y[i] = h0[i].imag;
        }
#else
        water.H0 = memory.Alloc<complex_s>(h0.size());
        for (auto i = 0u; i < h0.size(); i++)
            water.H0[i] = h0[i];
#endif
    }
} // namespace IW5
