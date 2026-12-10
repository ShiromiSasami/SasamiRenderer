#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

#include <cstdint>

namespace SasamiEngine::inline Common::Math
{
    // PCG32 XSH RR (O'Neill 2014), seeded like pcg32_srandom_r(initState, initSeq). Deterministic.
    // The default initSeq gives the increment 1442695040888963407 (Knuth's MMIX constant).
    class Pcg32
    {
    public:
        static constexpr uint64_t DEFAULT_SEQUENCE = 0x0A02BDBF7BB3C0A7ull;

        explicit Pcg32(uint64_t initState, uint64_t initSeq = DEFAULT_SEQUENCE)
        {
            m_state = 0;
            m_inc = (initSeq << 1) | 1ull;
            Next();
            m_state += initState;
            Next();
        }

        uint32_t Next()
        {
            const uint64_t old = m_state;
            m_state = old * 6364136223846793005ull + m_inc;
            const uint32_t xorShifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
            const uint32_t rot = static_cast<uint32_t>(old >> 59u);
            return (xorShifted >> rot) | (xorShifted << ((32u - rot) & 31u));
        }

        // [0, 1) from the top 24 bits.
        float NextFloat() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }

        // [0, bound) by multiply-shift (Lemire), slightly biased for bounds that are not powers of two.
        uint32_t Below(uint32_t bound) { return static_cast<uint32_t>((static_cast<uint64_t>(Next()) * bound) >> 32); }

    private:
        uint64_t m_state = 0;
        uint64_t m_inc = 1;
    };
}
