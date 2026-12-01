//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "task_time_estimator.hpp"

#include <llvm/ADT/DenseMap.h>
#include <llvm/Analysis/BlockFrequencyInfo.h>
#include <llvm/Analysis/BranchProbabilityInfo.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/ScalarEvolutionExpressions.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/Demangle/Demangle.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace hpx::llvm_plugins {

    namespace {

        // An atomic read-modify-write, a sequentially consistent store or a
        // fence takes at least this many cycles without contention, the
        // targets give them about the cost of a plain memory access.
        constexpr double min_atomic_cycles = 20.0;

        task_time_estimate known(double const cycles)
        {
            return {cycles, std::string(), nullptr};
        }

        task_time_estimate unknown(
            std::string reason, llvm::Instruction const* culprit)
        {
            return {0.0, std::move(reason), culprit};
        }

        std::string readable_name(llvm::Function const& f)
        {
            return llvm::demangle(f.getName());
        }

        // the function of the C library that f is, if the target has it
        std::optional<llvm::LibFunc> library_function(
            llvm::TargetLibraryInfo const& tli, llvm::Function const& f)
        {
#if LLVM_VERSION_MAJOR >= 24
            llvm::LibFunc const lib_func = tli.getLibFunc(f);
            if (lib_func == llvm::NotLibFunc || !tli.has(lib_func))
#else
            llvm::LibFunc lib_func;
            if (!tli.getLibFunc(f, lib_func) || !tli.has(lib_func))
#endif
            {
                return std::nullopt;
            }
            return lib_func;
        }

        bool is_atomic_with_fence(llvm::Instruction const& inst)
        {
            if (llvm::isa<llvm::AtomicRMWInst, llvm::AtomicCmpXchgInst,
                    llvm::FenceInst>(inst))
            {
                return true;
            }
            auto const* store = llvm::dyn_cast<llvm::StoreInst>(&inst);
            return store != nullptr &&
                store->getOrdering() ==
                llvm::AtomicOrdering::SequentiallyConsistent;
        }

        task_time_estimate instruction_cycles(
            llvm::TargetTransformInfo const& tti, llvm::Instruction const& inst)
        {
            llvm::InstructionCost const cost = tti.getInstructionCost(
                &inst, llvm::TargetTransformInfo::TCK_RecipThroughput);
            if (!cost.isValid())
            {
                return unknown(std::string("contains an instruction the "
                                           "target has no cost for (") +
                        inst.getOpcodeName() + ")",
                    &inst);
            }

            double cycles = static_cast<double>(cost.getValue());
            if (is_atomic_with_fence(inst))
            {
                cycles = (std::max) (cycles, min_atomic_cycles);
            }
            return known(cycles);
        }

        // The number of times BlockFrequencyInfo expects the header of l to
        // run each time the loop is entered, 0 if the loop is never entered.
        double estimated_iterations(llvm::BlockFrequencyInfo const& bfi,
            llvm::BranchProbabilityInfo const& bpi, llvm::Loop const& l)
        {
            llvm::BasicBlock const* header = l.getHeader();
            double entering = 0.0;
            for (llvm::BasicBlock const* pred : llvm::predecessors(header))
            {
                if (l.contains(pred))
                {
                    continue;
                }
                llvm::BranchProbability const p =
                    bpi.getEdgeProbability(pred, header);
                entering +=
                    static_cast<double>(bfi.getBlockFreq(pred).getFrequency()) *
                    static_cast<double>(p.getNumerator()) /
                    static_cast<double>(p.getDenominator());
            }
            if (entering <= 0.0)
            {
                return 0.0;
            }
            return static_cast<double>(
                       bfi.getBlockFreq(header).getFrequency()) /
                entering;
        }

        // The smallest value s can have, from the ranges ScalarEvolution
        // knows for its values.
        double range_lower_bound(
            llvm::ScalarEvolution& scev, llvm::SCEV const* s)
        {
            return static_cast<double>(
                scev.getSignedRangeMin(s).getSExtValue());
        }

        // The largest value s can have if the code bounds it with constants:
        // a constant, sums and constant multiples of bounded terms, and an
        // unsigned minimum with a bounded operand (a loop that ends at n or
        // at 16, whichever comes first). The ranges of the values themselves
        // are used for lower bounds only: an upper bound that follows from
        // the type of a value (2^31 for an int) says nothing about the loop.
        std::optional<double> constant_upper_bound(
            llvm::ScalarEvolution& scev, llvm::SCEV const* s)
        {
            if (auto const* c = llvm::dyn_cast<llvm::SCEVConstant>(s))
            {
                if (c->getAPInt().getBitWidth() > 64)
                {
                    return std::nullopt;
                }
                return static_cast<double>(c->getAPInt().getSExtValue());
            }

            if (auto const* zext = llvm::dyn_cast<llvm::SCEVZeroExtendExpr>(s))
            {
                return constant_upper_bound(scev, zext->getOperand());
            }

            if (auto const* add = llvm::dyn_cast<llvm::SCEVAddExpr>(s))
            {
                double sum = 0.0;
                for (llvm::SCEVUse const op : add->operands())
                {
                    auto const b = constant_upper_bound(scev, op.getPointer());
                    if (!b)
                    {
                        return std::nullopt;
                    }
                    sum += *b;
                }
                return sum;
            }

            if (auto const* mul = llvm::dyn_cast<llvm::SCEVMulExpr>(s);
                mul != nullptr && mul->getNumOperands() == 2)
            {
                auto const* factor =
                    llvm::dyn_cast<llvm::SCEVConstant>(mul->getOperand(0));
                if (factor == nullptr || factor->getAPInt().getBitWidth() > 64)
                {
                    return std::nullopt;
                }
                double const k =
                    static_cast<double>(factor->getAPInt().getSExtValue());
                llvm::SCEV const* term = mul->getOperand(1);
                if (k < 0.0)
                {
                    return k * range_lower_bound(scev, term);
                }
                auto const b = constant_upper_bound(scev, term);
                if (!b)
                {
                    return std::nullopt;
                }
                return k * *b;
            }

            llvm::ArrayRef<llvm::SCEVUse> operands;
            if (auto const* m = llvm::dyn_cast<llvm::SCEVUMinExpr>(s))
            {
                operands = m->operands();
            }
            else if (auto const* sm =
                         llvm::dyn_cast<llvm::SCEVSequentialUMinExpr>(s))
            {
                operands = sm->operands();
            }

            // the minimum is at most each of its operands; a negative
            // constant is a large unsigned number and bounds nothing
            std::optional<double> bound;
            for (llvm::SCEVUse const op : operands)
            {
                if (auto const b = constant_upper_bound(scev, op.getPointer());
                    b && *b >= 0.0)
                {
                    bound = bound ? (std::min) (*bound, *b) : *b;
                }
            }
            return bound;
        }

        // The number of times the header of l runs each time the loop is
        // entered, or a bound for it that the code gives. The bounds that
        // follow only from the range of the induction variable's type
        // (2^31 for an int) say nothing about the loop and are not used.
        std::optional<std::uint64_t> trip_count_bound(
            llvm::ScalarEvolution& scev, llvm::Loop const& l)
        {
            if (unsigned const exact = scev.getSmallConstantTripCount(&l);
                exact != 0)
            {
                return exact;
            }

            llvm::SCEV const* const max_taken =
                scev.getSymbolicMaxBackedgeTakenCount(&l);
            if (llvm::isa<llvm::SCEVCouldNotCompute>(max_taken))
            {
                return std::nullopt;
            }
            // below 2^53, where doubles still count exactly
            std::optional<double> const bound =
                constant_upper_bound(scev, max_taken);
            if (!bound || *bound < 0.0 || *bound >= 9007199254740992.0)
            {
                return std::nullopt;
            }
            return static_cast<std::uint64_t>(*bound) + 1;
        }
    }    // namespace

    std::optional<double> math_function_cycles(llvm::StringRef const name)
    {
        struct entry
        {
            llvm::StringLiteral name;
            double cycles;
        };

        // In cycles (-hpx-task-size-cycle-ps). sqrt, exp, log, sin and pow are
        // measured (bench/estimate_accuracy.cpp, glibc 2.43, Ryzen 5 7235HS);
        // the others are scaled from the measured function closest to them.
        // clang-format off
        static constexpr std::array<entry, 51> table = {{
            {"fabs", 2}, {"copysign", 2}, {"fmin", 2}, {"fmax", 2},
            {"fdim", 2}, {"floor", 2}, {"ceil", 2}, {"trunc", 2},
            {"round", 2}, {"rint", 2}, {"nearbyint", 2}, {"lround", 2},
            {"llround", 2}, {"lrint", 2}, {"llrint", 2}, {"ldexp", 5},
            {"frexp", 5}, {"fma", 2},
            {"sqrt", 12},
            {"exp", 30}, {"exp2", 30}, {"exp10", 30}, {"log", 30},
            {"log2", 30}, {"log10", 30}, {"logb", 30},
            {"expm1", 40}, {"log1p", 40}, {"cbrt", 40}, {"hypot", 40},
            {"fmod", 40}, {"remainder", 40}, {"remquo", 40},
            {"sin", 50}, {"cos", 50}, {"tan", 60}, {"asin", 50},
            {"acos", 50}, {"atan", 50}, {"erf", 50}, {"erfc", 50},
            {"atan2", 70}, {"sinh", 70}, {"cosh", 70}, {"tanh", 70},
            {"asinh", 70}, {"acosh", 70}, {"atanh", 70}, {"pow", 70},
            {"tgamma", 120}, {"lgamma", 120},
        }};
        // clang-format on

        auto const find = [](llvm::StringRef const n) -> std::optional<double> {
            for (entry const& e : table)
            {
                if (e.name == n)
                {
                    return e.cycles;
                }
            }
            return std::nullopt;
        };

        if (auto const cycles = find(name))
        {
            return cycles;
        }

        // the float and long double variants: sinf, sinl
        if (name.ends_with("f") || name.ends_with("l"))
        {
            return find(name.drop_back());
        }
        return std::nullopt;
    }

    task_time_estimate task_time_estimator::estimate(llvm::Function& f)
    {
        if (auto const it = cache_.find(&f); it != cache_.end())
        {
            return it->second;
        }

        in_progress_.insert(&f);
        task_time_estimate result = compute(f);
        in_progress_.erase(&f);

        cache_.emplace(&f, result);
        return result;
    }

    task_time_estimate task_time_estimator::call_cycles(
        llvm::CallBase const& call, llvm::TargetTransformInfo const& tti,
        llvm::TargetLibraryInfo const& tli)
    {
        if (call.isInlineAsm())
        {
            return unknown("contains inline assembly", &call);
        }

        // a call that doesn't return (a throw, std::terminate) ends the task,
        // it adds nothing to the run time of a call that returns
        if (call.doesNotReturn())
        {
            return known(0.0);
        }

        llvm::Function* const callee = call.getCalledFunction();
        if (callee == nullptr)
        {
            return unknown("calls a function through a pointer", &call);
        }

        if (llvm::isa<llvm::IntrinsicInst>(call))
        {
            if (auto const* mem = llvm::dyn_cast<llvm::AnyMemIntrinsic>(&call);
                mem != nullptr &&
                !llvm::isa<llvm::ConstantInt>(mem->getLength()))
            {
                return unknown("copies or sets a number of bytes that is known "
                               "only at run time",
                    &call);
            }
            return instruction_cycles(tti, call);
        }

        // a nested query costs a call; the plugin replaces it as well
        if (callee->getName() == task_time_query_name)
        {
            return instruction_cycles(tti, call);
        }

        if (callee->isDeclaration() || callee->isInterposable())
        {
            if (auto const lib_func = library_function(tli, *callee))
            {
                if (auto const cycles =
                        math_function_cycles(tli.getName(*lib_func)))
                {
                    return known(*cycles);
                }
            }
            return unknown("calls " + readable_name(*callee) +
                    (callee->isDeclaration() ?
                            ", whose code is not visible here" :
                            ", whose code may be replaced when linking"),
                &call);
        }

        if (in_progress_.contains(callee))
        {
            return unknown(
                "is recursive, through " + readable_name(*callee), &call);
        }

        task_time_estimate const callee_time = estimate(*callee);
        if (!callee_time.known())
        {
            return unknown("calls " + readable_name(*callee) + ", which " +
                    callee_time.unknown_reason,
                callee_time.culprit != nullptr ? callee_time.culprit : &call);
        }

        task_time_estimate const overhead = instruction_cycles(tti, call);
        if (!overhead.known())
        {
            return overhead;
        }
        return known(callee_time.cycles + overhead.cycles);
    }

    task_time_estimate task_time_estimator::compute(llvm::Function& f)
    {
        if (f.isDeclaration())
        {
            return unknown("has no definition", nullptr);
        }

        auto const& tti = fam_.getResult<llvm::TargetIRAnalysis>(f);
        auto const& tli = fam_.getResult<llvm::TargetLibraryAnalysis>(f);
        auto& loops = fam_.getResult<llvm::LoopAnalysis>(f);
        auto& scev = fam_.getResult<llvm::ScalarEvolutionAnalysis>(f);
        auto const& bfi = fam_.getResult<llvm::BlockFrequencyAnalysis>(f);
        auto const& bpi = fam_.getResult<llvm::BranchProbabilityAnalysis>(f);

        double const entry =
            static_cast<double>(bfi.getEntryFreq().getFrequency());
        if (entry <= 0.0)
        {
            return known(0.0);
        }

        // The blocks from which the function can return. The others end in a
        // throw, a call that doesn't return or unreachable code (a failed
        // bounds check, an assertion): they don't count for a call that
        // returns, whatever they call.
        llvm::SmallPtrSet<llvm::BasicBlock const*, 32> returning;
        llvm::SmallVector<llvm::BasicBlock const*, 32> pending;
        for (llvm::BasicBlock const& block : f)
        {
            if (llvm::isa<llvm::ReturnInst>(block.getTerminator()))
            {
                returning.insert(&block);
                pending.push_back(&block);
            }
        }
        while (!pending.empty())
        {
            llvm::BasicBlock const* block = pending.pop_back_val();
            for (llvm::BasicBlock const* pred : llvm::predecessors(block))
            {
                if (returning.insert(pred).second)
                {
                    pending.push_back(pred);
                }
            }
        }

        // BlockFrequencyInfo guesses how often a loop iterates from the
        // probabilities of its branches. Each loop that is entered gets the
        // factor that turns that guess into its trip count, or the bound of
        // its trip count if the count itself isn't constant (an upper bound,
        // as too few cores for a loop cost far more than too many).
        llvm::DenseMap<llvm::Loop const*, double> loop_scale;
        for (llvm::Loop* l : loops.getLoopsInPreorder())
        {
            if (!returning.contains(l->getHeader()))
            {
                continue;
            }
            double const guessed = estimated_iterations(bfi, bpi, *l);
            if (guessed <= 0.0)
            {
                continue;
            }

            std::optional<std::uint64_t> const trip_count =
                trip_count_bound(scev, *l);
            if (!trip_count)
            {
                return unknown("loops without a known trip count",
                    l->getHeader()->getTerminator());
            }
            loop_scale[l] = static_cast<double>(*trip_count) / guessed;
        }

        double cycles = 0.0;
        for (llvm::BasicBlock const& block : f)
        {
            if (!returning.contains(&block))
            {
                continue;
            }
            double frequency =
                static_cast<double>(bfi.getBlockFreq(&block).getFrequency()) /
                entry;
            if (frequency <= 0.0)
            {
                continue;
            }
            for (llvm::Loop const* l = loops.getLoopFor(&block); l != nullptr;
                l = l->getParentLoop())
            {
                if (auto const it = loop_scale.find(l); it != loop_scale.end())
                {
                    frequency *= it->second;
                }
            }

            for (llvm::Instruction const& inst : block)
            {
                auto const* call = llvm::dyn_cast<llvm::CallBase>(&inst);
                task_time_estimate const time = call != nullptr ?
                    call_cycles(*call, tti, tli) :
                    instruction_cycles(tti, inst);
                if (!time.known())
                {
                    return time;
                }
                cycles += time.cycles * frequency;
            }
        }
        return known(cycles);
    }
}    // namespace hpx::llvm_plugins
