//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <llvm/ADT/StringRef.h>
#include <llvm/IR/PassManager.h>

namespace llvm {
    class Loop;
    class Module;
}    // namespace llvm

namespace hpx::llvm_plugins {

    // Marks the loops that end at a branch with the weights of
    // __builtin_expect or [[likely]]. These weights say which way the branch
    // goes, not how often the loop iterates. Rotating the loop computes new
    // weights from them, which look like the counts of a profile, so the pass
    // has to run before the loops are rotated.
    class mark_expected_loops
      : public llvm::RequiredPassInfoMixin<mark_expected_loops>
    {
    public:
        llvm::PreservedAnalyses run(
            llvm::Module& m, llvm::ModuleAnalysisManager& mam);
    };

    [[nodiscard]] bool is_expected_loop(llvm::Loop const& l);
}    // namespace hpx::llvm_plugins
