//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "fold_task_time_queries.hpp"

#include <llvm/Config/llvm-config.h>
#include <llvm/IR/PassManager.h>
#include <llvm/Passes/OptimizationLevel.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Plugins/PassPlugin.h>

namespace {

    void register_callbacks(llvm::PassBuilder& builder)
    {
        // opt -passes=hpx-task-size
        builder.registerPipelineParsingCallback(
            [](llvm::StringRef name, llvm::ModulePassManager& passes,
                llvm::ArrayRef<llvm::PassBuilder::PipelineElement>) {
                if (name != "hpx-task-size")
                {
                    return false;
                }
                passes.addPass(hpx::llvm_plugins::fold_task_time_queries());
                return true;
            });

        // In the default pipelines the queries are folded after inlining and
        // simplification, so that the estimates see the code that runs, and
        // before vectorization, which HPX accounts for itself (unseq and
        // datapar policies). The pre-link step of ThinLTO has no optimizer
        // early extension point, there the last one folds them. The pass does
        // nothing once the queries are gone.
        builder.registerOptimizerEarlyEPCallback(
            [](llvm::ModulePassManager& passes, llvm::OptimizationLevel,
                llvm::ThinOrFullLTOPhase) {
                passes.addPass(hpx::llvm_plugins::fold_task_time_queries());
            });
        builder.registerOptimizerLastEPCallback(
            [](llvm::ModulePassManager& passes, llvm::OptimizationLevel,
                llvm::ThinOrFullLTOPhase) {
                passes.addPass(hpx::llvm_plugins::fold_task_time_queries());
            });
    }
}    // namespace

extern "C" LLVM_ATTRIBUTE_VISIBILITY_DEFAULT ::llvm::PassPluginLibraryInfo
llvmGetPassPluginInfo()
{
    return {LLVM_PLUGIN_API_VERSION, "hpx_task_size", LLVM_VERSION_STRING,
        &register_callbacks};
}
