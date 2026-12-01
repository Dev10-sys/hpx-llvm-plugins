//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The remarks say what was estimated, and why there is no estimate. They
// point at the function the user wrote, not at the query in the header.

// RUN: %clangxx --target=x86_64-unknown-linux-gnu -std=c++20 -O2 -g \
// RUN:   -I %inputs -c %s -o /dev/null \
// RUN:   -Rpass-analysis=hpx-task-size -Rpass-missed=hpx-task-size 2>&1 \
// RUN:   | FileCheck %s
// CHECK-NOT: task_time_query.hpp:{{[0-9]+}}:{{[0-9]+}}: remark

// A function queried more than once gets one remark:
// RUN: %clangxx --target=x86_64-unknown-linux-gnu -std=c++20 -O2 -g \
// RUN:   -I %inputs -c %s -o /dev/null -Rpass-analysis=hpx-task-size 2>&1 \
// RUN:   | FileCheck --check-prefix=ONCE %s
// ONCE: ps (nano)
// ONCE-NOT: ps (nano)

#include "task_time_query.hpp"

void opaque_update(double& x);

__attribute__((noinline)) int fib(int n)
{
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

std::int64_t estimates[7];

void query()
{
    // CHECK-DAG: remarks.cpp:[[@LINE+1]]:{{.*}}: remark: a call of {{.*}} ps (nano)
    auto scale = [](double& x) { x = 2.0 * x + 1.0; };
    estimates[0] = task_time_of<double&>(scale);
    estimates[6] = task_time_of<double&>(scale);

    // CHECK-DAG: remarks.cpp:[[@LINE+2]]:{{.*}} calls opaque_update(double&), whose
    // CHECK-DAG: is not visible here ({{.*}}remarks.cpp:[[@LINE+1]]:{{[0-9]+}})
    auto opaque = [](double& x) { opaque_update(x); };
    estimates[1] = task_time_of<double&>(opaque);

    // CHECK-DAG: remarks.cpp:[[@LINE+1]]:{{.*}} it loops without a known trip count
    auto loop_n = [](double* x, int n) {
        for (int i = 0; i < n; ++i)
            x[i] += 1.0;
    };
    estimates[2] = task_time_of<double*, int>(loop_n);

    // CHECK-DAG: remarks.cpp:[[@LINE+1]]:{{.*}} it calls a function through a pointer
    auto pointer = [](double& x, void (*g)(double&)) { g(x); };
    estimates[3] = task_time_of<double&, void (*)(double&)>(pointer);

    // CHECK-DAG: remarks.cpp:[[@LINE+1]]:{{.*}} no run time {{.*}} calls fib(int)
    auto recursive = [](int& n) { n = fib(n); };
    estimates[4] = task_time_of<int&>(recursive);

    // CHECK-DAG: remarks.cpp:[[@LINE+1]]:{{.*}}: remark: a call of {{.*}} ps (medium)
    auto nested_loops = [](double* x) {
        for (int i = 0; i != 100; ++i)
            for (int j = 0; j != 1000; ++j)
                x[j] += static_cast<double>(i);
    };
    estimates[5] = task_time_of<double*>(nested_loops);
}
