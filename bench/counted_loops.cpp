//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// How long loops with hpx::execution::par take whose body itself loops, over
// a length that is known only at run time. The plugin has an estimate for such
// a body only with the profile of a run of the program. The program is built
// three times:
//
//   counted_loops          without the plugin
//   counted_loops_count    with the counters of clang, for the profile
//   counted_loops_profile  with the plugin, HPX_COMPILER_ANNOTATIONS and the
//                          profile
//
// The arguments are the inner and the outer length, 1000 and 1000 by default.
// The estimates are for the lengths the profile was made with, which CMake
// makes with the defaults. It prints the median time in microseconds for each
// loop.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

    // The median of the times of run, for about 200 ms but at least 15 runs
    template <typename Run>
    double median_us(Run&& run)
    {
        using clock = std::chrono::steady_clock;
        using us = std::chrono::duration<double, std::micro>;

        for (int i = 0; i != 5; ++i)
        {
            run();
        }

        std::vector<double> times;
        auto const begin = clock::now();
        while (times.size() < 15 ||
            (us(clock::now() - begin).count() < 200000.0 &&
                times.size() < 20000))
        {
            auto const start = clock::now();
            run();
            times.push_back(us(clock::now() - start).count());
        }
        auto const middle =
            times.begin() + static_cast<std::ptrdiff_t>(times.size() / 2);
        std::nth_element(times.begin(), middle, times.end());
        return *middle;
    }

    template <typename Run>
    void report(char const* name, std::size_t const inner,
        std::size_t const outer, Run&& run)
    {
        std::printf("%s,%zu,%zu,%.2f\n", name, inner, outer, median_us(run));
        std::fflush(stdout);
    }

    int hpx_main(int argc, char* argv[])
    {
        std::size_t const inner = argc > 1 ? std::atoi(argv[1]) : 1000;
        std::size_t const outer = argc > 2 ? std::atoi(argv[2]) : 1000;
        auto const& par = hpx::execution::par;

        std::vector<double> matrix(inner * outer, 0.5);
        std::vector<double> x(inner, 2.0);
        std::vector<double> y(outer);
        report("matrix_vector", inner, outer, [&] {
            hpx::experimental::for_loop(
                par, std::size_t(0), outer, [&](std::size_t const i) {
                    double const* const row = matrix.data() + i * inner;
                    double sum = 0.0;
                    for (std::size_t j = 0; j != inner; ++j)
                    {
                        sum += row[j] * x[j];
                    }
                    y[i] = sum;
                });
        });

        std::vector<std::vector<double>> rows(
            outer, std::vector<double>(inner, 0.5));
        report("sum_of_rows", inner, outer, [&] {
            hpx::for_each(
                par, rows.begin(), rows.end(), [](std::vector<double>& row) {
                    double sum = 0.0;
                    for (double const v : row)
                    {
                        sum += v;
                    }
                    row[0] = 1e-3 * sum;
                });
        });
        // the number of iterations depends on the point as well
        std::vector<int> steps(outer);
        report("escape_time", inner, outer, [&] {
            hpx::experimental::for_loop(
                par, std::size_t(0), outer, [&](std::size_t const i) {
                    double const c =
                        -2.0 + 2.5 * static_cast<double>(i) / outer;
                    double re = 0.0;
                    double im = 0.0;
                    std::size_t n = 0;
                    while (n != inner && re * re + im * im < 4.0)
                    {
                        double const next = re * re - im * im + c;
                        im = 2.0 * re * im + 0.3;
                        re = next;
                        ++n;
                    }
                    steps[i] = static_cast<int>(n);
                });
        });

        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}
