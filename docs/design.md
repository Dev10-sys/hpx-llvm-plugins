<!-- Copyright (c) 2026 Dev10-sys                                                 -->
<!--                                                                              -->
<!-- SPDX-License-Identifier: BSL-1.0                                             -->
<!-- Distributed under the Boost Software License, Version 1.0. (See accompanying -->
<!-- file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)        -->

# hpx_task_size: design notes

## The problem

HPX reads the size of a function through traits that are instantiated while
the C++ code is compiled: `hpx::traits::get_task_size<F>`,
`get_task_size_for<F, Args...>` and `get_task_time<F>` (in
`hpx/thread_support/task_size.hpp`). A pass plugin sees the code much later,
as LLVM IR, after all templates are instantiated. It can't add a
specialization or an annotation that HPX would read at that point.

What it can do is replace a value. The traits have a `call(f)` member that
returns the size at run time (for an `hpx::function`, for instance), and the
algorithms read the size through it once per algorithm call
(`hpx::parallel::detail::task_size_of_call`). So the size can be a call into
a function that the plugin replaces by a constant.

## How it works

`inferred_task(f)` wraps `f` in `hpx::compiler::inferred_function<F>`, which
specializes the traits. When HPX asks for the size of a call of the wrapper
with arguments of the types `Args`, the specialization returns

```cpp
hpx_task_time_ps_v1(&task_time_probe<F&, Args&&...>)
```

converted to a task size. `task_time_probe<F, Args...>` is a function that
calls `f` with such arguments and returns the result. It is never called; it
exists so that the instantiation the algorithm runs is in the module, under a
name the plugin can find.

The plugin looks for the calls of `hpx_task_time_ps_v1`, estimates the probe
each one is given, replaces the call by the estimate in picoseconds (0 if
there is none), and removes the probe once nothing refers to it. The
estimate becomes a constant: reading the size costs nothing at run time.

Details that matter:

- `hpx_task_time_ps_v1` is defined in the header, weak, returning 0. Without
  the plugin it runs and the size is unknown. It has to be weak: the
  optimizer may not look into a weak function, so it can't fold the calls to
  0 before the plugin sees them. Each translation unit that includes the
  header has a copy; the linker keeps one.
- The probe returns the result of the call, so that the optimizer keeps the
  work that produces it. A predicate whose result were dropped would be
  estimated as doing nothing.
- The pass runs at the optimizer's early extension point: after inlining and
  simplification, so the estimate is of the code that runs, and before
  vectorization, which HPX accounts for itself (`unseq` and `datapar`
  policies count elements per call). The pre-link step of ThinLTO has no such
  extension point, so the pass is also registered at the last one. It does
  nothing once the queries are gone. The tests check -O0 to -O3, -Os, ThinLTO
  and full LTO.
- The name ends in `_v1` so that the meaning of the value can change later
  without old objects being misread.
- The query is `noexcept`, but a caller compiled with exceptions may still
  invoke it; an invoke is replaced by a call and a branch.

## Precedence

As [#7837](https://github.com/TheHPXProject/hpx/issues/7837) asks, a size
written by the user wins over one inferred by the compiler:

- `inferred_task(hpx::large_task(f))` is large, and `inferred_task(
  hpx::timed_task(f, 5us))` keeps its 5 us.
- `get_task_time` returns the estimate only for a function that has neither
  a time nor a size: `task_size_chunk_size` reads the time before the size,
  so a time from the compiler would hide a size from the user.
- The function objects of HPX's builtin operations (`std::plus<>`,
  `std::less<int>`, ...) keep their size, and their run time stays the one
  HPX derives from the bytes they read and write
  (`is_memory_bound_builtin_operation` is forwarded).
- A default given by the caller (`get_task_size<F, Default>`) applies when
  there is no estimate.
- The stack size, the address and the annotation of the function pass
  through the wrapper as they do through `sized_function`.

## The estimate

The run time of one call in cycles, times the length of a cycle
(`-hpx-task-size-cycle-ps`, 333 ps by default):

- Each instruction costs what the target says it costs
  (`TargetTransformInfo`, reciprocal throughput). Atomic read-modify-writes,
  fences and sequentially consistent stores cost at least 20 cycles, as the
  targets give them the cost of a plain memory access. A copy or a fill of
  memory (`memcpy`, `memmove`, `memset`) costs at least the time to move its
  bytes at 8 bytes a cycle, as the targets give it the cost of a call
  whatever its length: a copy of 64 KiB would be a nano task otherwise.
- A block counts as often as it runs per call. Branches are weighted by
  their probabilities (`BlockFrequencyInfo`). Loops are weighted by their
  trip counts (`ScalarEvolution`): `BlockFrequencyInfo` guesses how often a
  loop iterates, and each loop's blocks are scaled from that guess to the
  trip count.
- A loop whose trip count isn't constant counts with a bound for it, if the
  code gives one: `i < n && i < 16` runs at most 16 times. Bounds that come
  only from the type of the induction variable (2^31 for an int) are not
  used, they say nothing about the loop. The bound is an upper bound on
  purpose: in the measurements of
  [#8270](https://github.com/TheHPXProject/hpx/pull/8270), a core too many
  costs a loop a fraction of a microsecond, while too few cores for data that
  other cores wrote can make it two to five times slower.
- Calls count with the estimate of the callee, if its code is in the module
  and can't be replaced when linking. Calls of the math functions of the C
  library have a cost from a table (measured for sqrt, exp, log, sin and pow
  with glibc 2.43).
- Blocks that can't reach a return don't count: they end in a throw, a call
  that doesn't return or unreachable code. Without this, every
  `std::vector::at` and every `throw` would leave a function without an
  estimate, as they call functions that are not in the module.

There is no estimate if a loop has no trip count and no bound, or more than
one entry (a `goto` into its middle: `LoopInfo` sees no loop there, so there
is no trip count, only the guess of `BlockFrequencyInfo`), or if the function
calls code that is not in the module, calls through a pointer, recurses,
contains inline assembly or copies a number of bytes known only at run time.
HPX treats an unknown size as no hint at all, which is better than a guess.

## How close it is

[bench/estimate_accuracy.cpp](../bench/estimate_accuracy.cpp) estimates 13
loop bodies and times them, called once per element of an array that stays
in L1, as a chunk of an algorithm calls them, with the calling loop not
vectorized. Ryzen 5 7235HS, glibc 2.43, clang 23.1.7, one core
(`taskset -c 2`); times in ns per call:

| body | `-march=native` estimate | measured | ratio | `-march=x86-64` estimate | measured | ratio |
|---|---:|---:|---:|---:|---:|---:|
| `2x+1` | 1.00 | 0.92 | 1.09 | 2.00 | 0.52 | 3.83 |
| Horner, degree 8 | 3.66 | 3.10 | 1.18 | 11.32 | 5.76 | 1.97 |
| `sqrt` | 5.00 | 5.09 | 0.98 | 5.33 | 6.59 | 0.81 |
| `sin` | 17.32 | 19.38 | 0.89 | 17.32 | 21.48 | 0.81 |
| `exp(log(x))` | 20.98 | 26.42 | 0.79 | 21.31 | 25.98 | 0.82 |
| `pow` | 24.31 | 33.93 | 0.72 | 25.31 | 25.73 | 0.98 |
| int `/` and `%` | 2.66 | 5.55 | 0.48 | 2.66 | 3.07 | 0.87 |
| branch | 2.33 | 1.14 | 2.05 | 3.00 | 1.04 | 2.88 |
| predicate | 2.33 | 1.53 | 1.53 | 2.33 | 1.12 | 2.08 |
| inner loop of 16 | 6.33 | 8.10 | 0.78 | 21.98 | 7.81 | 2.81 |
| inner loop of 256 (with `/`) | 1535 | 750 | 2.05 | 3837 | 585 | 6.56 |
| 64x64 loop nest | 6863 | 9805 | 0.70 | 13684 | 6796 | 2.01 |
| atomic `fetch_add` | 6.99 | 5.78 | 1.21 | 6.99 | 8.40 | 0.83 |

- With `-march=native` all 13 estimates are within a factor of 2.05 of the
  measured times (median 0.98) and fall into the same task size.
- With the generic `-march=x86-64` the target's cost tables are those of a
  generic core, which are higher than those of this one for floating point
  and division: the median is 1.97, and the 64x64 nest is estimated at
  13.7 us, medium, where it runs for 6.8 us, small.
- The cores of a laptop change their clock with load and temperature: the
  same body measured 0.52 and 1.30 ns in different runs. The numbers above
  are one run; the sizes don't change between runs.

The copies were measured later, built for `-march=x86-64`, in six runs while
other builds kept the machine busy (load 7 to 15), so their times spread
more. Each copies a buffer of the size given to another one, from L1 for 256
bytes and 4 KiB, from L2 for 64 KiB:

| body | estimate | measured | ratio |
|---|---:|---:|---:|
| copy of 256 B | 13.0 | 5.2 to 11.2 | 1.16 to 2.51 |
| copy of 4 KiB | 173 | 60 to 138 | 1.25 to 2.88 |
| copy of 64 KiB | 2730 | 2070 to 3990 | 0.68 to 1.32 |

With the target's cost alone, 4 cycles whatever the length, the copy of
64 KiB is estimated at 2 ns. The 4 KiB copy sits at the boundary of nano and
small (100 ns) and is estimated small.

The task sizes are a hundred times apart, so an estimate within a factor of
two lands in the right size unless the time is near a boundary. Where the
time is used directly (`task_size_chunk_size` with a core cost), the number of
cores follows the square root of the time, and a factor of two in the time is
a factor of 1.4 in the cores.

## Not done yet

- **Generic functions get a size, not a time.** `get_task_time<F>` has no
  argument types, so the wrapper can only estimate a function with a single,
  non-template call operator. A generic lambda gets a size through
  `get_task_size_for<F, Args...>`, and `task_size_chunk_size` uses the
  duration that size stands for. A `get_task_time_for<F, Args...>` in HPX
  would fix this.
- **Only wrapped functions are estimated.** Doing it for every function given
  to an algorithm needs HPX to ask for the estimate itself, for instance in
  the primary templates of the traits, behind a macro that a build with the
  plugin defines. That is a change to HPX and a question for its maintainers.
- **Memory.** The estimate counts the cost of loads and stores in the L1
  cache. HPX derives the run time of its builtin operations from the bytes
  they move at the rate of the cache level the loop's data fits
  (`get_task_bytes`). The plugin could report the bytes a call reads and
  writes as well, but a factor that combines them with the compute time the
  way `task_size_and_time::factor` expects needs a design of its own.
- **Stack sizes.** That a function never suspends, transitively, is a
  guarantee the compiler can prove, and the condition for
  `hpx::no_stack` ([#8020](https://github.com/TheHPXProject/hpx/issues/8020)).
  It needs the same machinery and a list of the HPX functions that may
  suspend; unlike a size, a wrong answer crashes, so every unknown call has
  to mean "may suspend".
- **Other targets.** The tests and the measurements are x86-64 Linux. The
  plugin itself is target independent, and the tests pin the target only for
  reproducible numbers.
