//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// How close the plugin's estimates are to the run times measured on this
// machine: each loop body is estimated by the plugin and then timed, called
// once per element of an array that stays in the L1 cache, as a chunk of a
// parallel algorithm calls it. The loops that call the bodies are not
// vectorized: the plugin estimates the scalar body, HPX accounts for unseq
// and datapar policies itself.
//
// Prints, for each body, the estimate, the measured time and their ratio,
// and the task sizes both fall into.

#include "task_time_query.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

// Outside of the anonymous namespace, so that the copies into them are not
// dropped as stores to a global that nothing reads.
alignas(64) char copy_from[65536 + 64];
alignas(64) char copy_to[65536];

namespace {

    constexpr std::size_t elements = 2048;
    constexpr int repetitions = 20000;
    constexpr int samples = 7;

    char const* size_name(double const ns)
    {
        if (ns <= 0.0)
        {
            return "unknown";
        }
        if (ns < 100.0)
        {
            return "nano";
        }
        if (ns < 10'000.0)
        {
            return "small";
        }
        if (ns < 1'000'000.0)
        {
            return "medium";
        }
        return "large";
    }

    template <typename T>
    void escape(T& value)
    {
        asm volatile("" : : "r"(&value) : "memory");
    }

    // the median time of one call of body, in nanoseconds
    template <typename T, typename Body>
    double measure(std::vector<T>& data, Body& body, int const repeat)
    {
        std::vector<double> times;
        for (int s = 0; s != samples; ++s)
        {
            auto const start = std::chrono::steady_clock::now();
            for (int r = 0; r != repeat; ++r)
            {
#pragma clang loop vectorize(disable) interleave(disable)
                for (std::size_t i = 0; i != data.size(); ++i)
                {
                    body(data[i]);
                }
                escape(data);
            }
            auto const stop = std::chrono::steady_clock::now();
            times.push_back(
                std::chrono::duration<double, std::nano>(stop - start).count() /
                static_cast<double>(repeat) / static_cast<double>(data.size()));
        }
        std::nth_element(
            times.begin(), times.begin() + samples / 2, times.end());
        return times[samples / 2];
    }

    std::vector<double> ratios;

    template <typename T, typename Body>
    void report(char const* name, std::vector<T> data, Body body,
        int const repeat = repetitions)
    {
        double const estimated =
            static_cast<double>(task_time_of<T&>(body)) / 1000.0;
        double const measured = measure(data, body, repeat);
        double const ratio = estimated > 0.0 ? estimated / measured : 0.0;
        if (ratio > 0.0)
        {
            ratios.push_back(ratio);
        }
        std::printf("%-22s %12.3f %12.3f %8.2f   %-7s %-7s\n", name, estimated,
            measured, ratio, size_name(estimated), size_name(measured));
    }

    template <typename T>
    std::vector<T> filled(T const first, T const step)
    {
        std::vector<T> v(elements);
        T x = first;
        for (T& e : v)
        {
            e = x;
            x += step;
        }
        return v;
    }
}    // namespace

int main()
{
    std::printf("%-22s %12s %12s %8s   %-7s %-7s\n", "body", "estimate ns",
        "measured ns", "ratio", "est", "meas");

    report("2x+1", filled(0.5, 0.001), [](double& x) { x = 2.0 * x + 1.0; });
    report("horner degree 8", filled(0.1, 0.0001), [](double& x) {
        double r = 1.0;
        for (double c : {0.5, -0.25, 0.125, 3.0, -1.5, 0.75, 2.0, -0.5})
        {
            r = r * x + c;
        }
        x = r * 1e-3;
    });
    report("sqrt", filled(1.0, 0.5), [](double& x) { x = std::sqrt(x) + 1.0; });
    report("sin", filled(0.0, 0.001), [](double& x) { x = std::sin(x); });
    report("exp(log)", filled(1.0, 0.01),
        [](double& x) { x = std::exp(std::log(x)) + 0.5; });
    report("pow", filled(1.0, 0.01),
        [](double& x) { x = std::pow(x, 1.5) * 1e-3 + 1.0; });
    report("int div/mod", filled(1, 7), [](int& x) { x = x / 7 + x % 13 + 1; });
    report("branch", filled(0.0, 0.0005), [](double& x) {
        if (x > 0.5)
        {
            x = x * x;
        }
        else
        {
            x = x + 0.25;
        }
    });
    report("predicate", filled(1, 1), [](int& x) { x = (x % 3 == 0) ? 1 : 2; });
    report("inner loop 16", filled(1.0, 1.0), [](double& x) {
        double s = 0.0;
        for (int k = 0; k != 16; ++k)
        {
            s += x * static_cast<double>(k);
        }
        x = s * 1e-3;
    });
    report(
        "inner loop 256", filled(1.0, 1.0),
        [](double& x) {
            double s = 0.0;
            for (int k = 0; k != 256; ++k)
            {
                s += x / static_cast<double>(k + 1);
            }
            x = s * 1e-3;
        },
        repetitions / 16);
    report(
        "inner loop 64x64", filled(1.0, 1.0),
        [](double& x) {
            double s = 0.0;
            for (int i = 0; i != 64; ++i)
            {
                for (int j = 0; j != 64; ++j)
                {
                    s += x * static_cast<double>(i ^ j);
                }
            }
            x = s * 1e-6;
        },
        repetitions / 256);

    // copies from the L1 cache and from the L2 cache: the target gives each
    // the cost of a call, the plugin the time to move its bytes
    report(
        "copy 256 B", filled(0, 1),
        [](int& x) {
            std::memcpy(copy_to, copy_from + (x & 63), 256);
            x += copy_to[x & 63];
        },
        repetitions / 4);
    report(
        "copy 4 KiB", filled(0, 1),
        [](int& x) {
            std::memcpy(copy_to, copy_from + (x & 63), 4096);
            x += copy_to[x & 63];
        },
        repetitions / 64);
    report(
        "copy 64 KiB", filled(0, 1),
        [](int& x) {
            std::memcpy(copy_to, copy_from + (x & 63), 65536);
            x += copy_to[x & 63];
        },
        repetitions / 1024);

    std::vector<std::atomic<int>> counters(elements);
    std::vector<std::atomic<int>*> slots;
    for (auto& c : counters)
    {
        slots.push_back(&c);
    }
    report("atomic fetch_add", slots,
        [](std::atomic<int>*& c) { c->fetch_add(1); });

    std::sort(ratios.begin(), ratios.end());
    std::printf("\nratio estimate/measured: min %.2f, median %.2f, max %.2f "
                "(%zu bodies)\n",
        ratios.front(), ratios[ratios.size() / 2], ratios.back(),
        ratios.size());
    return 0;
}
