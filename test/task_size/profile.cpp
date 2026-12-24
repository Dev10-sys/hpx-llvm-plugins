//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// With the profile of a run of the program, loops whose length is known only
// at run time get an estimate from the iterations that were counted.

// REQUIRES: profile

// The counters of the front end of clang:
// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   -fprofile-instr-generate %s -o %t.instr
// RUN: env LLVM_PROFILE_FILE=%t.instr.profraw %t.instr train
// RUN: %llvm-profdata merge %t.instr.profraw -o %t.instr.profdata
// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   -fprofile-instr-use=%t.instr.profdata %s -o %t.instr.use
// RUN: %t.instr.use | FileCheck %s

// The counters of LLVM. They are added after small functions are inlined,
// where the counts of a body would be those of the loop that runs it, unless
// that is disabled:
// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   -fprofile-generate -mllvm -disable-preinline %s -o %t.ir
// RUN: env LLVM_PROFILE_FILE=%t.ir.profraw %t.ir train
// RUN: %llvm-profdata merge %t.ir.profraw -o %t.ir.profdata
// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   -fprofile-use=%t.ir.profdata -mllvm -disable-preinline %s \
// RUN:   -o %t.ir.use
// RUN: %t.ir.use | FileCheck %s

// CHECK: all checks passed

#include "task_time_query.hpp"

#include <vector>

int main(int argc, char**)
{
    // values the compiler can't know
    int const n = argc > 100 ? argc : 1000;
    int const rows = argc > 100 ? argc : 20;
    std::vector<double> x(n, 1.0);
    std::vector<double> y(n, 2.0);

    auto constant = [&](double a) {
        for (int j = 0; j != 1000; ++j)
            x[j] = a * x[j] + y[j];
    };
    auto counted = [&](double a) {
        for (int j = 0; j < n; ++j)
            x[j] = a * x[j] + y[j];
    };
    auto nested = [&](double a) {
        for (int i = 0; i < rows; ++i)
            for (int j = 0; j < n; ++j)
                x[j] = a * x[j] + y[j];
    };
    auto never_run = [&](double a) {
        for (int j = 0; j < n; ++j)
            x[j] = a * x[j] - y[j];
    };
    auto never_run_likely = [&](double a) {
        for (int j = 0; __builtin_expect(j < n, 1); ++j)
            x[j] = a * x[j] - 2.0 * y[j];
    };

    for (int i = 0; i != 50; ++i)
    {
        constant(0.5);
        counted(0.5);
        nested(0.5);
    }
    if (argc > 100)
    {
        never_run(x[0]);
        never_run_likely(x[0]);
    }

    double const expected = static_cast<double>(task_time_of<double>(constant));
    std::int64_t const t_counted = task_time_of<double>(counted);
    std::int64_t const t_nested = task_time_of<double>(nested);
    std::int64_t const t_never_run = task_time_of<double>(never_run);
    std::int64_t const t_likely = task_time_of<double>(never_run_likely);

    // the run that is counted has no estimates to check
    if (argc > 1)
    {
        return 0;
    }

    CHECK(expected > 0.0);
    CHECK_BETWEEN(0.8 * expected, t_counted, 1.25 * expected);
    CHECK_BETWEEN(0.8 * 20 * expected, t_nested, 1.25 * 20 * expected);
    CHECK(t_never_run == 0);
    CHECK(t_likely == 0);

    if (failures == 0)
    {
        std::puts("all checks passed");
    }
    return failures == 0 ? 0 : 1;
}
