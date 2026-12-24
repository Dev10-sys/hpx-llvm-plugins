//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Addresses computed from what a lambda captures. The rows of a matrix have an
// estimate, addresses that may be anywhere in memory have none.

// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs %s -o %t
// RUN: %t | FileCheck %s
// CHECK: all checks passed

#include "task_time_query.hpp"

#include <cstddef>
#include <vector>

int main(int argc, char**)
{
    // a length the compiler can't know
    std::size_t const n = argc > 100 ? argc : 1000;
    std::vector<double> m(n * n, 1.0);
    std::vector<double> x(n, 1.0);
    std::vector<double> y(n);
    std::vector<int> order(n);
    double* const data = m.data();

    // the same loop over a vector, whose address no length is part of
    auto sum = [&](std::size_t i) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += x[j] * x[j];
        y[i] = s;
    };
    double const t_sum = static_cast<double>(task_time_of<std::size_t>(sum));
    CHECK(t_sum > 0.0);

    // a row of a matrix whose length is captured, by reference and by value
    auto row = [&](std::size_t i) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += m[i * n + j] * x[j];
        y[i] = s;
    };
    auto row_by_value = [data, n](std::size_t i) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += data[i * n + j] * data[j];
        return s;
    };
    CHECK_BETWEEN(0.8 * t_sum, task_time_of<std::size_t>(row), 1.25 * t_sum);
    CHECK_BETWEEN(
        0.8 * t_sum, task_time_of<std::size_t>(row_by_value), 1.25 * t_sum);

    // in a function that isn't inlined as well
    auto not_inlined = [&](std::size_t i) __attribute__((noinline)) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += m[i * n + j] * x[j];
        return s;
    };
    CHECK_BETWEEN(
        0.8 * t_sum, task_time_of<std::size_t>(not_inlined), 1.25 * t_sum);

    // the rows above and below
    auto stencil = [&](std::size_t i) {
        for (std::size_t j = 1; j != 99; ++j)
            y[j] = m[(i - 1) * n + j] + m[i * n + j - 1] + m[i * n + j + 1] +
                m[(i + 1) * n + j];
    };
    CHECK(task_time_of<std::size_t>(stencil) > 0);

    // each element of a column is in another cache line
    auto column = [&](std::size_t i) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += m[j * n + i];
        y[i] = s;
    };
    auto diagonal = [&](std::size_t i) { y[i] = m[i * n + i]; };
    CHECK(task_time_of<std::size_t>(column) == 0);
    CHECK(task_time_of<std::size_t>(diagonal) == 0);

    // the number of the row is data
    auto row_of_element = [&](int& i) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += m[i * n + j];
        i = static_cast<int>(s);
    };
    auto row_in_order = [&](std::size_t i) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += m[order[i] * n + j];
        y[i] = s;
    };
    CHECK(task_time_of<int&>(row_of_element) == 0);
    CHECK(task_time_of<std::size_t>(row_in_order) == 0);

    // a captured value that changes from call to call
    std::size_t state = 1;
    auto random_row = [&](double& e) {
        state = state * 48271 % 2147483647;
        for (std::size_t j = 0; j != 100; ++j)
            e += data[state + j];
    };
    CHECK(task_time_of<double&>(random_row) == 0);

    // the same with the change and the loop in two functions
    auto row_of_state = [&]() __attribute__((noinline)) {
        double s = 0.0;
        for (std::size_t j = 0; j != 100; ++j)
            s += data[state + j];
        return s;
    };
    auto change_and_read = [&](double& e) {
        state = state * 48271 % 2147483647;
        e = row_of_state();
    };
    CHECK(task_time_of<double&>(change_and_read) == 0);
    CHECK(task_time_of<>(row_of_state) > 0);

    if (failures == 0)
    {
        std::puts("all checks passed");
    }
    return failures == 0 ? 0 : 1;
}
