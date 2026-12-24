//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// With the profile of a run of the program, loops whose length is known only
// at run time get an estimate from the iterations that were counted, here on
// several threads.

// REQUIRES: profile

// The counters of the front end of clang:
// RUN: %clangxx --target=%target -std=c++20 -O2 -pthread -I %inputs \
// RUN:   -fprofile-instr-generate -fprofile-update=atomic %s -o %t.instr
// RUN: env LLVM_PROFILE_FILE=%t.instr.profraw %t.instr train
// RUN: %llvm-profdata merge %t.instr.profraw -o %t.instr.profdata
// RUN: %clangxx --target=%target -std=c++20 -O2 -pthread -I %inputs \
// RUN:   -fprofile-instr-use=%t.instr.profdata %s -o %t.instr.use
// RUN: %t.instr.use | FileCheck %s

// The counters of LLVM, which are added after small functions are inlined
// unless that is disabled:
// RUN: %clangxx --target=%target -std=c++20 -O2 -pthread -I %inputs \
// RUN:   -fprofile-generate -fprofile-update=atomic \
// RUN:   -mllvm -disable-preinline %s -o %t.ir
// RUN: env LLVM_PROFILE_FILE=%t.ir.profraw %t.ir train
// RUN: %llvm-profdata merge %t.ir.profraw -o %t.ir.profdata
// RUN: %clangxx --target=%target -std=c++20 -O2 -pthread -I %inputs \
// RUN:   -fprofile-use=%t.ir.profdata -mllvm -disable-preinline %s \
// RUN:   -o %t.ir.use
// RUN: %t.ir.use | FileCheck %s

// CHECK: all checks passed

#include "task_time_query.hpp"

#include <thread>
#include <vector>

int main(int argc, char**)
{
    // values the compiler can't know
    int const n = argc > 100 ? argc : 1000;
    int const rows = argc > 100 ? argc : 20;
    std::vector<double> const y(n, 2.0);

    auto constant = [&](double* x) {
        for (int j = 0; j != 1000; ++j)
            x[j] = 0.5 * x[j] + y[j];
    };
    auto counted = [&](double* x) {
        for (int j = 0; j < n; ++j)
            x[j] = 0.5 * x[j] + y[j];
    };
    auto nested = [&](double* x) {
        for (int i = 0; i < rows; ++i)
            for (int j = 0; j < n; ++j)
                x[j] = 0.5 * x[j] + y[j];
    };
    auto never_run = [&](double* x) {
        for (int j = 0; j < n; ++j)
            x[j] = 0.5 * x[j] - y[j];
    };
    auto never_run_expected = [&](double* x) {
        for (int j = 0; __builtin_expect(j < n, 1); ++j)
            x[j] = 0.5 * x[j] - 2.0 * y[j];
    };

    if (argc > 1)
    {
        std::vector<std::thread> threads;
        for (int t = 0; t != 4; ++t)
        {
            threads.emplace_back([&] {
                std::vector<double> x(n, 1.0);
                for (int i = 0; i != 200; ++i)
                {
                    constant(x.data());
                    counted(x.data());
                    nested(x.data());
                }
                if (argc > 100)
                {
                    never_run(x.data());
                    never_run_expected(x.data());
                }
            });
        }
        for (std::thread& t : threads)
        {
            t.join();
        }
        return 0;
    }

    double const expected =
        static_cast<double>(task_time_of<double*>(constant));
    CHECK(expected > 0.0);
    CHECK_BETWEEN(
        0.8 * expected, task_time_of<double*>(counted), 1.25 * expected);
    CHECK_BETWEEN(0.8 * 20 * expected, task_time_of<double*>(nested),
        1.25 * 20 * expected);
    CHECK(task_time_of<double*>(never_run) == 0);
    CHECK(task_time_of<double*>(never_run_expected) == 0);

    if (failures == 0)
    {
        std::puts("all checks passed");
    }
    return failures == 0 ? 0 : 1;
}
