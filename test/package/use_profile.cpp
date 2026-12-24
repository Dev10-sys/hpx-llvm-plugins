//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Built twice: with HPXLLVMPlugins::count_iterations, to count the iterations
// of its loops on the threads of HPX, and with HPXLLVMPlugins::task_size and
// the profile of that run, to estimate the loop body from the counts. The run
// that counts gets the argument "count" and has no estimate to check.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>

#include <hpx/compiler/inferred_task.hpp>

#include <cstddef>
#include <cstdio>
#include <vector>

int hpx_main(int argc, char*[])
{
    // a length the compiler can't know
    std::size_t const n = argc > 100 ? argc : 1000;
    std::vector<double> m(n * n, 1.0);
    std::vector<double> x(n, 2.0);
    std::vector<double> y(n);

    auto counted = hpx::compiler::inferred_task([&](std::size_t i) {
        double sum = 0.0;
        for (std::size_t j = 0; j != n; ++j)
            sum += m[i * n + j] * x[j];
        y[i] = sum;
    });
    auto constant = hpx::compiler::inferred_task([&](std::size_t i) {
        double sum = 0.0;
        for (std::size_t j = 0; j != 1000; ++j)
            sum += m[i * n + j] * x[j];
        y[i] = sum;
    });
    for (int i = 0; i != 20; ++i)
    {
        hpx::experimental::for_loop(
            hpx::execution::par, std::size_t(0), n, counted);
    }

    constant(0);

    bool const correct = y[n - 1] == 2.0 * static_cast<double>(n);
    double const estimate = static_cast<double>(
        hpx::traits::get_task_time<decltype(counted)>::call(counted).count());
    double const expected = static_cast<double>(
        hpx::traits::get_task_time<decltype(constant)>::call(constant).count());
    std::printf("estimate: %.0f ps, expected: %.0f ps\n", estimate, expected);
    bool const estimated = expected > 0.0 && estimate > 0.8 * expected &&
        estimate < 1.25 * expected;

    hpx::local::finalize();
    return correct && (estimated || argc > 1) ? 0 : 1;
}

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}
