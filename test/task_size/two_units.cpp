//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Two translation units that query the same function link into one program,
// each with its own weak query and its own probe, and get the same estimate.
// Linked with an object built without the plugin, whose query runs, the
// program still links and that unit gets no estimate.

// RUN: %clangxx --target=x86_64-unknown-linux-gnu -std=c++20 -O2 -I %inputs \
// RUN:   %s %inputs/second_unit.cpp -o %t && %t | FileCheck %s
// CHECK: same estimate

// RUN: %clangxx --target=x86_64-unknown-linux-gnu -std=c++20 -O2 -I %inputs \
// RUN:   -c %s -o %t.main.o
// RUN: %plain_clangxx --target=x86_64-unknown-linux-gnu -std=c++20 -O2 \
// RUN:   -I %inputs -c %inputs/second_unit.cpp -o %t.second.o
// RUN: %plain_clangxx %t.main.o %t.second.o -o %t.mixed
// RUN: %t.mixed | FileCheck --check-prefix=MIXED %s
// MIXED: no estimate in the unit built without the plugin

#include "task_time_query.hpp"

#include "shared_body.hpp"

std::int64_t second_unit_estimate();

int main()
{
    shared_body body;
    std::int64_t const here = task_time_of<double&>(body);
    std::int64_t const there = second_unit_estimate();
    if (here > 0 && here == there)
    {
        std::puts("same estimate");
    }
    else if (here > 0 && there == 0)
    {
        std::puts("no estimate in the unit built without the plugin");
    }
    else
    {
        std::printf("here %lld, there %lld\n", static_cast<long long>(here),
            static_cast<long long>(there));
    }
    return 0;
}
