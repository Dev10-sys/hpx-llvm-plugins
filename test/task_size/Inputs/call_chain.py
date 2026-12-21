# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""Prints a module with a chain of n functions that aren't inlined, f0 to
f<n-1>, each calling the next, a probe that calls f0, a probe that calls f<k>
(the last function by default), and the queries about both probes. With
"second-first" the queries about the second probe come first."""

import sys


def queries(name, probe):
    return (f"  %{name}_t = call i64 @hpx_task_time_ps_v1(ptr @{probe})\n"
            f"  store i64 %{name}_t, ptr %{name}_time\n"
            f"  %{name}_s = call i32 @hpx_task_never_suspends_v1(ptr @{probe})\n"
            f"  store i32 %{name}_s, ptr %{name}_no_stack\n")


def main():
    n = int(sys.argv[1])
    k = int(sys.argv[2]) if len(sys.argv) > 2 else n - 1
    second_first = len(sys.argv) > 3 and sys.argv[3] == "second-first"

    print('target triple = "x86_64-unknown-linux-gnu"')
    print("define weak i64 @hpx_task_time_ps_v1(ptr %p) {\n  ret i64 0\n}")
    print("define weak i32 @hpx_task_never_suspends_v1(ptr %p) {\n"
          "  ret i32 0\n}")
    for i in range(n):
        if i + 1 < n:
            body = (f"  %r = call i32 @f{i + 1}(i32 %x)\n"
                    "  %s = add i32 %r, 1\n  ret i32 %s")
        else:
            body = "  ret i32 %x"
        print(f"define internal i32 @f{i}(i32 %x) noinline {{\n{body}\n}}")
    print("define linkonce_odr i32 @chain_probe(i32 %x) {\n"
          "  %r = call i32 @f0(i32 %x)\n  ret i32 %r\n}")
    print("define linkonce_odr i32 @second_probe(i32 %x) {\n"
          f"  %r = call i32 @f{k}(i32 %x)\n  ret i32 %r\n}}")

    chain = queries("chain", "chain_probe")
    second = queries("second", "second_probe")
    print("define void @queries(ptr %chain_time, ptr %chain_no_stack,\n"
          "    ptr %second_time, ptr %second_no_stack) {\n"
          + (second + chain if second_first else chain + second)
          + "  ret void\n}")


if __name__ == "__main__":
    main()
