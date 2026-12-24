//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallVector.h>

#include <cstdint>

namespace llvm {
    class AAResults;
    class CallBase;
    class Function;
    class Instruction;
    class Value;
}    // namespace llvm

namespace hpx::llvm_plugins {

    // Finds the values that are the same for every call of a loop body: those
    // it loads from its function object, such as the captures of a lambda, and
    // doesn't change.
    class captured_values
    {
    public:
        // The arguments of a function that point to the function object, a
        // bit for each of the first 32
        using argument_set = std::uint32_t;

        captured_values(
            llvm::Function& f, argument_set objects, llvm::AAResults& aa);

        [[nodiscard]] bool contains(llvm::Value const* v);

        // The arguments of call that point to the function object, for the
        // callee
        [[nodiscard]] argument_set objects_of(llvm::CallBase const& call);

    private:
        [[nodiscard]] bool points_to_object(llvm::Value const* pointer);

        argument_set objects_;
        llvm::AAResults& aa_;
        // what writes to memory that f didn't allocate on its stack
        llvm::SmallVector<llvm::Instruction const*, 8> writes_;
        llvm::DenseMap<llvm::Value const*, bool> known_;
    };

    // The function object is the first argument of a probe.
    [[nodiscard]] captured_values::argument_set function_object_of_probe(
        llvm::Function const& probe);
}    // namespace hpx::llvm_plugins
