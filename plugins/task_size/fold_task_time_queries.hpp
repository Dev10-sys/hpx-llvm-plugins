//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <llvm/IR/PassManager.h>

namespace llvm {
    class Module;
}    // namespace llvm

namespace hpx::llvm_plugins {

    // Replaces each call of hpx_task_time_ps_v1(probe) by the estimated run
    // time of one call of probe in picoseconds, 0 if there is no estimate,
    // and each call of hpx_task_never_suspends_v1(probe) by 1 if a call of
    // probe never suspends, else 0. Removes the probes that are no longer
    // used. Emits an analysis remark (-Rpass-analysis=hpx-task-size) for each
    // answer and a missed remark (-Rpass-missed=hpx-task-size) with the
    // reason for each function without one. The pass is required: the
    // queries must not survive into the object, even at -O0.
    class fold_task_time_queries
      : public llvm::RequiredPassInfoMixin<fold_task_time_queries>
    {
    public:
        llvm::PreservedAnalyses run(
            llvm::Module& m, llvm::ModuleAnalysisManager& mam);
    };
}    // namespace hpx::llvm_plugins
