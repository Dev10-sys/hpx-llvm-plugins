//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "fold_task_time_queries.hpp"
#include "mark_expected_loops.hpp"

#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/IR/PassManager.h>
#include <llvm/Passes/OptimizationLevel.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Plugins/PassPlugin.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/raw_ostream.h>

#include <string>

namespace {

#if LLVM_PLUGIN_API_VERSION >= 3
    // The plugin's options given as -plugin-arg=hpx_task_size,<option> (opt)
    // or -fpass-plugin-arg=hpx_task_size,<option> (clang). Since LLVM 24 opt
    // loads the plugins after it has parsed its command line, so that the
    // options of a plugin reach it only this way.
    llvm::Error parse_arguments(llvm::ArrayRef<char const*> args)
    {
        llvm::SmallVector<char const*, 4> argv = {"hpx_task_size"};
        llvm::append_range(argv, args);

        std::string message;
        llvm::raw_string_ostream os(message);
        if (!llvm::cl::ParseCommandLineOptions(
                static_cast<int>(argv.size()), argv.data(), "", &os))
        {
            return llvm::createStringError(llvm::StringRef(message).trim());
        }
        return llvm::Error::success();
    }
#endif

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

        // Before inlining and the optimizations of loops.
        builder.registerPipelineEarlySimplificationEPCallback(
            [](llvm::ModulePassManager& passes, llvm::OptimizationLevel,
                llvm::ThinOrFullLTOPhase) {
                passes.addPass(hpx::llvm_plugins::mark_expected_loops());
            });

        // In the default pipelines the queries are folded after inlining and
        // simplification, so that the estimates see the code that runs, and
        // before vectorization, which HPX accounts for itself (unseq and
        // datapar policies). The pre-link pipeline of ThinLTO has no optimizer
        // early extension point, so the pass also runs at the optimizer last
        // extension point. It does nothing once the queries are replaced.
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
    llvm::PassPluginLibraryInfo info = {LLVM_PLUGIN_API_VERSION,
        "hpx_task_size", LLVM_VERSION_STRING, &register_callbacks};
#if LLVM_PLUGIN_API_VERSION >= 3
    info.ParseArguments = &parse_arguments;
#endif
    return info;
}
