<!-- Copyright (c) 2026 Dev10-sys                                                 -->
<!--                                                                              -->
<!-- SPDX-License-Identifier: BSL-1.0                                             -->
<!-- Distributed under the Boost Software License, Version 1.0. (See accompanying -->
<!-- file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)        -->

# LLVM plugins for HPX

Compiler plugins that give [HPX](https://github.com/TheHPXProject/hpx) what
the compiler knows about the code it runs. They are pass plugins for clang and
opt, loaded with `-fpass-plugin`, and need no change to the compiler or to
HPX.

## hpx_task_size: task sizes from the compiler

HPX lets a function say how long it runs: `hpx::nano_task(f)`,
`hpx::with_task_size<hpx::task_size::medium>(f)`, or the time of a call with
`hpx::timed_task(f, 250ps)`. The scheduler and `task_size_chunk_size` use it
to decide how many cores a loop runs on and how it is chunked. Someone has to
write these annotations, though, and for most loop bodies nobody does.

This plugin estimates the run time of a call from the optimized code of the
function and hands it to HPX through the same traits:

```cpp
#include <hpx/algorithm.hpp>
#include <hpx/compiler/inferred_task.hpp>

using hpx::compiler::inferred_task;

auto policy = hpx::execution::par.with(
    hpx::execution::experimental::task_size_chunk_size());

hpx::for_each(policy, v.begin(), v.end(),
    inferred_task([](double& x) { x = std::sin(x) * 2.0; }));
```

```sh
clang++ -std=c++20 -O2 -fpass-plugin=/path/to/hpx_task_size.so app.cpp ...
```

The plugin estimates that a call of this body runs for about 18 ns, and the
loop is chunked as if it were `hpx::timed_task(body, 18ns)`.
Built without the plugin, or with another compiler, `inferred_task(f)`
behaves as `f`.

### What the estimate is

The run time of one call, in picoseconds: the cost the target gives each
instruction (reciprocal throughput), weighted by how often it runs. Branches
are weighted by their probabilities, loops by their trip counts, calls by the
estimate of the callee, the math functions of the C library by measured
costs, and copies and fills of memory by their length. Code that can't
return (a throw, a failed bounds check) doesn't count.

There is no estimate, and the size stays unknown as without the wrapper, if
the function

- loops without a trip count that the code bounds (`i < n` has none,
  `i < n && i < 16` is at most 16), or has a loop with more than one entry,
- calls a function whose code is not in the translation unit, or that may be
  replaced when linking (a weak function),
- calls through a pointer, recurses, contains inline assembly, or copies a
  number of bytes known only at run time.

A plain function pointer, `inferred_task(&f)`, is called through the pointer
and has no estimate; `inferred_task([](double& x) { f(x); })` has one.

A size or a time the function already has always wins:
`inferred_task(hpx::large_task(f))` is a large task, and the function objects
of HPX's builtin operations (`std::plus<>`, ...) keep the run time HPX gives
them from the bytes they read and write.

### What the compiler says

```sh
clang++ ... -g -Rpass-analysis=hpx-task-size -Rpass-missed=hpx-task-size
```

```text
app.cpp:20:1: remark: a call of hpx_main()::$_0&, double& runs for about
  17982 ps (nano) [-Rpass-analysis=hpx-task-size]
app.cpp:23:1: remark: no run time estimate for a call of hpx_main()::$_1&,
  double&: it calls update(double&), whose code is not visible here
  (app.cpp:23:39) [-Rpass-missed=hpx-task-size]
```

(wrapped here; the compiler prints one line for each remark)

### How close it is

Measured with [bench/estimate_accuracy.cpp](bench/estimate_accuracy.cpp) on a
Ryzen 5 7235HS (13 loop bodies, from `2x+1` to a 64x64 loop nest):

| build | task size right | estimate / measured |
|---|---|---|
| `-march=native` | 13 of 13 | median 0.98, from 0.48 to 2.05 |
| `-march=x86-64` | 12 of 13 | median 1.97, from 0.81 to 6.56 |

Copies of 256 bytes to 64 KiB come within 0.68 to 2.88 of their measured
times. The cost model is the target's, so the estimates are best when the
code is built for the machine it runs on. See [docs/design.md](docs/design.md)
for the numbers and for why the estimates err on the high side.

### Options

- `-mllvm -hpx-task-size-cycle-ps=N`: the length of a cycle in picoseconds
  (default 333, a 3 GHz core).

With LLVM 24 an option can also be given to the plugin by name, which is
the only way for `opt`:
`-fpass-plugin-arg=hpx_task_size,-hpx-task-size-cycle-ps=N` (clang),
`-plugin-arg=hpx_task_size,-hpx-task-size-cycle-ps=N` (opt).

## Building

Needs LLVM 23 or newer with its CMake files (`llvm-23-dev` on Debian and
Ubuntu), and CMake 3.20. The HPX tests need an installed HPX (2.1 or master).

```sh
cmake -S . -B build -G Ninja \
    -DCMAKE_CXX_COMPILER=clang++-23 \
    -DLLVM_DIR=/usr/lib/llvm-23/lib/cmake/llvm \
    -DHPX_DIR=/path/to/hpx/lib/cmake/HPX
cmake --build build
ctest --test-dir build --output-on-failure
```

The plugin is `build/lib/hpx_task_size.so`. Use it with the clang of the LLVM
it was built against. Pass plugins work on Linux and macOS; clang on Windows
doesn't load them.

## Layout

- `include/hpx/compiler/inferred_task.hpp`: the wrapper and the HPX traits it
  specializes
- `plugins/task_size/`: the plugin
- `test/task_size/`: tests of the plugin alone (lit, FileCheck)
- `test/hpx/`: tests with HPX, built with and without the plugin
- `bench/`: the accuracy benchmark

## License

Distributed under the Boost Software License, Version 1.0, see
[LICENSE_1_0.txt](LICENSE_1_0.txt).
