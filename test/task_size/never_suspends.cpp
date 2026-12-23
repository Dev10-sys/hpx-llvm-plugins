//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Which functions the plugin proves never to suspend, checked by the program.
// What isn't proven may suspend: a thread without a stack that suspends ends
// the program, so a wrong "never" is the error that must not happen.

// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   %s %inputs/opaque.cpp -o %t
// RUN: %t | FileCheck %s
// CHECK: all checks passed

// The queries are gone at -O0 as well:
// RUN: %clangxx --target=%target -std=c++20 -O0 -I %inputs \
// RUN:   -S -emit-llvm %s -o - | FileCheck --check-prefix=IR %s
// IR-NOT: call {{.*}}@hpx_task_never_suspends_v1(
// IR-NOT: define {{.*}}task_time_probe
// IR: !llvm.ident

// The remarks say why a function may suspend:
// RUN: %clangxx --target=%target -std=c++20 -O2 -g -I %inputs -c %s \
// RUN:   -o %t.o -Rpass-analysis=hpx-task-size -Rpass-missed=hpx-task-size \
// RUN:   > %t.remarks 2>&1
// RUN: FileCheck --check-prefix=REMARK %s < %t.remarks
// REMARK-DAG: never suspends, it needs no stack (nostack)
// REMARK-DAG: may suspend: it calls opaque_update(double&), whose code is not visible here
// REMARK-DAG: may suspend: it calls a function through a pointer
// RUN: FileCheck --check-prefix=HEADER %s < %t.remarks
// HEADER-NOT: task_time_query.hpp:{{[0-9]+}}:{{[0-9]+}}: remark
// HEADER-NOT: include/c++/{{.*}}: remark

#include "task_time_query.hpp"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <memory>
#include <mutex>
#include <stdexcept>

void opaque_update(double& x);

__attribute__((noinline)) void helper(double& x)
{
    x = x * x + 3.0;
}

__attribute__((noinline)) void calls_opaque(double& x)
{
    opaque_update(x);
}

__attribute__((weak, noinline)) void replaceable(double& x)
{
    x -= 1.0;
}

__attribute__((noinline)) int fib(int n)
{
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

std::mutex m;

int main()
{
    // arithmetic, loops of any length, math functions, atomics: no call
    // can reach the code of HPX that suspends a thread
    auto scale = [](double& x) { x = 2.0 * x + 1.0; };
    auto loop_n = [](double* x, int n) {
        for (int i = 0; i < n; ++i)
            x[i] = std::sin(x[i]);
    };
    auto spin = [](std::atomic<int>& flag) {
        while (flag.load(std::memory_order_acquire) == 0)
        {
        }
        flag.fetch_add(1);
    };
    auto calls_helper = [](double& x) { helper(x); };
    CHECK(never_suspends<double&>(scale));
    CHECK((never_suspends<double*, int>(loop_n)));
    CHECK(never_suspends<std::atomic<int>&>(spin));
    CHECK(never_suspends<double&>(calls_helper));

    // allocating memory and throwing exceptions don't reach HPX
    auto allocates = [](double& x) {
        auto p = std::make_unique<double>(x);
        x = *p * 2.0;
    };
    auto throws = [](double& x) {
        if (x < 0.0)
            throw std::domain_error("negative");
        x = std::sqrt(x);
    };
    CHECK(never_suspends<double&>(allocates));
    CHECK(never_suspends<double&>(throws));

    // any call whose code isn't visible may suspend, on any path, the ones
    // that throw or are unlikely included
    auto opaque = [](double& x) { opaque_update(x); };
    auto opaque_if_negative = [](double& x) {
        if (x < 0.0) [[unlikely]]
            opaque_update(x);
        x *= 2.0;
    };
    auto opaque_then_throw = [](double& x) {
        if (x < 0.0)
        {
            opaque_update(x);
            throw std::domain_error("negative");
        }
    };
    auto through_helper = [](double& x) { calls_opaque(x); };
    CHECK(!never_suspends<double&>(opaque));
    CHECK(!never_suspends<double&>(opaque_if_negative));
    CHECK(!never_suspends<double&>(opaque_then_throw));
    CHECK(!never_suspends<double&>(through_helper));

    // as may calls through pointers, functions that may be replaced when
    // linking, recursion and inline assembly
    auto pointer = [](double& x, void (*g)(double&)) { g(x); };
    auto calls_replaceable = [](double& x) { replaceable(x); };
    auto recursive = [](int& n) { n = fib(n); };
    auto with_asm = [](double& x) { asm volatile("" : "+m"(x)); };
    void (*function_pointer)(double&) = &helper;
    CHECK((!never_suspends<double&, void (*)(double&)>(pointer)));
    CHECK(!never_suspends<double&>(calls_replaceable));
    CHECK(!never_suspends<int&>(recursive));
    CHECK(!never_suspends<double&>(with_asm));
    CHECK(!never_suspends<double&>(function_pointer));

    // a lock of the C library blocks the core, it doesn't suspend the HPX
    // thread, but its code isn't visible: not proven
    auto locks = [](double& x) {
        std::lock_guard<std::mutex> lock(m);
        x += 1.0;
    };
    CHECK(!never_suspends<double&>(locks));

    // a function folded to a constant leaves no code of its own, its remark
    // points at the query in this file
    auto constant = [] { return 6 * 7; };
    CHECK(never_suspends<>(constant));

    // a query inside a function is replaced by a constant: no call
    auto outer = [](double& x) {
        auto inner = [](double& y) { y *= 2.0; };
        x = never_suspends<double&>(inner) ? 1.0 : 0.0;
    };
    CHECK(never_suspends<double&>(outer));

    if (failures == 0)
    {
        std::puts("all checks passed");
    }
    return failures;
}
