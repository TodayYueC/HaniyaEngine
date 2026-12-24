#pragma once
// The rounds of SHA-256 with the instructions that processors have for them since about 2017 (Ryzen, Ice Lake): several times as fast.
#include <cstddef>
#include <cstdint>
#if defined(_MSC_VER) && defined(_M_X64)
#include <immintrin.h>
#include <intrin.h>
#define HANIYA_SHA_TARGET
#elif defined(__x86_64__)
#include <cpuid.h>
#include <immintrin.h>
#define HANIYA_SHA_TARGET __attribute__((target("sha,sse4.1")))
#endif

#if defined(HANIYA_SHA_TARGET)
namespace haniya::base {
inline bool shaInstructions() {
    int seven[4]{}, one[4]{};
#if defined(_MSC_VER)
    __cpuid(one, 0);
    if (one[0] < 7) return false;
    __cpuidex(seven, 7, 0);
    __cpuid(one, 1);
#else
    unsigned a, b, c, d;
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d)) return false;
    seven[1] = int(b);
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    one[2] = int(c);
#endif
    return (seven[1] >> 29 & 1) && (one[2] >> 19 & 1);
}

HANIYA_SHA_TARGET inline void shaBlocks(std::uint32_t* state, const std::uint32_t* constants, const std::uint8_t* data, std::size_t count) {
    const __m128i swap = _mm_set_epi64x(0x0c0d0e0f08090a0bll, 0x0405060700010203ll);
    const auto load = [](const void* at) { return _mm_loadu_si128(static_cast<const __m128i*>(at)); };
    // The instructions keep a, b, e, f in one register and c, d, g, h in the other.
    const __m128i cdab = _mm_shuffle_epi32(load(state), 0xb1), efgh = _mm_shuffle_epi32(load(state + 4), 0x1b);
    __m128i abef = _mm_alignr_epi8(cdab, efgh, 8), cdgh = _mm_blend_epi16(efgh, cdab, 0xf0);
    for (; count; --count, data += 64) {
        const __m128i abefBefore = abef, cdghBefore = cdgh;
        __m128i w[4];
        for (int i = 0; i < 16; ++i) {
            auto& now = w[i & 3];
            if (i < 4) now = _mm_shuffle_epi8(load(data + 16 * i), swap);
            else now = _mm_sha256msg2_epu32(_mm_add_epi32(_mm_sha256msg1_epu32(now, w[(i + 1) & 3]), _mm_alignr_epi8(w[(i + 3) & 3], w[(i + 2) & 3], 4)), w[(i + 3) & 3]);
            const __m128i rounds = _mm_add_epi32(now, load(constants + 4 * i));
            cdgh = _mm_sha256rnds2_epu32(cdgh, abef, rounds);
            abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(rounds, 0x0e));
        }
        abef = _mm_add_epi32(abef, abefBefore);
        cdgh = _mm_add_epi32(cdgh, cdghBefore);
    }
    const __m128i feba = _mm_shuffle_epi32(abef, 0x1b), dchg = _mm_shuffle_epi32(cdgh, 0xb1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state), _mm_blend_epi16(feba, dchg, 0xf0));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state + 4), _mm_alignr_epi8(dchg, feba, 8));
}
}  // namespace haniya::base
#endif
