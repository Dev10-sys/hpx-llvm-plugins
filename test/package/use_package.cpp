//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Built with the target HPXLLVMPlugins::task_size, so the plugin is loaded and
// task_timing.hpp is included: the loop body has an estimate, with
// inferred_task and without it.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>

#include <hpx/compiler/inferred_task.hpp>

#include <cstdio>
#include <vector>

int hpx_main()
{
    auto body =
        hpx::compiler::inferred_task([](double& x) { x = 2.0 * x + 1.0; });
    std::vector<double> v(1000, 1.0);
    hpx::for_each(hpx::execution::par.with(
                      hpx::execution::experimental::task_size_chunk_size()),
        v.begin(), v.end(), body);

    auto const time =
        hpx::traits::get_task_time<decltype(body)>::call(body).count();

    // what the algorithms ask a function that is not wrapped
    auto const generic = [](auto& x) { x = 2.0 * x + 1.0; };
    auto const generic_time =
        hpx::traits::get_task_timing_for<decltype(generic), double&>::call(
            generic)
            .time.count();

    std::printf("estimates: %lld ps, %lld ps\n", static_cast<long long>(time),
        static_cast<long long>(generic_time));
    hpx::local::finalize();
    return time > 0 && generic_time > 0 && v[0] == 3.0 ? 0 : 1;
}

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}
