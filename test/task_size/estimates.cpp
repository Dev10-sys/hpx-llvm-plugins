//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The estimates the plugin folds into a program, checked by the program.

// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   %s %inputs/opaque.cpp -o %t
// RUN: %t | FileCheck %s
// CHECK: all checks passed

// No query and no probe is left in the code:
// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   -S -emit-llvm %s -o - | FileCheck --check-prefix=IR %s
// IR-NOT: call {{.*}}@hpx_task_time_ps_v1(
// IR-NOT: define {{.*}}task_time_probe
// IR: !llvm.ident

#include "task_time_query.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <vector>

void opaque_update(double& x);
extern int table_of_unknown_length[];

__attribute__((noinline)) void helper(double& x)
{
    x = x * x + 3.0;
}

__attribute__((weak, noinline)) void replaceable(double& x)
{
    x -= 1.0;
}

__attribute__((noinline)) int fib(int n)
{
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

std::vector<double> large_table(std::size_t(1) << 20);
double small_table[256];
std::atomic<int> large_histogram[std::size_t(1) << 20];

int main()
{
    // straight-line arithmetic on an element is a nano task
    auto scale = [](double& x) { x = 2.0 * x + 1.0; };
    std::int64_t const t_scale = task_time_of<double&>(scale);
    CHECK_BETWEEN(1, t_scale, small_ps - 1);

    // a function that does nothing has the smallest estimate, not none
    auto nothing = [](double&) {};
    CHECK(task_time_of<double&>(nothing) == 1);

    // a loop costs its trip count times its body
    auto loop_100 = [](double* x) {
        for (int i = 0; i != 100; ++i)
            x[i] = 2.0 * x[i] + 1.0;
    };
    auto loop_10000 = [](double* x) {
        for (int i = 0; i != 10000; ++i)
            x[i] = 2.0 * x[i] + 1.0;
    };
    auto nested_100_100 = [](double* x) {
        for (int i = 0; i != 100; ++i)
            for (int j = 0; j != 100; ++j)
                x[i * 100 + j] = 2.0 * x[i * 100 + j] + 1.0;
    };
    std::int64_t const t_100 = task_time_of<double*>(loop_100);
    std::int64_t const t_10000 = task_time_of<double*>(loop_10000);
    std::int64_t const t_nested = task_time_of<double*>(nested_100_100);
    CHECK_BETWEEN(20.0 * t_scale, t_100, 500.0 * t_scale);
    CHECK_BETWEEN(80.0 * t_100, t_10000, 120.0 * t_100);
    CHECK_BETWEEN(0.8 * t_10000, t_nested, 1.5 * t_10000);
    CHECK_BETWEEN(small_ps, t_10000, large_ps - 1);

    // a loop without a trip count has no estimate, one with a bound has
    auto loop_n = [](double* x, int n) {
        for (int i = 0; i < n; ++i)
            x[i] = 2.0 * x[i] + 1.0;
    };
    auto loop_n_at_most_16 = [](double* x, int n) {
        for (int i = 0; i < n && i < 16; ++i)
            x[i] = 2.0 * x[i] + 1.0;
    };
    std::int64_t const t_n = task_time_of<double*, int>(loop_n);
    std::int64_t const t_at_most_16 =
        task_time_of<double*, int>(loop_n_at_most_16);
    CHECK(t_n == 0);
    CHECK_BETWEEN(1, t_at_most_16, t_100);

    // __builtin_expect doesn't say how often a loop iterates
    auto loop_expected = [](double* x, int n) {
        for (int i = 0; __builtin_expect(i < n, 1); ++i)
            x[i] = 2.0 * x[i] + 1.0;
    };
    CHECK((task_time_of<double*, int>(loop_expected)) == 0);

    // a branch costs what it costs times how likely it is
    auto maybe_loop = [](double* x, bool b) {
        if (b)
        {
            for (int i = 0; i != 10000; ++i)
                x[i] = 2.0 * x[i] + 1.0;
        }
    };
    std::int64_t const t_maybe = task_time_of<double*, bool>(maybe_loop);
    CHECK_BETWEEN(0.2 * t_10000, t_maybe, 1.1 * t_10000);

    // the paths that don't return (bounds checks, throws) don't count
    auto checked = [](std::vector<double>& v) { v.at(3) *= 2.0; };
    auto throwing = [](double& x) {
        if (x < 0.0)
            throw std::domain_error("negative");
        x = 2.0 * x;
    };
    CHECK_BETWEEN(1, task_time_of<std::vector<double>&>(checked), small_ps - 1);
    CHECK_BETWEEN(1, task_time_of<double&>(throwing), small_ps - 1);

    // calls: defined functions are estimated, math functions of the C
    // library have a cost, all others make the estimate unknown
    auto calls_helper = [](double& x) { helper(x); };
    auto calls_sin = [](double& x) { x = std::sin(x); };
    auto calls_opaque = [](double& x) { opaque_update(x); };
    auto calls_replaceable = [](double& x) { replaceable(x); };
    auto calls_pointer = [](double& x, void (*g)(double&)) { g(x); };
    auto calls_recursive = [](int& n) { n = fib(n); };
    std::int64_t const t_helper = task_time_of<double&>(calls_helper);
    std::int64_t const t_sin = task_time_of<double&>(calls_sin);
    CHECK_BETWEEN(1, t_helper, small_ps - 1);
    CHECK_BETWEEN(t_scale, t_sin, small_ps - 1);
    // without errno (-fno-math-errno, -ffast-math) sin is an intrinsic,
    // which costs as much
    auto calls_sin_intrinsic = [](double& x) {
        x = __builtin_elementwise_sin(x);
    };
    std::int64_t const t_sin_intrinsic =
        task_time_of<double&>(calls_sin_intrinsic);
    CHECK_BETWEEN(0.8 * t_sin, t_sin_intrinsic, 1.2 * t_sin);
    CHECK(task_time_of<double&>(calls_opaque) == 0);
    CHECK(task_time_of<double&>(calls_replaceable) == 0);
    std::int64_t const t_pointer =
        task_time_of<double&, void (*)(double&)>(calls_pointer);
    CHECK(t_pointer == 0);

    // a function pointer is called through the pointer: no estimate, but
    // the same function in a lambda has one
    void (*function_pointer)(double&) = &helper;
    auto helper_in_lambda = [](double& x) { helper(x); };
    CHECK(task_time_of<double&>(function_pointer) == 0);
    CHECK(task_time_of<double&>(helper_in_lambda) > 0);
    CHECK(task_time_of<int&>(calls_recursive) == 0);

    // inline assembly and copies of a length known at run time only
    auto with_asm = [](double& x) { asm volatile("" : "+m"(x)); };
    auto copy_n = [](char* to, char const* from, std::size_t n) {
        std::memcpy(to, from, n);
    };
    auto copy_64 = [](char* to, char const* from) {
        std::memcpy(to, from, 64);
    };
    std::int64_t const t_copy_n =
        task_time_of<char*, char const*, std::size_t>(copy_n);
    std::int64_t const t_copy_64 = task_time_of<char*, char const*>(copy_64);
    CHECK(task_time_of<double&>(with_asm) == 0);
    CHECK(t_copy_n == 0);
    CHECK(t_copy_64 > 0);

    // the target gives a copy or a fill the cost of a call whatever its
    // length, the estimate is the time to move the bytes
    auto copy_64k = [](char* to, char const* from) {
        std::memcpy(to, from, 65536);
    };
    auto fill_64k = [](char* to) { std::memset(to, 1, 65536); };
    std::int64_t const t_copy_64k = task_time_of<char*, char const*>(copy_64k);
    CHECK_BETWEEN(500.0 * t_copy_64, t_copy_64k, 2000.0 * t_copy_64);
    CHECK_BETWEEN(small_ps, t_copy_64k, medium_ps - 1);
    CHECK_BETWEEN(small_ps, task_time_of<char*>(fill_64k), medium_ps - 1);

    // a signed 64 bit index is bounded by a signed minimum, an unsigned one
    // by an unsigned minimum
    auto loop_n_at_most_16_signed = [](double* x, std::ptrdiff_t n) {
        for (std::ptrdiff_t i = 0; i < n && i < 16; ++i)
            x[i] = 2.0 * x[i] + 1.0;
    };
    auto loop_n_at_most_16_unsigned = [](double* x, std::size_t n) {
        for (std::size_t i = 0; i < n && i < 16; ++i)
            x[i] = 2.0 * x[i] + 1.0;
    };
    std::int64_t const t_at_most_16_signed =
        task_time_of<double*, std::ptrdiff_t>(loop_n_at_most_16_signed);
    std::int64_t const t_at_most_16_unsigned =
        task_time_of<double*, std::size_t>(loop_n_at_most_16_unsigned);
    CHECK_BETWEEN(1, t_at_most_16_signed, t_100);
    CHECK_BETWEEN(1, t_at_most_16_unsigned, t_100);

    // a signed minimum that may be negative bounds no unsigned count: with
    // n < 0 these loops run about 2^32 times
    auto loop_to_unsigned_min = [](double* x, int n) {
        for (unsigned i = 0; i < static_cast<unsigned>(std::min(n, 16)); ++i)
            x[i % 16] = 2.0 * x[i % 16] + 1.0;
    };
    auto loop_to_size_min = [](double* x, int n) {
        std::size_t const end = static_cast<unsigned>(std::min(n, 16));
        for (std::size_t i = 0; i != end; ++i)
            x[i % 16] = 2.0 * x[i % 16] + 1.0;
    };
    std::int64_t const t_to_unsigned_min =
        task_time_of<double*, int>(loop_to_unsigned_min);
    std::int64_t const t_to_size_min =
        task_time_of<double*, int>(loop_to_size_min);
    CHECK(t_to_unsigned_min == 0);
    CHECK(t_to_size_min == 0);

    // an atomic read-modify-write costs more than a plain update
    auto increment = [](std::atomic<int>& a) { a.fetch_add(1); };
    CHECK(task_time_of<std::atomic<int>&>(increment) >= 20 * 333);

    // an access at an address computed from loaded data costs what the
    // cache makes of it: no estimate, unless the table fits the cache
    auto gather = [](int& i) { i = static_cast<int>(large_table[i]); };
    auto scatter = [](int& i) { large_histogram[i].fetch_add(1); };
    auto lookup = [](int& i) { i = static_cast<int>(small_table[i & 255]); };
    auto indexed = [](std::size_t i) { large_table[i] *= 2.0; };
    auto masked = [](int& i) { i = static_cast<int>(large_table[i & 63]); };
    auto shifted = [](int& i) {
        i = static_cast<int>(large_table[(i & 0xffff) << 4]);
    };
    CHECK(task_time_of<int&>(gather) == 0);
    CHECK(task_time_of<int&>(scatter) == 0);
    CHECK_BETWEEN(1, task_time_of<int&>(lookup), small_ps - 1);
    CHECK_BETWEEN(1, task_time_of<std::size_t>(indexed), small_ps - 1);
    // the offsets of masked span 512 bytes, those of shifted 8 MiB
    CHECK_BETWEEN(1, task_time_of<int&>(masked), small_ps - 1);
    CHECK(task_time_of<int&>(shifted) == 0);

    // an array declared without its length may be of any length
    auto unsized = [](int& i) { i = table_of_unknown_length[i]; };
    CHECK(task_time_of<int&>(unsized) == 0);

    // a function that never returns has no estimate, not the smallest one
    auto forever = [](std::atomic<int>& a) {
        for (;;)
            a.fetch_add(1);
    };
    CHECK(task_time_of<std::atomic<int>&>(forever) == 0);

    // a query inside an estimated function is replaced as well
    auto outer = [](double& x) {
        auto inner = [](double& y) { y *= 2.0; };
        x = static_cast<double>(task_time_of<double&>(inner));
    };
    CHECK_BETWEEN(1, task_time_of<double&>(outer), small_ps - 1);

    if (failures == 0)
    {
        std::puts("all checks passed");
    }
    return failures;
}
