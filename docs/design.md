<!-- Copyright (c) 2026 Dev10-sys                                                 -->
<!--                                                                              -->
<!-- SPDX-License-Identifier: BSL-1.0                                             -->
<!-- Distributed under the Boost Software License, Version 1.0. (See accompanying -->
<!-- file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)        -->

# Design of hpx_task_size

## Background

HPX obtains the task size of a function through traits that are instantiated
when the C++ code is compiled: `hpx::traits::get_task_size<F>`,
`get_task_size_for<F, Args...>` and `get_task_time<F>` (see
`hpx/thread_support/task_size.hpp`). A pass plugin only sees the code later,
as LLVM IR, after all templates have been instantiated, so it cannot add a
trait specialization.

However, each trait also has a `call(f)` member that returns the size at run
time (this is used for `hpx::function`, for example), and the algorithms call
it once per invocation of the algorithm
(`hpx::parallel::detail::task_size_of_call`). A trait specialization can
therefore call a function whose result the plugin replaces with a constant.

## Implementation

`inferred_task(f)` wraps `f` in `hpx::compiler::inferred_function<F>`, which
specializes the traits. When HPX queries the task size for a call with
arguments of the types `Args...`, the specialization calls

```cpp
hpx_task_time_ps_v1(&task_time_probe<F&, Args...>)
```

and converts the result to a task size. `task_time_probe<F, Args...>` calls
`f` with the given arguments and returns the result. It is never executed.
Its only purpose is to make the code that the algorithm executes available in
the module, under a name the plugin can find.

The plugin finds all calls to `hpx_task_time_ps_v1`, estimates the execution
time of the probe passed to each of them, replaces the call with the estimate
in picoseconds (0 if there is no estimate), and removes the probe once it is
no longer used. The task size is then a constant in the generated code, so
querying it has no run time cost.

Some details:

- `hpx_task_time_ps_v1` is defined in the header as a weak function that
  returns 0. Without the plugin this definition is called and the task size
  is unknown. The function has to be weak because the optimizer does not
  inline weak functions. If it did, it would fold the calls to 0 before the
  plugin runs. Every translation unit that includes the header contains a
  definition, and the linker keeps one of them.
- The probe returns the result of the call, so that the optimizer does not
  remove the code that computes it. Otherwise a predicate would be estimated
  as doing nothing.
- The pass runs at the optimizer early extension point: after inlining and
  simplification, so that the estimate is based on the code that is actually
  executed, and before vectorization, which HPX accounts for itself (the
  `unseq` and `datapar` policies). The pre-link pipeline of ThinLTO has no
  such extension point, so the pass is also registered at the optimizer last
  extension point. It does nothing if the queries have already been replaced.
  The tests cover -O0 to -O3, -Os, ThinLTO and full LTO.
- The `_v1` suffix allows the meaning of the value to change later without
  old object files being misinterpreted.
- The query is `noexcept`, but a caller compiled with exceptions enabled may
  still `invoke` it. Such an `invoke` is replaced by a call.

## Asking from HPX

A wrapper is needed only because HPX does not ask. The branch
`compiler-annotations` of [Dev10-sys/hpx](https://github.com/Dev10-sys/hpx)
proposes that HPX asks itself, in a new header
`hpx/thread_support/compiler_annotations.hpp`, when the program defines
`HPX_COMPILER_ANNOTATIONS` and is compiled by Clang:

- The header defines the weak queries and the probe, the same as
  `inferred_task.hpp` does, which then leaves the query to HPX.
- `hpx::traits::detail::with_compiler_task_time<F, Args...>(given)` returns
  the size and time given by the traits, or, if there is neither, the
  estimate. It is used where HPX reads them together: the size of a call for
  the algorithms (`task_size_of_call`) and the hint of a thread
  (`set_task_size`, used by `hpx::post` and `hpx::async`). The algorithms give
  the types of the elements, so generic functions are estimated as well. An
  element passed through a projection has no such type, and is not used to
  ask.
- The algorithms don't ask with the vectorizing policies (`par_simd`), whose
  loops call the function with vector packs. The chunker doesn't ask either:
  the function it is given runs a whole chunk, not an iteration.
- A program that uses HPX as C++ modules gets no estimates, since the modules
  are compiled without the macro.
- Without the types of the arguments, a function is asked about with the
  parameters of its only call operator. An overloaded or generic call
  operator is never instantiated for that.
- The builtin operations (`std::plus<>`, ...) are left out, as in
  `inferred_task`.
- Without the macro, or with another compiler, the code is the same as
  before.
- The macro changes what HPX's templates do, so a program should define it
  for all of its source files. A template instantiated for the same types in
  a file with the macro and in one without it has two definitions, of which
  the linker keeps one: either answer is valid, but the estimates of the
  other file may be lost.

HPX's unit tests `task_sizes_compiler` and `stack_size_compiler` replace the
plugin by a strong definition of the query in another translation unit, which
the linker takes over the weak one, so that HPX's CI checks the code without
the plugin.

## Stack sizes

A thread without a stack (`thread_stacksize::nostack`) runs on the stack of
the worker that runs it, and must not suspend: HPX runs it as a stackless
coroutine, whose attempt to suspend is an error. Where the task size is an
estimate, the stack size is a promise, so the plugin answers a second query,
`hpx_task_never_suspends_v1(probe)`, only with what it proves.

An HPX thread suspends only in HPX's code that switches threads, which is in
the HPX library and not in the module. The pass therefore proves that every
call on every path of the probe, including the paths that throw and the ones
that are unlikely, goes to a function of the module that never suspends
itself, to an intrinsic marked `nocallback` (which calls no code of the
module), or to a function of the C and C++ libraries that cannot reach HPX:
the math functions, the allocation functions (`malloc`, the global
`operator new` and `operator delete`, matched for every type of `size_t`),
the functions of the C++ ABI that throw and catch exceptions, and the members
of the standard exception classes. Every other call, a call through a pointer,
inline assembly, recursion or a function that may be replaced at link time
makes the answer "may suspend". The global `operator new` may be replaced at
link time as well, by a program's own; the analysis assumes that it doesn't
suspend.

In HPX, `set_stack_size(stack_size, f)` gives a function without a stack size
of its own no stack if the compiler proved that it never suspends and the
given stack size is the default one. A larger stack was asked for on purpose,
and `current` is a choice of the caller; both are kept. `hpx::post` calls it
since [HPX#8513](https://github.com/TheHPXProject/hpx/pull/8513). A thread
that runs code of its own after the function (`hpx::thread`,
`run_as_hpx_thread`) calls `set_stack_size_keep_stack`, which doesn't ask the
compiler.

The thread does more than call the function: it calls it as an rvalue, and it
destroys the function and the arguments it stores. A destructor can suspend
too, for instance that of a captured `hpx::jthread`, which joins. The probe
does all of that, with the types of the arguments that `hpx::post` passes to
`set_stack_size`. A function that takes arguments isn't asked about without
their types.

## Precedence

As requested in [HPX#7837](https://github.com/TheHPXProject/hpx/issues/7837),
a size given by the user takes precedence over the size inferred by the
compiler:

- `inferred_task(hpx::large_task(f))` is a large task, and
  `inferred_task(hpx::timed_task(f, 5us))` keeps its 5 us.
- `get_task_time` returns the estimate only if the function has neither an
  execution time nor a task size. `task_size_chunk_size` reads the time
  before the size, so an estimated time would otherwise override a task size
  given by the user.
- The function objects of HPX's builtin operations (`std::plus<>`,
  `std::less<int>`, ...) keep their task size and the execution time HPX
  computes from the number of bytes they access
  (`is_memory_bound_builtin_operation` is forwarded).
- A default given by the caller (`get_task_size<F, Default>`) is used if
  there is no estimate.
- The stack size, the address and the annotation of the function are
  forwarded by the wrapper, in the same way as by `sized_function`.

## Computing the estimate

The estimate is computed in cycles and multiplied by the duration of a cycle
(`-hpx-task-size-cycle-ps`, 333 ps by default):

- Each instruction costs what the cost model of the target reports
  (`TargetTransformInfo`, reciprocal throughput). Atomic read-modify-write
  operations, fences and sequentially consistent stores cost at least 20
  cycles, since the targets report about the cost of a plain memory access
  for them. Copies and fills of memory (`memcpy`, `memmove`, `memset`) cost at
  least their length at 8 bytes per cycle, since the targets report the cost
  of a call regardless of the length. Without this, copying 64 KiB would be
  estimated as a nano task.
- Each block is weighted by the number of times it is executed per call.
  Branches are weighted by their probabilities (`BlockFrequencyInfo`).
  `BlockFrequencyInfo` also guesses how often each loop iterates, and the
  blocks of each loop are rescaled from that guess to the trip count computed
  by `ScalarEvolution`.
- If the trip count of a loop is not constant, an upper bound is used if the
  code provides one: `i < n && i < 16` runs at most 16 times. The bound has to
  follow from constants in the code. A bound that only follows from the type
  of the induction variable (2^31 for an `int`) is too large to be useful.
  The trip count is unsigned, so a bound is only used if the value it bounds
  cannot be negative when the loop is entered, by itself or by a condition
  before the loop: for `n < 0`, `i < unsigned(std::min(n, 16))` runs about
  2^32 times.
  Using an upper bound is deliberate: in the measurements in
  [HPX#8270](https://github.com/TheHPXProject/hpx/pull/8270), one core too
  many costs a loop a fraction of a microsecond, while too few cores for data
  written by other cores can make it two to five times slower.
- If the module was compiled with the counts of a run
  (`-fprofile-instr-use`, `-fprofile-use`), `BlockFrequencyInfo` has the
  average number of iterations instead of a guess, and a loop without a
  constant trip count is not rescaled. Every branch that may leave the loop
  needs a count for that, other than to code that cannot return. The counts
  are used before an upper bound, which they are never above.
  Branches also have weights from `__builtin_expect` and `[[likely]]`, 2000 to
  1, which say nothing about the number of iterations. LLVM marks them as such,
  but computes new weights without the mark when it rotates a loop. A first
  pass (`mark_expected_loops`) therefore marks these loops before inlining and
  the loop optimizations. Without it, a loop that never ran was estimated at
  2000 iterations.
- A call costs the estimate of the callee if the callee is defined in the
  module and cannot be replaced at link time. Calls to math functions of the
  C library use costs from a table (measured for `sqrt`, `exp`, `log`, `sin`
  and `pow` with glibc 2.43). Their intrinsics, which Clang emits instead
  with `-fno-math-errno` or `-ffast-math` (`llvm.sin`), cost at least as
  much: x86-64 reports the cost of any call for them, so that `sin` was
  estimated at 4.0 ns with `-ffast-math` and at 17.3 ns without.
- Blocks that cannot reach a return are not counted. They end in a `throw`, a
  call that does not return, or unreachable code. Otherwise every
  `std::vector::at` and every `throw` would prevent an estimate, as they call
  functions that are not in the module.

There is no estimate if a loop has no trip count, counts or bound, or if it
has more than one entry (`LoopInfo` does not recognize such a loop, so there
is no trip count, only the guess of `BlockFrequencyInfo`). There is also no
estimate if the function calls code that is not in the module, calls through
a pointer, is recursive, contains inline assembly, or copies a number of
bytes that is only known at run time. Nor is there one for a function that
never returns, such as an endless loop or a function that always throws: all
of its code is in blocks that are not counted, and it would otherwise be
estimated at the smallest time there is. HPX treats an unknown task size as
no information at all, which is better than a wrong guess.

Nor is there an estimate if the function reads or writes memory at an
address computed from data it loads, a gather or a scatter (`v[index[i]]`).
The target costs such an access like any other, a few cycles, while a miss in
the cache costs hundreds: on the machine below, a body of four dependent
loads from a table of 128 MiB was estimated at 3.7 ns while a call took 77 to
585 ns, and with that estimate a loop over 1000 elements ran 2.0 to 2.4 times
slower than with `par` ([bench/inferred_task_loops.cpp](../bench/inferred_task_loops.cpp)
with the plugin before this rule). An
address is computed from loaded data if the offset from its base pointer
(`ScalarEvolution`) contains a value that is loaded or returned by a call.
Loading the base pointer itself, as `v[i]` does for a `std::vector`, is fine.
An offset or a stride read from memory counts as loaded data, such as a
captured `n` in `m[i * n + j]`, since the captures of a lambda are loaded
from the closure.
Two cases are still estimated, since their data stays in the L1 cache: the
array is a global or a local variable of at most 32 KiB, or the offsets span
at most 32 KiB, as for `v[x & 63]`. An array declared without its length
(`extern int table[];`) has the type of an empty array in the module, so its
size is taken as unknown.

## Accuracy

[bench/estimate_accuracy.cpp](../bench/estimate_accuracy.cpp) estimates 13
loop bodies and measures their execution times. Each body is called once per
element of an array that fits in the L1 cache, as in a chunk of a parallel
algorithm, and the calling loop is not vectorized. The measurements were done
on an AMD Ryzen 5 7235HS with glibc 2.43 and Clang 23.1.7, pinned to one core
(`taskset -c 2`). The times are in ns per call:

| Body | `-march=native` estimate | Measured | Ratio | `-march=x86-64` estimate | Measured | Ratio |
|---|---:|---:|---:|---:|---:|---:|
| `2 * x + 1` | 1.00 | 0.92 | 1.09 | 2.00 | 0.52 | 3.83 |
| Horner, degree 8 | 3.66 | 3.10 | 1.18 | 11.32 | 5.76 | 1.97 |
| `sqrt` | 5.00 | 5.09 | 0.98 | 5.33 | 6.59 | 0.81 |
| `sin` | 17.32 | 19.38 | 0.89 | 17.32 | 21.48 | 0.81 |
| `exp(log(x))` | 20.98 | 26.42 | 0.79 | 21.31 | 25.98 | 0.82 |
| `pow` | 24.31 | 33.93 | 0.72 | 25.31 | 25.73 | 0.98 |
| int `/` and `%` | 2.66 | 5.55 | 0.48 | 2.66 | 3.07 | 0.87 |
| Branch | 2.33 | 1.14 | 2.05 | 3.00 | 1.04 | 2.88 |
| Predicate | 2.33 | 1.53 | 1.53 | 2.33 | 1.12 | 2.08 |
| Inner loop of 16 | 6.33 | 8.10 | 0.78 | 21.98 | 7.81 | 2.81 |
| Inner loop of 256 (with `/`) | 1535 | 750 | 2.05 | 3837 | 585 | 6.56 |
| 64x64 loop nest | 6863 | 9805 | 0.70 | 13684 | 6796 | 2.01 |
| Atomic `fetch_add` | 6.99 | 5.78 | 1.21 | 6.99 | 8.40 | 0.83 |

- With `-march=native` all 13 estimates are within a factor of 2.05 of the
  measured times (median 0.98) and give the correct task size.
- With the generic `-march=x86-64`, the cost tables of the target are those
  of a generic core, which are higher than those of this CPU for floating
  point and division. The median is 1.97, and the 64x64 loop nest is
  estimated at 13.7 us (medium) while it runs for 6.8 us (small).
- Laptop CPUs change their clock frequency with load and temperature: the
  same body measured 0.52 ns and 1.30 ns in different runs. The numbers above
  are from a single run. The task sizes were the same in all runs.

The copies were measured separately, compiled for `-march=x86-64`, in six
runs while other builds were running on the machine (load average 7 to 15),
so the measured times vary more. Each body copies a buffer of the given size,
from the L1 cache for 256 bytes and 4 KiB, and from the L2 cache for 64 KiB:

| Body | Estimate | Measured | Ratio |
|---|---:|---:|---:|
| Copy of 256 bytes | 13.0 | 5.2 to 11.2 | 1.16 to 2.51 |
| Copy of 4 KiB | 173 | 60 to 138 | 1.25 to 2.88 |
| Copy of 64 KiB | 2730 | 2070 to 3990 | 0.68 to 1.32 |

With only the cost reported by the target (4 cycles for any length), the copy
of 64 KiB was estimated at 2 ns. The copy of 4 KiB is close to the boundary
between nano and small (100 ns) and is estimated as small.

The benchmark was also run on Windows on the same machine, built for
`-march=x86-64` with the Clang of MSYS2 (CLANG64, whose programs use the C
library of Windows), in three runs pinned to one core. The median ratio was
1.9 to 2.3, about as on Linux, and the math functions were faster than with
glibc (`sin` 4.5 to 7.2 ns). The copy of 64 KiB, however, took 20 to 23 us,
about eight times its estimate and five to ten times as long as with glibc,
so that it is a medium task estimated as small.

The task sizes differ by a factor of 100, so an estimate within a factor of
two gives the correct task size unless the time is close to a boundary. Where
the time is used directly (`task_size_chunk_size` with a core cost), the
number of cores grows with the square root of the time, so a factor of two in
the time is a factor of 1.4 in the number of cores.

## Open issues

- **The change to HPX is a proposal.** Without it, only wrapped functions are
  estimated, and generic lambdas only get a task size, since
  `get_task_time<F>` has no argument types. Where HPX asks, the macro, the
  names and the places it asks at are being discussed with its maintainers
  in [HPX#8879](https://github.com/TheHPXProject/hpx/pull/8879). The CI builds
  and tests the plugin with HPX master every night, so that a change of HPX
  that breaks it is noticed the next day.
- **Arguments of a thread.** `set_task_size(hint, f)` doesn't get the types
  of the arguments `hpx::post(f, x)` passes, so `f` is asked about with the
  parameters of its only call operator, and a generic or overloaded `f` is
  not asked about. Passing the types there would cover it.
- **Memory.** The estimate assumes that loads and stores hit the L1 cache,
  other than gathers and scatters, which get no estimate. HPX computes the
  execution time of its builtin operations from the bytes they access and the
  bandwidth of the cache level that holds the data of the loop
  (`get_task_bytes`). The plugin could report the bytes a call reads and
  writes as well, but combining them with the compute time in the way
  `task_size_and_time::factor` expects needs a separate design.
- **Vectorization.** The estimate is the time of one call that is not
  vectorized. The compiler may vectorize the loop HPX runs the calls in, and
  HPX calls a `simd_safe` function with packs of elements. Such a loop then
  takes less time per element than the estimate: a three point stencil was
  estimated at 6.0 ns a call, while its loop took 1.1 to 1.9 ns per element
  and core (see the README). Since `par` chunks by task size by default, it
  splits such a loop as if it did 3 to 6 times the work, and a step of 10000
  elements ran slower with the estimate than without it. The bytes a call
  reads and writes, at the rates HPX uses for its memory, give a time
  closer to that of such loops: with 1 ns for the 16 bytes of an element, the
  steps of 1000 elements ran 1.5 to 2.2 times faster than without a time, and
  those of 10000 as fast. Giving HPX the bytes of a call needs the fields of
  `task_size_and_time` that describe them (`bytes`, `factor`, `operations`)
  to be filled from the compiler as well.
- **Stack sizes.** The proof is deliberately narrow: any call into code
  outside the module, a lock of the C library or a print among them, makes a
  function "may suspend". A list of the functions of HPX and of the C
  library that cannot suspend an HPX thread would prove more, but each entry
  is a promise that HPX has to keep.
- **Other targets.** The plugin itself does not depend on the target, and
  the CI runs its tests on x86-64 and AArch64 Linux, on macOS on Apple
  silicon and on Windows. The tests build for x86-64 wherever the host can
  run it, to get the same numbers everywhere; on AArch64 Linux they build for
  the host. The measurements were only done on x86-64 Linux, and the costs of
  the math functions are those of glibc on x86-64.
- **Deep calls.** Both analyses follow calls 64 deep (`max_call_depth`), as
  they recurse into each callee: a chain of 10000 calls that aren't inlined
  exhausted the stack of opt. A function that calls deeper gets no estimate
  and may suspend. A result cut short this way is only kept for calls at the
  same depth or deeper, so that a function reached deep first and later
  directly still gets its estimate (test/task_size/call_depth.ll).

## Next steps

In the order in which they would help most, from the measurements above:

1. **The bytes of a call.** For each load and store of the probe whose
   address advances with an argument (`ScalarEvolution` gives the stride),
   the plugin can count the bytes a call reads and writes, and give them to
   HPX with the time of the operations (`bytes`, `operations` of
   `task_size_and_time`). `task_size_chunk_size` then takes the larger of the
   time of the bytes, at the rates HPX uses for the caches and the
   memory, and the time of the operations. For memory bound bodies this
   replaces the time of a call that isn't vectorized by the time of its
   data, which the heat equation shows to be the better one. It needs the
   time of the operations of a vectorized call as well, from the costs the
   target gives the vector instructions (`TargetTransformInfo` with vector
   types), or the bytes alone would hide compute bound bodies.
2. **The captures of a lambda.** With a profile, most loops over a length
   known at run time have an estimate, but not a loop over a row of a matrix,
   `m[i * n + j]` with a captured `n`: the plugin can't tell `n` from an index
   that is loaded for each element. A value loaded from the function object
   itself is the same for every call, so such an address advances regularly.
   The plugin has to follow the function object from the probe into the
   functions that aren't inlined for that.
3. **Functions of HPX that never suspend.** The proof stops at every call
   into the HPX library. HPX could mark the functions that don't suspend
   (`hpx::get_worker_thread_num`, the allocators, the parts of the
   algorithms that only compute) with `[[clang::annotate(...)]]`, which the
   plugin reads from `llvm.global.annotations`. The promise is then made and
   kept next to the function it is about.
4. **The arguments of a thread.** `hpx::post(f, x)` and `hpx::async(f, x)`
   know the types of their arguments; passing them to `set_task_size` would
   give generic and overloaded functions an estimate there, as the algorithms
   do and as `hpx::post` does for the stack size.
