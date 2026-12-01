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

Currently there is one plugin, `hpx_task_size`. It estimates the execution
time of a function from its optimized LLVM IR and provides the estimate to
HPX through the task size traits (`hpx::traits::get_task_size`,
`hpx::traits::get_task_size_for` and `hpx::traits::get_task_time`).

This is the information a user can otherwise give by hand with
`hpx::nano_task(f)`, `hpx::with_task_size<hpx::task_size::medium>(f)` or
`hpx::timed_task(f, 250ps)`. The scheduler and `task_size_chunk_size` use it
to decide on how many cores a parallel algorithm runs and how the work is
split into chunks.

## How?

Wrap the function that is passed to the algorithm with
`hpx::compiler::inferred_task`:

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
  constant (`i < n` has no bound, `i < n && i < 16` is bounded by 16),
- contains a loop with more than one entry,
- calls a function that is not defined in the same translation unit, or that
  may be replaced at link time (a weak function),
- calls a function through a pointer, is recursive, or contains inline
  assembly,
- copies or sets a number of bytes that is only known at run time.

A plain function pointer, `inferred_task(&f)`, is called through the pointer
and has no estimate, while `inferred_task([](double& x) { f(x); })` has one.

### Optimization remarks

The plugin reports every estimate, and the reason why a function has no
estimate, as optimization remarks:

```
clang++ ... -g -Rpass-analysis=hpx-task-size -Rpass-missed=hpx-task-size
```

```
app.cpp:20:1: remark: a call of hpx_main()::$_0&, double& runs for about
  17982 ps (nano) [-Rpass-analysis=hpx-task-size]
app.cpp:23:1: remark: no run time estimate for a call of hpx_main()::$_1&,
  double&: it calls update(double&), whose code is not visible here
  (app.cpp:23:39) [-Rpass-missed=hpx-task-size]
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

## Requirements

- CMake 3.20 or newer
- LLVM 23 or newer, including its CMake configuration files (`llvm-23-dev` on
  Debian and Ubuntu)
- Clang of the same LLVM version, to compile code with the plugin
- HPX master from 2026-11-27 or newer, for `inferred_task.hpp` and the HPX
  tests (no HPX release has `hpx::traits::get_task_time` yet)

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
build directory. It can only be loaded by the Clang of the LLVM version it
was built with.

CMake options:

- `HPX_LLVM_PLUGINS_WITH_TESTS`: build the tests (Default=ON). The tests that
  use HPX are only built if HPX is found.
- `HPX_LLVM_PLUGINS_WITH_BENCHMARKS`: build the accuracy benchmark
  (Default=OFF).

## Known issues and limitations

- Only functions wrapped with `inferred_task` are estimated. Estimating every
  function passed to an algorithm would require HPX to query the estimate
  itself.
- `hpx::traits::get_task_time<F>` has no argument types, so an execution time
  can only be estimated for functions with a single, non-template call
  operator. Generic lambdas only get a task size.
- The estimate assumes that loads and stores hit the L1 cache.
- The plugin has only been tested on x86-64 Linux.

If you find a bug or have a question, please open an issue in the
[issue tracker](https://github.com/Dev10-sys/hpx-llvm-plugins/issues) of this
repository.

## License

Distributed under the Boost Software License, Version 1.0. (See accompanying
file [LICENSE_1_0.txt](LICENSE_1_0.txt) or copy at
http://www.boost.org/LICENSE_1_0.txt)
