//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// vector_pack_mask_to_bits and vector_pack_mask_from_bits against a lane by lane
// loop, for all value types, ABIs and sizes the SIMD types of libstdc++ have
#include <hpx/config.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_mask_bits.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <experimental/simd>
#include <random>
#include <utility>

namespace stdx = std::experimental;
namespace tr = hpx::parallel::traits;

static std::size_t checks = 0, errors = 0, masks = 0, largest = 0;

template <typename Mask>
void check(std::uint64_t const pattern)
{
    constexpr std::size_t n = Mask::size();
    Mask m(false);
    std::uint64_t expected = 0;
    for (std::size_t i = 0; i != n; ++i)
    {
        bool const b = ((pattern >> i) & 1) != 0;
        m[i] = b;
        expected |= static_cast<std::uint64_t>(b) << i;
    }
    ++checks;
    if (tr::vector_pack_mask_to_bits(m) != expected)
        ++errors;
    Mask const back = tr::vector_pack_mask_from_bits<Mask>(expected);
    for (std::size_t i = 0; i != n; ++i)
        if (back[i] != m[i])
            ++errors;
}

template <typename T, typename Abi>
void test()
{
    using mask = stdx::simd_mask<T, Abi>;
    if constexpr (std::is_default_constructible_v<mask>)
    {
        constexpr std::size_t n = mask::size();
        static_assert(n <= 64);
        ++masks;
        largest = n > largest ? n : largest;
        check<mask>(0);
        check<mask>(~std::uint64_t(0));
        for (std::size_t i = 0; i != n; ++i)
        {
            check<mask>(std::uint64_t(1) << i);
            check<mask>(~(std::uint64_t(1) << i));
        }
        if constexpr (n <= 12)
            for (std::uint64_t p = 0; p != (std::uint64_t(1) << n); ++p)
                check<mask>(p);
        std::mt19937_64 gen(42);
        for (int i = 0; i != 2000; ++i)
            check<mask>(gen());
    }
}

template <typename T, std::size_t... Is>
void fixed(std::index_sequence<Is...>)
{
    (test<T, stdx::simd_abi::fixed_size<Is + 1>>(), ...);
}

template <typename T>
void all()
{
    test<T, stdx::simd_abi::scalar>();
    test<T, stdx::simd_abi::native<T>>();
    test<T, stdx::simd_abi::compatible<T>>();
#if defined(__SSE2__)
    test<T, stdx::simd_abi::__sse>();
#endif
#if defined(__AVX2__)
    test<T, stdx::simd_abi::__avx>();
#endif
#if defined(__AVX512BW__)
    test<T, stdx::simd_abi::__avx512>();
#endif
    fixed<T>(std::make_index_sequence<32>());
}

int main()
{
    all<std::int8_t>();
    all<std::uint8_t>();
    all<char>();
    all<std::int16_t>();
    all<std::uint16_t>();
    all<int>();
    all<unsigned>();
    all<std::int64_t>();
    all<std::uint64_t>();
    all<float>();
    all<double>();
    std::printf("%zu mask types, largest %zu lanes, %zu checks, %zu errors\n",
        masks, largest, checks, errors);
    return errors != 0;
}
