//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "mark_expected_loops.hpp"

#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/ProfDataUtils.h>
#include <llvm/Transforms/Utils/LoopUtils.h>

namespace hpx::llvm_plugins {

    namespace {

        constexpr char const* expected_loop_attribute =
            "hpx.task_size.expected_loop";

        bool has_expected_weights(llvm::BasicBlock const& block)
        {
            return llvm::hasBranchWeightOrigin(*block.getTerminator());
        }
    }    // namespace

    bool is_expected_loop(llvm::Loop const& l)
    {
        return llvm::getBooleanLoopAttribute(&l, expected_loop_attribute);
    }

    llvm::PreservedAnalyses mark_expected_loops::run(
        llvm::Module& m, llvm::ModuleAnalysisManager& mam)
    {
        auto& fam = mam.getResult<llvm::FunctionAnalysisManagerModuleProxy>(m)
                        .getManager();
        for (llvm::Function& f : m)
        {
            if (llvm::none_of(f, has_expected_weights))
            {
                continue;
            }
            for (llvm::Loop* l :
                fam.getResult<llvm::LoopAnalysis>(f).getLoopsInPreorder())
            {
                llvm::SmallVector<llvm::BasicBlock*, 4> exiting;
                l->getExitingBlocks(exiting);
                if (llvm::any_of(exiting, [](llvm::BasicBlock const* block) {
                        return has_expected_weights(*block);
                    }))
                {
                    llvm::addStringMetadataToLoop(
                        l, expected_loop_attribute, 1);
                }
            }
        }

        // only the metadata of loops has changed
        return llvm::PreservedAnalyses::all();
    }
}    // namespace hpx::llvm_plugins
