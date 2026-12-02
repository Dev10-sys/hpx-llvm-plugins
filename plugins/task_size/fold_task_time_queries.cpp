//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "fold_task_time_queries.hpp"
#include "task_time_estimator.hpp"

#include <llvm/ADT/SetVector.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Analysis/OptimizationRemarkEmitter.h>
#include <llvm/Demangle/Demangle.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DebugInfoMetadata.h>
#include <llvm/IR/DiagnosticInfo.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Transforms/Utils/Local.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

#define DEBUG_TYPE "hpx-task-size"

namespace hpx::llvm_plugins {

    namespace {

        // The task sizes stand for a run time (nano about 1 ns), so the
        // estimate in cycles needs the length of a cycle. The default is that
        // of a core at 3 GHz.
        llvm::cl::opt<unsigned> cycle_time_ps("hpx-task-size-cycle-ps",
            llvm::cl::desc("The length of a cycle in picoseconds, for the "
                           "run times hpx-task-size estimates (default 333, "
                           "a 3 GHz core)"),
            llvm::cl::init(333));

        struct folded_query
        {
            llvm::CallBase* call;
            llvm::Function* probe;
            task_time_estimate time;
        };

        std::int64_t to_picoseconds(task_time_estimate const& time)
        {
            if (!time.known())
            {
                return 0;
            }

            // a known estimate is at least a picosecond, 0 means unknown
            double const ps = std::ceil(
                time.cycles * static_cast<double>(cycle_time_ps.getValue()));
            if (ps < 1.0)
            {
                return 1;
            }
            if (ps >=
                static_cast<double>((std::numeric_limits<std::int64_t>::max)()))
            {
                return (std::numeric_limits<std::int64_t>::max)();
            }
            return static_cast<std::int64_t>(ps);
        }

        // the names of task_size, for the remarks
        char const* size_name(std::int64_t const ps)
        {
            if (ps <= 0)
            {
                return "unknown";
            }
            if (ps < 100'000)
            {
                return "nano";
            }
            if (ps < 10'000'000)
            {
                return "small";
            }
            if (ps < 1'000'000'000)
            {
                return "medium";
            }
            return "large";
        }

        // what the probe calls, as written in hpx/compiler/inferred_task.hpp:
        // task_time_probe<F, Args...>
        std::string probed_function(llvm::Function const& probe)
        {
            std::string name = llvm::demangle(probe.getName());
            constexpr llvm::StringRef prefix =
                "hpx::compiler::detail::task_time_probe<";
            if (auto const pos = name.find(prefix.data());
                pos != std::string::npos)
            {
                auto const begin = pos + prefix.size();
                auto const end = name.rfind(">(");
                if (end != std::string::npos && end > begin)
                {
                    return name.substr(begin, end - begin);
                }
            }
            return name;
        }

        bool is_library_scope(llvm::DIScope const* scope)
        {
            for (; scope != nullptr; scope = scope->getScope())
            {
                if (auto const* ns = llvm::dyn_cast<llvm::DINamespace>(scope);
                    ns != nullptr &&
                    (ns->getName() == "hpx" || ns->getName() == "std"))
                {
                    return true;
                }
            }
            return false;
        }

        // The function the user wrote that the probe calls, for the location
        // of the remark: the query is in a header, and the user wants to see
        // their own function. The probe calls it through wrappers of HPX and
        // of the standard library, which are skipped, inlined into the probe
        // or not. Without debug info there is none.
        llvm::DISubprogram const* user_function(llvm::Function const& probe)
        {
            llvm::SmallVector<llvm::Function const*, 8> pending = {&probe};
            llvm::SmallPtrSet<llvm::Function const*, 8> seen = {&probe};
            for (std::size_t next = 0; next != pending.size(); ++next)
            {
                for (llvm::Instruction const& inst :
                    llvm::instructions(*pending[next]))
                {
                    // the frames from the innermost function outwards
                    llvm::SmallVector<llvm::DILocation const*, 8> frames;
                    for (llvm::DILocation const* l = inst.getDebugLoc().get();
                        l != nullptr; l = l->getInlinedAt())
                    {
                        frames.push_back(l);
                    }
                    // from the function inlined into this one inwards
                    for (auto it = frames.rbegin() + (frames.empty() ? 0 : 1);
                        it != frames.rend(); ++it)
                    {
                        llvm::DISubprogram const* sp =
                            (*it)->getScope()->getSubprogram();
                        if (sp != nullptr && !is_library_scope(sp))
                        {
                            return sp;
                        }
                    }

                    auto const* call = llvm::dyn_cast<llvm::CallBase>(&inst);
                    llvm::Function const* const callee =
                        call != nullptr ? call->getCalledFunction() : nullptr;
                    llvm::DISubprogram const* const sp =
                        callee != nullptr ? callee->getSubprogram() : nullptr;
                    if (sp == nullptr)
                    {
                        continue;
                    }
                    if (!is_library_scope(sp))
                    {
                        return sp;
                    }
                    if (pending.size() < 16 && seen.insert(callee).second)
                    {
                        pending.push_back(callee);
                    }
                }
            }
            return nullptr;
        }

        void emit_remark(folded_query const& query, std::int64_t const ps)
        {
            llvm::OptimizationRemarkEmitter remarks(query.call->getFunction());
            llvm::DISubprogram const* const user =
                query.probe != nullptr ? user_function(*query.probe) : nullptr;
            llvm::DiagnosticLocation const location = user != nullptr ?
                llvm::DiagnosticLocation(user) :
                llvm::DiagnosticLocation(query.call->getDebugLoc());
            llvm::BasicBlock const* const region = query.call->getParent();

            if (query.probe == nullptr)
            {
                remarks.emit([&] {
                    return llvm::OptimizationRemarkMissed(
                               DEBUG_TYPE, "UnknownProbe", query.call)
                        << "no run time estimate: the queried function is "
                           "not known at compile time";
                });
                return;
            }

            std::string const what = probed_function(*query.probe);
            if (ps == 0)
            {
                remarks.emit([&] {
                    llvm::OptimizationRemarkMissed remark(
                        DEBUG_TYPE, "NoEstimate", location, region);
                    remark << "no run time estimate for a call of "
                           << llvm::ore::NV("Function", what) << ": it "
                           << llvm::ore::NV(
                                  "Reason", query.time.unknown_reason);
                    if (query.time.location)
                    {
                        remark
                            << " ("
                            << llvm::ore::NV("ReasonLoc", query.time.location)
                            << ")";
                    }
                    return remark;
                });
                return;
            }

            remarks.emit([&] {
                return llvm::OptimizationRemarkAnalysis(
                           DEBUG_TYPE, "Estimate", location, region)
                    << "a call of " << llvm::ore::NV("Function", what)
                    << " runs for about " << llvm::ore::NV("Picoseconds", ps)
                    << " ps (" << llvm::ore::NV("Size", size_name(ps)) << ")";
            });
        }

        void replace_call(llvm::CallBase* call, std::int64_t const ps)
        {
            call->replaceAllUsesWith(
                llvm::ConstantInt::get(call->getType(), ps));
            if (auto* const invoke = llvm::dyn_cast<llvm::InvokeInst>(call))
            {
                call = llvm::changeToCall(invoke);
            }
            call->eraseFromParent();
        }
    }    // namespace

    llvm::PreservedAnalyses fold_task_time_queries::run(
        llvm::Module& m, llvm::ModuleAnalysisManager& mam)
    {
        llvm::Function* const query = m.getFunction(task_time_query_name);
        if (query == nullptr)
        {
            return llvm::PreservedAnalyses::all();
        }

        auto& fam = mam.getResult<llvm::FunctionAnalysisManagerModuleProxy>(m)
                        .getManager();

        // all estimates first: replacing a query changes the function that
        // contains it, which may itself be estimated (a task that runs an
        // algorithm on an inferred task)
        task_time_estimator estimator(fam);
        llvm::SmallVector<folded_query, 16> queries;
        for (llvm::User* user : query->users())
        {
            auto* const call = llvm::dyn_cast<llvm::CallBase>(user);
            if (call == nullptr || call->getCalledOperand() != query ||
                call->arg_size() != 1)
            {
                continue;
            }

            auto* const probe = llvm::dyn_cast<llvm::Function>(
                call->getArgOperand(0)->stripPointerCasts());
            task_time_estimate time = probe != nullptr ?
                estimator.estimate(*probe) :
                task_time_estimate{
                    0.0, "is not known at compile time", nullptr};
            queries.push_back({call, probe, std::move(time)});
        }

        if (queries.empty())
        {
            return llvm::PreservedAnalyses::all();
        }

        llvm::SmallSetVector<llvm::Function*, 16> probes;
        for (folded_query const& q : queries)
        {
            std::int64_t const ps = to_picoseconds(q.time);
            // one remark for each probe: an algorithm reads the size of its
            // function in several places
            if (q.probe == nullptr || !probes.contains(q.probe))
            {
                emit_remark(q, ps);
            }
            fam.invalidate(
                *q.call->getFunction(), llvm::PreservedAnalyses::none());
            replace_call(q.call, ps);
            if (q.probe != nullptr)
            {
                probes.insert(q.probe);
            }
        }

        // a probe is never called: once its queries are gone it can go too
        for (llvm::Function* probe : probes)
        {
            probe->removeDeadConstantUsers();
            if (probe->use_empty() && probe->isDiscardableIfUnused())
            {
                fam.clear(*probe, probe->getName());
                probe->eraseFromParent();
            }
        }

        return llvm::PreservedAnalyses::none();
    }
}    // namespace hpx::llvm_plugins
