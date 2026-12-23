//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The remarks say what was estimated, and why there is no estimate. They
// point at the function the user wrote, not at the query in the header.

// RUN: %clangxx --target=%target -std=c++20 -O2 -g \
// RUN:   -I %inputs -c %s -o %t.o \
// RUN:   -Rpass-analysis=hpx-task-size -Rpass-missed=hpx-task-size \
// RUN:   > %t.remarks 2>&1
// RUN: FileCheck %s < %t.remarks
// RUN: FileCheck --check-prefix=HEADER %s < %t.remarks
// HEADER-NOT: task_time_query.hpp:{{[0-9]+}}:{{[0-9]+}}: remark
// HEADER-NOT: include/c++/{{.*}}: remark

// Functions of HPX itself, such as the tasks it creates for the chunks of a
// loop, get no remark for a missing estimate, which their users can't act on:
// RUN: FileCheck --check-prefix=INTERNAL %s < %t.remarks
// INTERNAL-NOT: hpx::internal_task
// INTERNAL-NOT: hpx::run_region

// The same with the debug info of -gline-tables-only, which has no
// namespaces to tell the code of the standard library by:
// RUN: %clangxx --target=%target -std=c++20 -O2 -gline-tables-only \
// RUN:   -I %inputs -c %s -o %t.lines.o \
// RUN:   -Rpass-analysis=hpx-task-size -Rpass-missed=hpx-task-size \
// RUN:   > %t.lines 2>&1
// RUN: FileCheck %s < %t.lines
// RUN: FileCheck --check-prefix=HEADER %s < %t.lines

// A function queried more than once gets one remark:
// RUN: %clangxx --target=%target -std=c++20 -O2 -g \
// RUN:   -I %inputs -c %s -o /dev/null -Rpass-analysis=hpx-task-size 2>&1 \
// RUN:   | FileCheck --check-prefix=ONCE %s
// ONCE: ps (nano)
// ONCE-NOT: ps (nano)

#include "task_time_query.hpp"

#include <atomic>

void opaque_update(double& x);

__attribute__((noinline)) int fib(int n)
{
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

inline int escape_time(double c)
{
    double z = 0.0;
    for (int i = 0; i < 80; ++i)
    {
        z = z * z + c;
        if (z > 2.0)
            return i;
    }
    return 0;
}

namespace hpx {

    struct internal_task
    {
        double* x;
        int n;

        void operator()() const
        {
            for (int i = 0; i < n; ++i)
                x[i] += 1.0;
        }
    };

    struct handle
    {
        int value;
    };

    // the name of a lambda of a function template starts with the return
    // type of the function
    template <typename T>
    void run_region(T* x, std::int64_t& estimate)
    {
        auto chunk = [x](int n) {
            for (int i = 0; i < n; ++i)
                x[i] += 1.0;
        };
        estimate = task_time_of<int>(chunk);
    }
}    // namespace hpx

std::int64_t estimates[14];
double* values;

// a function of the user that returns a type of HPX
template <typename T>
hpx::handle user_region(T* x, std::int64_t& estimate)
{
    // CHECK-DAG: no run time estimate for a call of hpx::handle user_region<double>({{.*}}: it loops without a known trip count
    auto chunk = [x](int n) {
        for (int i = 0; i < n; ++i)
            x[i] += 1.0;
    };
    estimate = task_time_of<int>(chunk);
    return {0};
}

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

    // CHECK-DAG: remarks.cpp:[[@LINE+2]]:{{.*}} it accesses memory at addresses computed from
    // CHECK-DAG: data it loads, whose cost depends on the cache ({{.*}}remarks.cpp:[[@LINE+1]]:{{[0-9]+}})
    auto gather = [](int& i) { i = static_cast<int>(values[i]); };
    estimates[7] = task_time_of<int&>(gather);

    // a function that isn't inlined into the probe is found as well
    // CHECK-DAG: remarks.cpp:[[@LINE+1]]:{{.*}} which loops without a known trip count
    auto not_inlined = [](double* x, int n) __attribute__((noinline)) {
        for (int i = 0; i < n; ++i)
            x[i] += 1.0;
    };
    estimates[8] = task_time_of<double*, int>(not_inlined);

    // the loop without a trip count is named, not the code inlined into it
    // CHECK-DAG: trip count ({{.*}}remarks.cpp:[[@LINE+2]]:{{[0-9]+}})
    auto rows = [](int* out, int n) {
        for (int j = 0; j < n; ++j)
            out[j] = escape_time(0.01 * j);
    };
    estimates[9] = task_time_of<int*, int>(rows);

    // CHECK-DAG: remarks.cpp:[[@LINE+1]]:{{.*}} no run time {{.*}}: it never returns
    auto forever = [](std::atomic<int>& a) {
        for (;;)
            a.fetch_add(1);
    };
    estimates[10] = task_time_of<std::atomic<int>&>(forever);

    hpx::internal_task internal{values, 16};
    estimates[11] = task_time_of<>(internal);

    hpx::run_region(values, estimates[12]);
    user_region(values, estimates[13]);
}
