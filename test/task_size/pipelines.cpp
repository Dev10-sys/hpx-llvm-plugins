//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The queries are folded at every optimization level and in the pre-link
// step of LTO, so that none reaches the object or the linker.

// RUN: %clangxx --target=%target -std=c++20 -O0 -I %inputs \
// RUN:   -S -emit-llvm %s -o - | FileCheck %s
// RUN: %clangxx --target=%target -std=c++20 -O1 -I %inputs \
// RUN:   -S -emit-llvm %s -o - | FileCheck %s
// RUN: %clangxx --target=%target -std=c++20 -O3 -I %inputs \
// RUN:   -S -emit-llvm %s -o - | FileCheck %s
// RUN: %clangxx --target=%target -std=c++20 -Os -I %inputs \
// RUN:   -S -emit-llvm %s -o - | FileCheck %s
// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   -flto=thin -c %s -o %t.thin.bc
// RUN: %llvm-dis %t.thin.bc -o - | FileCheck %s
// RUN: %clangxx --target=%target -std=c++20 -O2 -I %inputs \
// RUN:   -flto=full -c %s -o %t.full.bc
// RUN: %llvm-dis %t.full.bc -o - | FileCheck %s

// CHECK-NOT: call {{.*}}@hpx_task_time_ps_v1(
// CHECK-NOT: call {{.*}}@hpx_task_never_suspends_v1(
// CHECK-NOT: define {{.*}}task_time_probe
// CHECK: define {{.*}}@hpx_task_time_ps_v1(

// The program gets the estimates at -O0 as well; there the code is not
// optimized, so loops have no trip count:
// RUN: %clangxx --target=%target -std=c++20 -O0 -I %inputs \
// RUN:   %s -o %t.o0 && %t.o0 | FileCheck --check-prefix=RUN-O0 %s
// RUN-O0: scale: known
// RUN-O0: loop: unknown
// RUN-O0: scale never suspends: yes

#include "task_time_query.hpp"

int main()
{
    auto scale = [](double& x) { x = 2.0 * x + 1.0; };
    auto loop = [](double* x) {
        for (int i = 0; i != 100; ++i)
            x[i] += 1.0;
    };
    std::printf(
        "scale: %s\n", task_time_of<double&>(scale) > 0 ? "known" : "unknown");
    std::printf(
        "loop: %s\n", task_time_of<double*>(loop) > 0 ? "known" : "unknown");
    std::printf("scale never suspends: %s\n",
        never_suspends<double&>(scale) ? "yes" : "no");
    return 0;
}
