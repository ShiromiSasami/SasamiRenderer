#pragma once

#include <cstdint>
#include <cstring>

namespace SasamiEngine::Renderer::VirtualShadow
{
    // Integer helpers for clipmap level selection, written so the GPU twin
    // (Shaders/Compute/Shadow/VirtualShadowPages_CS.hlsl) computes the same level bit for bit:
    // no log2 / sqrt approximations, only the float's exponent field.

    // ceil(log2(x)) for a positive normal float, exactly: x = m * 2^e with m in [1, 2), so the
    // result is e for an exact power of two and e + 1 otherwise.
    inline int CeilLog2Exact(float x)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &x, sizeof(bits));
        const int exponent = static_cast<int>((bits >> 23) & 0xFFu) - 127;
        return (bits & 0x7FFFFFu) != 0 ? exponent + 1 : exponent;
    }

    // ceil(n / 2) for any int (C++ division truncates toward zero).
    inline int CeilHalf(int n)
    {
        return n >= 0 ? (n + 1) / 2 : -((-n) / 2);
    }

    // Smallest integer l with 2^l >= sqrt(squared), i.e. ceil(log2(sqrt(squared))): 4^l >= squared
    // <=> 2l >= log2(squared) <=> 2l >= ceil(log2(squared)).
    inline int CeilLog2OfSqrt(float squared)
    {
        return CeilHalf(CeilLog2Exact(squared));
    }
}

namespace SasamiEngine { using namespace Renderer; }
