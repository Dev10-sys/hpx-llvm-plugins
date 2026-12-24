//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "fold_task_time_queries.hpp"
#include "suspension_analysis.hpp"
#include "task_time_estimator.hpp"

#include <llvm/ADT/SetVector.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Analysis/OptimizationRemarkEmitter.h>
#include <llvm/Analysis/ProfileSummaryInfo.h>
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

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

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

        // what the probe calls, as written in hpx/compiler/inferred_task.hpp
        // and in HPX's task_size.hpp: task_time_probe<F, Args...>
        std::string probed_function(llvm::Function const& probe)
        {
            std::string name = llvm::demangle(probe.getName());
            constexpr llvm::StringRef prefix = "::task_time_probe<";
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

        // The qualified name of the queried function (see probed_function)
        // or, for a lambda, of the function it is written in, whose return
        // type comes first if it is a template: "hpx::f<int>" for
        // "void hpx::f<int>(int)::'lambda'(int)&, int".
        llvm::StringRef scope_name(llvm::StringRef const what)
        {
            int depth = 0;
            std::size_t name_begin = 0;
            for (std::size_t i = 0; i != what.size(); ++i)
            {
                switch (what[i])
                {
                case '(':
                    if (depth == 0)
                    {
                        constexpr llvm::StringRef anonymous =
                            "(anonymous namespace)";
                        if (what.substr(i).starts_with(anonymous))
                        {
                            i += anonymous.size() - 1;
                            break;
                        }
                        llvm::StringRef const before = what.take_front(i);
                        if (!before.ends_with("decltype") &&
                            !before.ends_with("operator"))
                        {
                            // the parameters of the enclosing function
                            return what.slice(name_begin, i);
                        }
                    }
                    ++depth;
                    break;
                case '<':
                case '[':
                    ++depth;
                    break;
                case ')':
                case '>':
                case ']':
                    --depth;
                    break;
                case ' ':
                    if (depth == 0)
                    {
                        name_begin = i + 1;
                    }
                    break;
                case ',':
                    if (depth == 0)
                    {
                        // the end of the function, the arguments follow
                        return what.take_front(i);
                    }
                    break;
                default:
                    break;
                }
            }
            return what;
        }

        // Whether the queried function (see probed_function) belongs to
        // HPX, such as the task HPX creates for the chunks of a loop. Its
        // user can't act on a missing answer, so it gets no remark for one.
        bool is_library_task(llvm::StringRef const what)
        {
            return scope_name(what).starts_with("hpx::");
        }

        // Whether sp is a function of HPX or of the standard library: by its
        // namespace, or, as the debug info of -gline-tables-only has no
        // namespaces, by the directory of its header.
        bool is_library_function(llvm::DISubprogram const* sp)
        {
            for (llvm::DIScope const* scope = sp; scope != nullptr;
                scope = scope->getScope())
            {
                if (auto const* ns = llvm::dyn_cast<llvm::DINamespace>(scope);
                    ns != nullptr &&
                    (ns->getName() == "hpx" || ns->getName() == "std"))
                {
                    return true;
                }
            }

            llvm::DIFile const* const file = sp->getFile();
            if (file == nullptr)
            {
                return false;
            }
            std::string path =
                file->getDirectory().str() + "/" + file->getFilename().str();
            std::replace(path.begin(), path.end(), '\\', '/');
            return path.find("/include/hpx/") != std::string::npos ||
                path.find("/include/c++/") != std::string::npos;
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
                        if (sp != nullptr && !is_library_function(sp))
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
                    if (!is_library_function(sp))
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

        // The function the user wrote or, if none is left in the probe (a
        // function folded to a constant), the place in the user's code that
        // asked, outside of the headers the query is inlined from.
        llvm::DiagnosticLocation remark_location(
            llvm::CallBase const* call, llvm::Function const* probe)
        {
            if (llvm::DISubprogram const* const user =
                    probe != nullptr ? user_function(*probe) : nullptr)
            {
                return llvm::DiagnosticLocation(user);
            }
            for (llvm::DILocation const* l = call->getDebugLoc().get();
                l != nullptr; l = l->getInlinedAt())
            {
                llvm::DISubprogram const* const sp =
                    l->getScope()->getSubprogram();
                if (sp != nullptr && !is_library_function(sp))
                {
                    return llvm::DiagnosticLocation(llvm::DebugLoc(l));
                }
            }
            return llvm::DiagnosticLocation(call->getDebugLoc());
        }

        void emit_remark(folded_query const& query, std::int64_t const ps)
        {
            llvm::OptimizationRemarkEmitter remarks(query.call->getFunction());
            llvm::DiagnosticLocation const location =
                remark_location(query.call, query.probe);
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
                if (is_library_task(what))
                {
                    return;
                }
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

        struct folded_stack_query
        {
            llvm::CallBase* call;
            llvm::Function* probe;
            suspension_result suspension;
        };

        void emit_stack_remark(folded_stack_query const& query)
        {
            llvm::OptimizationRemarkEmitter remarks(query.call->getFunction());
            if (query.probe == nullptr)
            {
                remarks.emit([&] {
                    return llvm::OptimizationRemarkMissed(
                               DEBUG_TYPE, "UnknownStackProbe", query.call)
                        << "no stack size: the queried function is not known "
                           "at compile time";
                });
                return;
            }

            llvm::DiagnosticLocation const location =
                remark_location(query.call, query.probe);
            llvm::BasicBlock const* const region = query.call->getParent();
            std::string const what = probed_function(*query.probe);
            if (query.suspension.never_suspends())
            {
                remarks.emit([&] {
                    return llvm::OptimizationRemarkAnalysis(
                               DEBUG_TYPE, "NeverSuspends", location, region)
                        << "a call of " << llvm::ore::NV("Function", what)
                        << " never suspends, it needs no stack (nostack)";
                });
                return;
            }
            if (is_library_task(what))
            {
                return;
            }

            remarks.emit([&] {
                llvm::OptimizationRemarkMissed remark(
                    DEBUG_TYPE, "MaySuspend", location, region);
                remark << "a call of " << llvm::ore::NV("Function", what)
                       << " may suspend: it "
                       << llvm::ore::NV("Reason", query.suspension.reason);
                if (query.suspension.location)
                {
                    remark << " ("
                           << llvm::ore::NV(
                                  "ReasonLoc", query.suspension.location)
                           << ")";
                }
                return remark;
            });
        }

        void replace_call(llvm::CallBase* call, std::int64_t const value)
        {
            call->replaceAllUsesWith(
                llvm::ConstantInt::get(call->getType(), value));
            if (auto* const invoke = llvm::dyn_cast<llvm::InvokeInst>(call))
            {
                call = llvm::changeToCall(invoke);
            }
            call->eraseFromParent();
        }

        // The calls of query with the probe each one asks about, nullptr if
        // it isn't known at compile time. Other uses of query are no queries,
        // nor are the calls of a function of the same name that doesn't take
        // a pointer and return an integer.
        llvm::SmallVector<std::pair<llvm::CallBase*, llvm::Function*>, 16>
        calls_of(llvm::Function* const query)
        {
            llvm::SmallVector<std::pair<llvm::CallBase*, llvm::Function*>, 16>
                calls;
            if (query == nullptr)
            {
                return calls;
            }
            for (llvm::User* user : query->users())
            {
                auto* const call = llvm::dyn_cast<llvm::CallBase>(user);
                if (call == nullptr || call->getCalledOperand() != query ||
                    call->arg_size() != 1 ||
                    !call->getArgOperand(0)->getType()->isPointerTy() ||
                    !call->getType()->isIntegerTy())
                {
                    continue;
                }
                calls.emplace_back(call,
                    llvm::dyn_cast<llvm::Function>(
                        call->getArgOperand(0)->stripPointerCasts()));
            }
            return calls;
        }
    }    // namespace

    llvm::PreservedAnalyses fold_task_time_queries::run(
        llvm::Module& m, llvm::ModuleAnalysisManager& mam)
    {
        auto& fam = mam.getResult<llvm::FunctionAnalysisManagerModuleProxy>(m)
                        .getManager();

        // All answers first: replacing a query changes the function that
        // contains it, which may itself be asked about (a task that runs an
        // algorithm on another task).
        task_time_estimator estimator(fam,
            mam.getResult<llvm::ProfileSummaryAnalysis>(m)
                .hasInstrumentationProfile());
        llvm::SmallVector<folded_query, 16> queries;
        for (auto const& [call, probe] :
            calls_of(m.getFunction(task_time_query_name)))
        {
            task_time_estimate time = probe != nullptr ?
                estimator.estimate(*probe) :
                task_time_estimate{
                    0.0, "is not known at compile time", nullptr};
            queries.push_back({call, probe, std::move(time)});
        }

        suspension_analysis suspensions(fam);
        llvm::SmallVector<folded_stack_query, 16> stack_queries;
        for (auto const& [call, probe] :
            calls_of(m.getFunction(never_suspends_query_name)))
        {
            suspension_result suspension = probe != nullptr ?
                suspensions.check(*probe) :
                suspension_result{"is not known at compile time", nullptr};
            stack_queries.push_back({call, probe, std::move(suspension)});
        }

        if (queries.empty() && stack_queries.empty())
        {
            return llvm::PreservedAnalyses::all();
        }

        // one remark for each probe and query: an algorithm reads the size
        // of its function in several places
        llvm::SmallSetVector<llvm::Function*, 16> probes;
        for (folded_query const& q : queries)
        {
            std::int64_t const ps = to_picoseconds(q.time);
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

        llvm::SmallPtrSet<llvm::Function*, 16> stack_probes;
        for (folded_stack_query const& q : stack_queries)
        {
            if (q.probe == nullptr || stack_probes.insert(q.probe).second)
            {
                emit_stack_remark(q);
            }
            fam.invalidate(
                *q.call->getFunction(), llvm::PreservedAnalyses::none());
            replace_call(q.call, q.suspension.never_suspends() ? 1 : 0);
            if (q.probe != nullptr)
            {
                probes.insert(q.probe);
            }
        }

        // a probe is never called, so it is removed with its last query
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
