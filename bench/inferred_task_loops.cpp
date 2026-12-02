//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// How long hpx::for_each takes with the plugin's estimate: for loop bodies
// of different costs and loops of different lengths, the median time of the
// loop with
//
//   par       hpx::execution::par
//   inferred  par.with(task_size_chunk_size()) and inferred_task(body)
//   timed     par.with(task_size_chunk_size()) and timed_task(body, t), with
//             t the time of a call measured on one core before
//
// The loops run many times in the same process, so that HPX's worker threads
// are running when a loop starts. Run it with one thread per core, for
// instance bench/inferred_task_loops --hpx:threads=8.

#include <hpx/algorithm.hpp>
#include <hpx/compiler/inferred_task.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <type_traits>
#include <vector>

namespace {

    // 128 MiB, far more than the caches hold
    std::vector<std::uint32_t> table;
    constexpr std::uint32_t table_mask = (1u << 25) - 1;

    template <typename Run>
    double median_us(Run&& run, int const repetitions)
    {
        std::vector<double> times;
        run();
        for (int r = 0; r != repetitions; ++r)
        {
            auto const start = std::chrono::steady_clock::now();
            run();
            auto const stop = std::chrono::steady_clock::now();
            times.push_back(
                std::chrono::duration<double, std::micro>(stop - start)
                    .count());
        }
        std::nth_element(
            times.begin(), times.begin() + repetitions / 2, times.end());
        return times[repetitions / 2];
    }

    template <typename T, typename Body>
    void compare(char const* name, std::size_t const n, T const init, Body body,
        int const repetitions)
    {
        std::vector<T> v(n, init);
        if constexpr (std::is_same_v<T, std::uint32_t>)
        {
            for (std::size_t i = 0; i != n; ++i)
            {
                v[i] = static_cast<std::uint32_t>(i * 2654435761u);
            }
        }

        auto serial = [&] {
            for (auto& x : v)
            {
                body(x);
            }
        };
        double const call_ns =
            median_us(serial, 5) * 1000.0 / static_cast<double>(n);

        namespace ex = hpx::execution;
        auto const policy =
            ex::par.with(ex::experimental::task_size_chunk_size());
        auto const inferred = hpx::compiler::inferred_task(body);
        auto const timed = hpx::timed_task(body,
            std::chrono::nanoseconds(
                static_cast<long long>(std::ceil(call_ns))));

        double const par_us =
            median_us([&] { hpx::for_each(ex::par, v.begin(), v.end(), body); },
                repetitions);
        double const inferred_us = median_us(
            [&] { hpx::for_each(policy, v.begin(), v.end(), inferred); },
            repetitions);
        double const timed_us =
            median_us([&] { hpx::for_each(policy, v.begin(), v.end(), timed); },
                repetitions);

        double const estimate_ns =
            static_cast<double>(
                hpx::traits::get_task_time<decltype(inferred)>::call(inferred)
                    .count()) /
            1000.0;
        std::printf("%-15s %8zu %9.1f %9.1f %11.1f %11.1f %11.1f\n", name, n,
            call_ns, estimate_ns, par_us, inferred_us, timed_us);
    }
}    // namespace

int hpx_main()
{
    table.resize(std::size_t(1) << 25);
    std::iota(table.begin(), table.end(), 0u);
    for (std::size_t i = table.size() - 1; i > 0; --i)
    {
        std::swap(table[i], table[(i * 2654435761u) % (i + 1)]);
    }

    auto cheap = [](double& x) { x = 2.0 * x + 1.0; };
    auto sine = [](double& x) { x = std::sin(x) * 2.0; };
    auto inner_loop = [](double& x) {
        double s = 0.0;
        for (int k = 0; k != 256; ++k)
        {
            s += x / static_cast<double>(k + 1);
        }
        x = s * 1e-3;
    };
    // four dependent loads from the table: no estimate
    auto gather = [](std::uint32_t& i) {
        std::uint32_t const* t = table.data();
        i = t[t[t[t[i & table_mask] & table_mask] & table_mask] & table_mask];
    };

    std::printf("%-15s %8s %9s %9s %11s %11s %11s\n", "body", "n", "call ns",
        "estim. ns", "par us", "inferred us", "timed us");
    for (std::size_t n : {100, 1000, 10000, 1000000})
    {
        compare("2x+1", n, 0.5, cheap, n < 100000 ? 2000 : 50);
    }
    for (std::size_t n : {100, 1000, 10000, 1000000})
    {
        compare("sin", n, 0.5, sine, n < 100000 ? 2000 : 50);
    }
    for (std::size_t n : {10, 100, 10000})
    {
        compare("inner loop 256", n, 0.5, inner_loop, n < 1000 ? 2000 : 50);
    }
    for (std::size_t n : {100, 1000, 100000})
    {
        compare("4 random loads", n, 7u, gather, n < 10000 ? 500 : 20);
    }
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}
