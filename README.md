<!-- Copyright (c) 2026 Dev10-sys                                                 -->
<!--                                                                              -->
<!-- SPDX-License-Identifier: BSL-1.0                                             -->
<!-- Distributed under the Boost Software License, Version 1.0. (See accompanying -->
<!-- file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)        -->

# LLVM plugins for HPX

This repository contains Clang/LLVM pass plugins that analyze code at compile
time and pass the results to the [HPX](https://github.com/TheHPXProject/hpx)
runtime. The plugins are loaded with `-fpass-plugin` and do not require any
changes to Clang or to HPX.

WARNING: This is work in progress. The interfaces may change without notice.

## What?

Currently there is one plugin, `hpx_task_size`. From the optimized LLVM IR of
a function it

- estimates the execution time of a call, and provides the estimate to HPX
  as a task size and a time, and
- proves that a call never suspends the HPX thread that runs it, so that the
  thread needs no stack of its own (`thread_stacksize::nostack`). HPX does not
  ask for this yet.

This is the information a user can otherwise give by hand with
`hpx::nano_task(f)`, `hpx::with_task_size<hpx::task_size::medium>(f)`,
`hpx::timed_task(f, 250ps)` or `hpx::no_stack(f)`. The scheduler and
`task_size_chunk_size` use the size and the time to decide on how many cores
a parallel algorithm runs and how the work is split into chunks.

## How?

There are two ways to get the plugin's answers to HPX.

### With the functions as they are

An HPX with the change in
[HPX#8879](https://github.com/TheHPXProject/hpx/pull/8879) (branch
`compiler-task-sizes` of
[Dev10-sys/hpx](https://github.com/Dev10-sys/hpx/tree/compiler-task-sizes),
not merged yet) asks a function for its timing with the types of the
arguments it is called with, through the trait
`hpx::traits::get_task_timing_for<F, Args...>`. The header
`hpx/compiler/task_timing.hpp` specializes this trait with the estimates of the
plugin. Every function that a parallel algorithm calls without a size or a
time of its own then gets the estimate, generic lambdas included:

```cpp
hpx::for_each(policy, v.begin(), v.end(),
    [](double& x) { x = std::sin(x) * 2.0; });
```

```
clang++ -std=c++20 -O2 -I<plugin_dir>/include \
    -include hpx/compiler/task_timing.hpp \
    -fpass-plugin=<build_dir>/lib/hpx_task_size.so app.cpp ...
```

The CMake target `HPXLLVMPlugins::task_size` (see below) adds these flags.
Give them to every source file of a program: the header changes what a
template of HPX does for a function, and the linker keeps one instance of it,
so that a source file compiled without the header may lose the estimates of
another.

HPX doesn't ask a function that it calls with vector packs (`par_simd`) or
that runs a whole chunk of a loop, and it asks only for the functions of the
parallel algorithms. For `hpx::post` and `hpx::async`, use `inferred_task`.

### With inferred_task

With any HPX that has the task size traits, wrap the function that is passed
to the algorithm with `hpx::compiler::inferred_task`:

```cpp
#include <hpx/algorithm.hpp>
#include <hpx/compiler/inferred_task.hpp>

using hpx::compiler::inferred_task;

auto policy = hpx::execution::par.with(
    hpx::execution::experimental::task_size_chunk_size());

hpx::for_each(policy, v.begin(), v.end(),
    inferred_task([](double& x) { x = std::sin(x) * 2.0; }));
```

and compile with the plugin:

```
clang++ -std=c++20 -O2 -fpass-plugin=<build_dir>/lib/hpx_task_size.so app.cpp ...
```

For this example the plugin estimates about 18 ns per call, and the loop is
chunked as if the function had been given as `hpx::timed_task(f, 18ns)`.
Without the plugin, or with a compiler other than Clang, `inferred_task(f)`
behaves exactly like `f`.

A task size or execution time given by the user always takes precedence over
the estimate, as described in
[HPX#7837](https://github.com/TheHPXProject/hpx/issues/7837). For example,
`inferred_task(hpx::large_task(f))` is a large task. The function objects of
HPX's builtin operations (`std::plus<>`, ...) keep the execution time that
HPX computes from the number of bytes they access.

### How the estimate is computed

The estimate is the sum of the costs the target assigns to the instructions
(reciprocal throughput, from `TargetTransformInfo`), each weighted by how
often the instruction is executed per call: branches by their probabilities,
loops by their trip counts from `ScalarEvolution`, and calls by the estimate
of the callee. Math functions of the C library and copies and fills of memory
(`memcpy`, `memset`) are handled separately, since the target does not
provide usable costs for them. Code that cannot return (a `throw`, a failed
bounds check) is not counted. See [docs/design.md](docs/design.md) for the
details.

No estimate is computed, and the task size stays unknown, if the function

- contains a loop whose trip count is neither constant nor bounded by a
  constant (`i < n` has no bound, `i < n && i < 16` is bounded by 16), unless
  a profile counted its iterations (see below),
- contains a loop with more than one entry,
- calls a function that is not defined in the same translation unit, or that
  may be replaced at link time (a weak function),
- calls a function through a pointer, is recursive, or contains inline
  assembly,
- never returns, such as an endless loop or a function that always throws,
- copies or sets a number of bytes that is only known at run time,
- reads or writes memory at an address computed from data it loads, such as
  `v[index[i]]` or `histogram[x].fetch_add(1)`. Such an access takes a few
  cycles or a few hundred, depending on whether the data is in the cache. It
  is estimated if the array is a global or local array of at most 32 KiB
  whose length is known (not `extern int table[];`), or if the offsets span
  at most 32 KiB (`v[x & 63]`). The rows of a matrix are estimated as well:
  `m[i * n + j]` in a loop over `j` with a captured `n`.

A plain function pointer, `inferred_task(&f)`, is called through the pointer
and has no estimate, while `inferred_task([](double& x) { f(x); })` has one.

### Loops whose length is known only at run time

For these loops the plugin reads the number of iterations from a profile.
Build the program once to count them and once with the profile:

```cmake
add_executable(app_count app.cpp)
target_link_libraries(
  app_count PRIVATE HPX::hpx HPXLLVMPlugins::count_iterations
)

add_executable(app app.cpp)
target_link_libraries(app PRIVATE HPX::hpx HPXLLVMPlugins::task_size)
target_compile_options(app PRIVATE -fprofile-instr-use=app.profdata)
```

and run the first one in between, with the lengths the program normally has:

```
LLVM_PROFILE_FILE=app.profraw ./app_count
llvm-profdata merge app.profraw -o app.profdata
```

Without CMake, the flags that count are `-fprofile-instr-generate
-fprofile-update=atomic`. See [test/package](test/package) for a complete
example.

### How a function is proven never to suspend

An HPX thread suspends only in the code of the HPX library that switches
threads, which the translation unit does not contain. A call of a function
never suspends if every path it can take, the ones that throw included,
calls only

- functions defined in the translation unit that never suspend themselves,
- intrinsics that call no other code (`llvm.memcpy`, `llvm.sqrt`, ...), and
- functions of the C and C++ runtime libraries that cannot reach HPX: the
  math functions, `malloc`, `free`, the global `operator new` and
  `operator delete`, and the functions that throw and catch exceptions.

Any other call, a call through a pointer, inline assembly or recursion makes
the answer "may suspend", whether the function would suspend or not: a lock
of the C library (`std::mutex`) blocks the core but does not suspend the HPX
thread, and is still not proven. A thread without a stack that suspends ends
the program, so unlike the estimate, the answer is a guarantee. It assumes
that the allocation functions don't suspend: a program that replaces the
global `operator new` by one that waits for HPX threads must not use it.

### Optimization remarks

The plugin reports every estimate, and the reason why a function has no
estimate, as optimization remarks. The functions of HPX itself, such as the
tasks it creates for the chunks of a loop, get no remark for a missing
estimate.

```
clang++ ... -g -Rpass-analysis=hpx-task-size -Rpass-missed=hpx-task-size
```

```
app.cpp:20:1: remark: a call of hpx_main()::$_0&, double& runs for about
  17982 ps (nano) [-Rpass-analysis=hpx-task-size]
app.cpp:23:1: remark: no run time estimate for a call of hpx_main()::$_1&,
  double&: it calls update(double&), whose code is not visible here
  (app.cpp:23:39) [-Rpass-missed=hpx-task-size]
app.cpp:31:1: remark: a call of hpx_main()::$_2& never suspends, it needs
  no stack (nostack) [-Rpass-analysis=hpx-task-size]
```

(Each remark is printed on a single line, they are wrapped here.)

### Options

- `-mllvm -hpx-task-size-cycle-ps=<N>`: the duration of a clock cycle in
  picoseconds (Default=333, a 3 GHz core).

Since LLVM 24, plugin options can also be passed by the name of the plugin,
with `-fpass-plugin-arg=hpx_task_size,<option>` for clang and
`-plugin-arg=hpx_task_size,<option>` for opt. For opt this is the only way to
pass them.

## Accuracy

`bench/estimate_accuracy.cpp` compares the estimates with measured execution
times. On an AMD Ryzen 5 7235HS, for 13 loop bodies ranging from `2 * x + 1`
to a 64x64 loop nest:

| Build | Correct task size | Estimate / measured |
|---|---|---|
| `-march=native` | 13 of 13 | median 0.98, from 0.48 to 2.05 |
| `-march=x86-64` | 12 of 13 | median 1.97, from 0.81 to 6.56 |

For copies of 256 bytes to 64 KiB the ratio is between 0.68 and 2.88. The
estimates are most accurate if the code is compiled for the machine it runs
on, since the cost model is the one of the target. They are more often too
high than too low, which is intentional (see [docs/design.md](docs/design.md)).

## Loops with the estimate

`bench/inferred_task_loops.cpp` runs `hpx::for_each` over `n` elements with
`par` (par), with `par.with(task_size_chunk_size())` and
`inferred_task(body)` (inferred), and with the same policy and
`hpx::timed_task(body, t)` (timed), where `t` is the time of a call measured
on one core before. Each loop runs many times in the same process. The table
shows the median time of a loop with 8 threads on the machine above, under
WSL 1, from two runs, with the first version of HPX#8879 (HPX master of
2026-12-19, where `par` chunks by task size itself and runs on the suspending
fork-join executor):

| Body | n | Call | Estimate | par | inferred | timed |
|---|---:|---:|---:|---:|---:|---:|
| `2 * x + 1` | 100 | 10 ns | 2.0 ns | 2.9 to 3.0 us | 1.0 us | 1.0 us |
| `2 * x + 1` | 1000 | 0.8 to 1.4 ns | 2.0 ns | 2.9 to 3.0 us | 1.2 to 1.3 us | 0.8 to 1.2 us |
| `2 * x + 1` | 10000 | 0.6 ns | 2.0 ns | 3.4 to 3.8 us | 4.3 us | 4.1 us |
| `sin` | 100 | 27 ns | 18 ns | 2.9 to 3.1 us | 2.6 us | 2.5 to 2.6 us |
| `sin` | 1000 | 17 ns | 18 ns | 4.6 to 4.9 us | 5.9 to 6.2 us | 5.2 to 5.7 us |
| `sin` | 10000 | 10 ns | 18 ns | 23.2 to 24.0 us | 22.9 to 28.3 us | 23.6 to 24.5 us |
| Inner loop of 256 | 10 | 540 to 580 ns | 3838 ns | 3.3 to 3.5 us | 3.7 to 4.4 us | 3.9 to 4.7 us |
| Inner loop of 256 | 100 | 283 to 463 ns | 3838 ns | 13.9 to 14.8 us | 13.8 to 14.3 us | 14.2 to 14.6 us |
| 4 random loads | 1000 | 69 to 73 ns | none | 14.9 to 15.6 us | 13.8 to 14.7 us | 16.9 to 17.2 us |

- Loops of 100 and 1000 cheap bodies are 2.4 to 3 times faster than with
  `par`, as fast as with the measured time: `par` chunks by task size, but it
  has no size for a body that gives none.
- `2 * x + 1` over 10000 elements and `sin` over 1000 are up to 1.3 times
  slower than with `par`, with the measured time as well: that is how
  `task_size_chunk_size` splits this much work, not an error of the estimate.
- The inner loop of 256 iterations is vectorized, and its estimate, the time
  of the loop without vectorization, is 7 to 13 times the measured time (see
  [docs/design.md](docs/design.md)). The loops over it take about as long as
  with `par`.
- The body with four dependent loads from a table of 128 MiB has no estimate.
  With the estimate the target's costs give (3.7 ns, while a call took 77 to
  585 ns), which the plugin computed before it left such bodies without one,
  the loop over 1000 elements ran 2.0 to 2.4 times slower than with `par`
  (HPX master of 2026-11-29).
- For 10^6 elements, and for the inner loop over 10000 elements, the times
  varied more between runs than between `par`, inferred and timed.

### With the functions as they are

These numbers are from the first version of HPX#8879, which asked the plugin
itself.

A step of a heat equation, a `for_loop` over a three point stencil and a
`transform` that copies the result back, both with generic lambdas and plain
`par`, was built against this version (HPX master of 2026-12-19), once with
`HPXLLVMPlugins::task_size` and once without. To see what a time computed from
the bytes of an element would do, a third build gives both bodies 1 ns by hand
with `hpx::timed_task` (16 bytes read and written at 16 bytes per ns). The
table shows the median time of a step with 4 threads, from six interleaved runs
(three for the third build) on the machine above under WSL 1:

| n | With the plugin | Without | 1 ns by hand |
|---:|---:|---:|---:|
| 1000 | 2.4 to 2.8 us | 2.2 to 3.3 us | 1.5 us |
| 10000 | 6.1 to 10.0 us | 4.1 to 6.8 us | 4.9 to 6.3 us |
| 100000 | 27.2 to 47.4 us | 29.4 to 52.1 us | 28.5 to 34.7 us |

The results are the same in all three. The stencil is estimated at 6.0 ns a
call and the copy at 0.33 ns. Those are the times of calls that are not
vectorized (see [docs/design.md](docs/design.md)). The steps of 100000
elements with the plugin, which run on all 4 cores, take 1.1 to 1.9 ns per
element and core for both loops together, so the estimate is 3 to 6 times too
high. At 10000 elements, `par` splits the loop for the 60 us of work the
estimate gives, and the step is slower than without it. The time of the bytes
makes the steps of 1000 elements 1.5 to 2.2 times faster, and those of 10000
as fast as without an estimate.

### With a profile

`bench/counted_loops.cpp` has three loops whose bodies loop over a length known
only at run time. They were built with the profile of a run, without and with
the plugin. The table shows the median time with plain `par` on 4 threads of
the machine above, from 24 pairs of runs, and the 95% interval of the change:

| Body | Inner length | n | Without | With the plugin | Change |
|---|---:|---:|---:|---:|---:|
| Matrix row times vector | 100 | 100 | 4.5 us | 4.8 us | +5 to +9% |
| Matrix row times vector | 100 | 1000 | 24.0 us | 25.1 us | 0 to +3% |
| Matrix row times vector | 1000 | 1000 | 332 us | 320 us | -9 to -1% |
| Sum of a row | 100 | 100 | 4.5 us | 5.0 us | +5 to +9% |
| Sum of a row | 100 | 1000 | 25.8 us | 26.7 us | -1 to +5% |
| Sum of a row | 1000 | 1000 | 331 us | 322 us | -7 to -2% |
| Steps of a Mandelbrot point | 100 | 100 | 7.5 us | 7.4 us | 0 to +7% |
| Steps of a Mandelbrot point | 100 | 1000 | 55.5 us | 52.2 us | -12 to -1% |
| Steps of a Mandelbrot point | 1000 | 1000 | 532 us | 455 us | -18 to -8% |

The estimate helps the longer loops, most of all the one whose calls take
different times. Loops of 4 to 8 microseconds are 5 to 8% slower.

## Tests with applications

The plugin was used with two HPX applications, with their loop bodies
wrapped with `inferred_task` and their execution policies changed to
`par.with(task_size_chunk_size())`.

[parallelnumericalintegration](https://github.com/STEllAR-GROUP/parallelnumericalintegration)
contains the examples of P. Diehl, S. R. Brandt and H. Kaiser, "Shared memory
parallelism in Modern C++ and HPX" (WAMTA 2023). The body of the `for_each`
of the Taylor series (`taylor_par_hpx`) is estimated at 61.6 ns. The body of
the `for_loop` of the Mandelbrot set (`set_par_hpx`) has no estimate, since
its inner loop over the pixels of a row (`j < pixel_y`) has no bound, and
the remark points at that loop. The results are the same as without the plugin.
The examples time a single call of their algorithms right after HPX has
started. For 1000 terms, that time varied from run to run between 0.7 and
64 ms for the original program, and between 0.2 and 34 ms with the changed
policy compiled without the plugin, so the examples cannot show the effect
of the estimate. Built unchanged against the first version of HPX#8879, with
only flags added, the Taylor body gets the same estimate of 61.6 ns, the
Mandelbrot loop the same remark, and the results are again the same as without
the plugin.

[Octo-Tiger](https://github.com/STEllAR-GROUP/octotiger) uses HPX's parallel
algorithms only in the five `for_loop`s of its legacy gravity kernels
(`src/grid_fmm.cpp`). They run in parallel with `OCTOTIGER_WITH_GRAV_PAR=ON`,
and are used with `--monopole_host_kernel_type=LEGACY
--multipole_host_kernel_type=LEGACY`. None of the five bodies has an estimate:
four loop over interaction lists whose lengths are loaded from memory, and all
five take a spinlock (one only with the fix described below), whose wait loop
has no bound either. Each remark points at the first such loop in its body.
Without an estimate, `task_size_chunk_size` chunks a loop as `par` does. The
time of a gravity solve of the solid sphere test (median of 10 runs with 8
threads) was the same within the variation between runs, and so were the
results, which match Octo-Tiger's reference values:

| `max_level` | par | inferred |
|---:|---:|---:|
| 3 | 413 ms | 420 ms |
| 4 | 2478 ms | 2419 ms |

One of the five loops (in `compute_boundary_interactions_monopole_monopole`)
adds to the expansions without the lock that the other four take, so that its
results change from run to run with more than one thread. The measurements
were done with the lock added. With it, Octo-Tiger's 118 tests of the legacy
kernels passed in both builds, except the white dwarf equilibrium test, which
needs HPX with networking, and, in the run with the plugin, two of the values
the star test prints at time step 11 (`ur` and `vr`). These values change from
run to run with or without the plugin: in three more runs of the star test in
each build, `ur` and `vr` differed from the reference in one of the three,
together with the position the test prints with them, while `a`, `ul`, `vl` and
the comparison of the output files matched in every run.

## Requirements

- CMake 3.20 or newer
- LLVM 23 or newer, including its CMake configuration files (`llvm-23-dev` on
  Debian and Ubuntu)
- Clang of the same LLVM version, to compile code with the plugin
- For the tests, `lit`, `FileCheck` and `not` (`llvm-23-tools` on Debian and
  Ubuntu; elsewhere `pip install lit`), and the profile library of
  compiler-rt for the test that uses a profile, which is skipped without it
- HPX master from 2026-11-27 or newer, for `inferred_task.hpp` and the HPX
  tests (no HPX release has `hpx::traits::get_task_time` yet)

## Platforms

The CI builds the plugin and runs its tests on

- Linux on x86-64, with LLVM 23 and 24 from
  [apt.llvm.org](https://apt.llvm.org), and with AddressSanitizer and
  UndefinedBehaviorSanitizer,
- Linux on AArch64, with LLVM 23,
- macOS on Apple silicon, with the LLVM of Homebrew,
- Windows, with the LLVM of the CLANG64 environment of
  [MSYS2](https://www.msys2.org).

The HPX tests run on Linux and macOS. HPX does not build with the Clang of
MSYS2 yet, so on Windows only the tests of the plugin run.

A plugin can only be loaded by a `clang` and `opt` that link LLVM as a shared
library. This is the case for the packages above, but not for the official
LLVM installer for Windows. Intel Macs are not tested, since Homebrew no
longer provides LLVM for them.

## Building

```
mkdir -p build
cd build
cmake .. -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_COMPILER=clang++-23 \
    -DLLVM_DIR=/usr/lib/llvm-23/lib/cmake/llvm \
    -DHPX_DIR=<hpx_dir>
cmake --build .
ctest --output-on-failure
```

where `<hpx_dir>` is the directory containing the HPX CMake configuration
files (`<prefix>/lib/cmake/HPX`). The plugin is `lib/hpx_task_size.so` in the
build directory (`lib/hpx_task_size.dll` on Windows). It can only be loaded
by the Clang of the LLVM version it was built with.

CMake options:

- `HPX_LLVM_PLUGINS_WITH_TESTS`: build the tests (Default=ON). The tests that
  use HPX are only built if HPX is found.
- `HPX_LLVM_PLUGINS_WITH_BENCHMARKS`: build the benchmarks (Default=OFF).
  All but `estimate_accuracy` are only built if HPX is found. Building
  `counted_loops_profile` runs `counted_loops_count` for its profile.
- `HPX_LLVM_PLUGINS_WITH_WARNINGS_AS_ERRORS`: turn the compiler's warnings
  for the plugin into errors (Default=OFF, ON in the CI).
- `HPX_LLVM_PLUGINS_LIT`: the `lit` to run the tests with, if CMake does not
  find it next to the LLVM tools.

### Using the installed plugin from CMake

`cmake --install . --prefix <prefix>` installs the plugin, the header
`hpx/compiler/inferred_task.hpp` and a CMake package configuration. A project
uses them with

```cmake
find_package(HPX REQUIRED)
find_package(HPXLLVMPlugins 0.1 REQUIRED)
target_link_libraries(app PRIVATE HPX::hpx HPXLLVMPlugins::task_size)
```

and `-DCMAKE_PREFIX_PATH=<prefix>`. The target `HPXLLVMPlugins::task_size`
adds the include directory. If the C++ compiler is the Clang of the LLVM
version the plugin was built with, it loads the plugin as well
(`-fpass-plugin`) and includes `hpx/compiler/task_timing.hpp` in every C++ file
(`-include`). With any other compiler it prints a warning, and
`inferred_task(f)` behaves like `f`.

## Known issues and limitations

- Without the change to HPX described above, only functions wrapped with
  `inferred_task` are estimated, and `hpx::traits::get_task_time<F>` has no
  argument types: an execution time can only be estimated for functions with
  a single, non-template call operator, and generic lambdas only get a task
  size.
- HPX passes the outer indices of `for_each_index` as lvalues. The plugin
  can't tell them from the elements of a range, so a function that addresses
  memory with them, as `m[i * n + j]`, has no estimate.
- HPX doesn't use the proof that a function never suspends yet.
- The headers have not been tested with HPX built as C++ modules.
- The estimate assumes that loads and stores hit the L1 cache, other than
  those at addresses computed from loaded data.
- A good estimate does not always make a loop faster: how many cores a loop
  gets for an estimate is decided by `task_size_chunk_size` (see `sin` over
  1000 elements above).
- The estimates were compared with measured times on x86-64 only, on Linux
  and on Windows. On other targets they use the costs of that target, and the
  costs of the math functions measured with glibc on x86-64. On Windows, a
  copy of 64 KiB took eight times its estimate (see
  [docs/design.md](docs/design.md#accuracy)).

If you find a bug or have a question, please open an issue in the
[issue tracker](https://github.com/Dev10-sys/hpx-llvm-plugins/issues) of this
repository.

## License

Distributed under the Boost Software License, Version 1.0. (See accompanying
file [LICENSE_1_0.txt](LICENSE_1_0.txt) or copy at
http://www.boost.org/LICENSE_1_0.txt)
