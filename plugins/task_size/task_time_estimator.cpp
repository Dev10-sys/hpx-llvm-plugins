//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "task_time_estimator.hpp"
#include "captured_values.hpp"
#include "library_functions.hpp"
#include "mark_expected_loops.hpp"

#include <llvm/ADT/APInt.h>
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Analysis/AliasAnalysis.h>
#include <llvm/Analysis/BlockFrequencyInfo.h>
#include <llvm/Analysis/BranchProbabilityInfo.h>
#include <llvm/Analysis/CFG.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/ScalarEvolutionExpressions.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/ConstantRange.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/ProfDataUtils.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace hpx::llvm_plugins {

    namespace {

        // An atomic read-modify-write, a sequentially consistent store or a
        // fence takes at least this many cycles without contention, the
        // targets give them about the cost of a plain memory access.
        constexpr double min_atomic_cycles = 20.0;

        // The targets give a copy or a fill of memory the cost of a call,
        // whatever its length. It takes at least the time to move its bytes:
        // bench/estimate_accuracy.cpp measures 8 to 23 bytes a cycle within
        // the L1 cache and 5 to 9 within the L2 cache, and the estimates err
        // on the high side.
        constexpr double copied_bytes_per_cycle = 8.0;

        // A table of at most this many bytes is assumed to stay in the level
        // 1 data cache, which has 32 KiB or more on current cores.
        constexpr std::uint64_t cached_table_bytes = 32 * 1024;

        task_time_estimate known(double const cycles)
        {
            return {cycles, std::string(), llvm::DebugLoc()};
        }

        task_time_estimate unknown(std::string reason, llvm::DebugLoc location)
        {
            return {0.0, std::move(reason), std::move(location)};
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

        // Whether v is computed from a value that is loaded from memory or
        // returned by a call, other than the captured ones if they are given.
        bool depends_on_data(
            llvm::Value const* v, captured_values* captures = nullptr)
        {
            llvm::SmallPtrSet<llvm::Value const*, 16> seen;
            llvm::SmallVector<llvm::Value const*, 16> pending = {v};
            while (!pending.empty())
            {
                llvm::Value const* const value = pending.pop_back_val();
                if (!seen.insert(value).second ||
                    (captures != nullptr && captures->contains(value)))
                {
                    continue;
                }
                if (llvm::isa<llvm::LoadInst, llvm::AtomicRMWInst,
                        llvm::AtomicCmpXchgInst>(value) ||
                    (llvm::isa<llvm::CallBase>(value) &&
                        !llvm::isa<llvm::IntrinsicInst>(value)))
                {
                    return true;
                }
                if (auto const* inst = llvm::dyn_cast<llvm::Instruction>(value))
                {
                    llvm::append_range(pending, inst->operand_values());
                }
            }
            return false;
        }

        llvm::Value const* accessed_address(llvm::Instruction const& inst)
        {
            if (auto const* rmw = llvm::dyn_cast<llvm::AtomicRMWInst>(&inst))
            {
                return rmw->getPointerOperand();
            }
            if (auto const* cmpxchg =
                    llvm::dyn_cast<llvm::AtomicCmpXchgInst>(&inst))
            {
                return cmpxchg->getPointerOperand();
            }
            return llvm::getLoadStorePointerOperand(&inst);
        }

        std::optional<std::uint64_t> object_size(
            llvm::Value const* object, llvm::DataLayout const& dl)
        {
            if (auto const* global =
                    llvm::dyn_cast<llvm::GlobalVariable>(object))
            {
                // an array declared without its length (extern int t[];)
                // has the type of an empty one
                llvm::Type* const type = global->getValueType();
                if (!type->isSized())
                {
                    return std::nullopt;
                }
                std::uint64_t const size =
                    dl.getTypeAllocSize(type).getFixedValue();
                if (size == 0)
                {
                    return std::nullopt;
                }
                return size;
            }
            if (auto const* alloca = llvm::dyn_cast<llvm::AllocaInst>(object))
            {
                if (auto const size = alloca->getAllocationSize(dl);
                    size && !size->isScalable())
                {
                    return size->getFixedValue();
                }
            }
            return std::nullopt;
        }

        bool depends_on_data(
            llvm::SCEV const* s, captured_values* captures = nullptr)
        {
            return llvm::SCEVExprContains(s, [&](llvm::SCEV const* part) {
                auto const* u = llvm::dyn_cast<llvm::SCEVUnknown>(part);
                return u != nullptr && depends_on_data(u->getValue(), captures);
            });
        }

        // Whether the offsets of an access in the loop l advance by a constant
        // from a start that depends on captured values, but on no other data:
        // m[i * n + j] in a loop over j, a row of a matrix.
        bool runs_along_row(llvm::SCEV const* offset, llvm::Loop const* l,
            llvm::ScalarEvolution& scev, captured_values& captures)
        {
            auto const* rec = llvm::dyn_cast<llvm::SCEVAddRecExpr>(offset);
            return rec != nullptr && rec->getLoop() == l &&
                llvm::isa<llvm::SCEVConstant>(rec->getStepRecurrence(scev)) &&
                !depends_on_data(offset, &captures);
        }

        // Whether inst reads or writes memory at an address computed from
        // data it loads (a gather or a scatter, v[index[i]]), other than in a
        // table or a range of offsets small enough to stay in the cache, or
        // along a row of a matrix. Such an access costs a few cycles or a few
        // hundred, depending on where the data is, which the costs of the
        // target don't model.
        bool accesses_memory_by_data(llvm::Instruction const& inst,
            llvm::ScalarEvolution& scev, llvm::LoopInfo const& loops,
            captured_values& captures, llvm::DataLayout const& dl)
        {
            llvm::Value const* const pointer = accessed_address(inst);
            if (pointer == nullptr)
            {
                return false;
            }
            llvm::SCEV const* const offset = scev.removePointerBase(
                scev.getSCEV(const_cast<llvm::Value*>(pointer)));
            if (!depends_on_data(offset) ||
                runs_along_row(
                    offset, loops.getLoopFor(inst.getParent()), scev, captures))
            {
                return false;
            }
            // the offsets span few bytes, as in table[x & 63], whatever the
            // size of the table
            if (!scev.getSignedRange(offset).isSizeLargerThan(
                    cached_table_bytes))
            {
                return false;
            }
            std::optional<std::uint64_t> const size =
                object_size(llvm::getUnderlyingObject(pointer), dl);
            return !size || *size > cached_table_bytes;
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
                    inst.getDebugLoc());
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

        std::optional<double> to_double(llvm::APInt const& value)
        {
            if (auto const v = value.trySExtValue())
            {
                return static_cast<double>(*v);
            }
            return std::nullopt;
        }

        // The smallest value s can have, from the ranges ScalarEvolution
        // knows for its values.
        std::optional<double> range_lower_bound(
            llvm::ScalarEvolution& scev, llvm::SCEV const* s)
        {
            return to_double(scev.getSignedRangeMin(s));
        }

        // Whether s, a value the loop l doesn't change, is at least 0 when l
        // is entered: always, or because a condition before the loop says so
        // (n > 0 before a loop that runs n times).
        bool non_negative_on_entry(llvm::ScalarEvolution& scev,
            llvm::Loop const& l, llvm::SCEV const* s)
        {
            return scev.isKnownNonNegative(s) ||
                scev.isKnownNonNegative(scev.applyLoopGuards(s, &l)) ||
                scev.isLoopEntryGuardedByCond(&l, llvm::ICmpInst::ICMP_SGE, s,
                    scev.getZero(s->getType()));
        }

        // The largest value s can have when the loop l is entered, if the
        // code bounds it with constants: a constant, sums and constant
        // multiples of bounded terms, a minimum with a bounded operand (a loop
        // that ends at n or at 16, whichever comes first), and a signed
        // maximum of bounded operands. The ranges of the values themselves
        // are used for lower bounds only: an upper bound that follows from
        // the type of a value (2^31 for an int) says nothing about the loop.
        std::optional<double> constant_upper_bound(llvm::ScalarEvolution& scev,
            llvm::Loop const& l, llvm::SCEV const* s)
        {
            if (auto const* c = llvm::dyn_cast<llvm::SCEVConstant>(s))
            {
                return to_double(c->getAPInt());
            }

            // a negative operand becomes a large unsigned number
            if (auto const* zext = llvm::dyn_cast<llvm::SCEVZeroExtendExpr>(s))
            {
                if (!non_negative_on_entry(scev, l, zext->getOperand()))
                {
                    return std::nullopt;
                }
                return constant_upper_bound(scev, l, zext->getOperand());
            }

            if (auto const* add = llvm::dyn_cast<llvm::SCEVAddExpr>(s))
            {
                double sum = 0.0;
                for (llvm::SCEVUse const op : add->operands())
                {
                    auto const b =
                        constant_upper_bound(scev, l, op.getPointer());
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
                std::optional<double> const k = factor != nullptr ?
                    to_double(factor->getAPInt()) :
                    std::nullopt;
                if (!k)
                {
                    return std::nullopt;
                }
                llvm::SCEV const* term = mul->getOperand(1);
                auto const b = *k < 0.0 ? range_lower_bound(scev, term) :
                                          constant_upper_bound(scev, l, term);
                if (!b)
                {
                    return std::nullopt;
                }
                return *k * *b;
            }

            if (auto const* m = llvm::dyn_cast<llvm::SCEVSMaxExpr>(s))
            {
                std::optional<double> bound;
                for (llvm::SCEVUse const op : m->operands())
                {
                    auto const b =
                        constant_upper_bound(scev, l, op.getPointer());
                    if (!b)
                    {
                        return std::nullopt;
                    }
                    bound = bound ? (std::max) (*bound, *b) : *b;
                }
                return bound;
            }

            bool const is_signed = llvm::isa<llvm::SCEVSMinExpr>(s);
            llvm::ArrayRef<llvm::SCEVUse> operands;
            if (llvm::isa<llvm::SCEVSMinExpr, llvm::SCEVUMinExpr>(s))
            {
                operands = llvm::cast<llvm::SCEVMinMaxExpr>(s)->operands();
            }
            else if (auto const* sm =
                         llvm::dyn_cast<llvm::SCEVSequentialUMinExpr>(s))
            {
                operands = sm->operands();
            }

            // the minimum is at most each of its operands; an operand that
            // may be negative is a large unsigned number and bounds no
            // unsigned minimum
            std::optional<double> bound;
            for (llvm::SCEVUse const op : operands)
            {
                if (!is_signed &&
                    !non_negative_on_entry(scev, l, op.getPointer()))
                {
                    continue;
                }
                if (auto const b =
                        constant_upper_bound(scev, l, op.getPointer()))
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
            // the count is unsigned: one that may be negative as a signed
            // number may be huge
            if (llvm::isa<llvm::SCEVCouldNotCompute>(max_taken) ||
                !non_negative_on_entry(scev, l, max_taken))
            {
                return std::nullopt;
            }
            // below 2^53, where doubles still count exactly
            std::optional<double> const bound =
                constant_upper_bound(scev, l, max_taken);
            if (!bound || *bound < 0.0 || *bound >= 9007199254740992.0)
            {
                return std::nullopt;
            }
            return static_cast<std::uint64_t>(*bound) + 1;
        }

        // Whether the profile of a module with counts has them for l, so that
        // BlockFrequencyInfo gives the average of its iterations and not a
        // guess: every branch that may leave the loop has weights, other than
        // to code that can't return.
        bool has_counted_iterations(llvm::Loop const& l,
            llvm::SmallPtrSetImpl<llvm::BasicBlock const*> const& returning)
        {
            if (is_expected_loop(l))
            {
                return false;
            }

            llvm::SmallVector<llvm::BasicBlock*, 4> exiting;
            l.getExitingBlocks(exiting);
            return llvm::all_of(exiting, [&](llvm::BasicBlock const* block) {
                llvm::Instruction const& branch = *block->getTerminator();
                return (llvm::hasValidBranchWeightMD(branch) &&
                           !llvm::hasBranchWeightOrigin(branch)) ||
                    llvm::none_of(llvm::successors(block),
                        [&](llvm::BasicBlock const* next) {
                            return !l.contains(next) &&
                                returning.contains(next);
                        });
            });
        }

        // The run time of the math function of the C library that call, an
        // intrinsic, stands for (llvm.sin for sin), for each element of a
        // vector.
        std::optional<double> math_intrinsic_cycles(
            llvm::IntrinsicInst const& call)
        {
            llvm::StringRef name =
                llvm::Intrinsic::getBaseName(call.getIntrinsicID());
            if (!name.consume_front("llvm."))
            {
                return std::nullopt;
            }
            std::optional<double> const cycles = math_function_cycles(name);
            if (!cycles)
            {
                return std::nullopt;
            }
            if (auto const* vector =
                    llvm::dyn_cast<llvm::FixedVectorType>(call.getType()))
            {
                return *cycles * vector->getNumElements();
            }
            if (call.getType()->isVectorTy())
            {
                return std::nullopt;
            }
            return cycles;
        }
    }    // namespace

    task_time_estimate task_time_estimator::estimate(llvm::Function& probe)
    {
        return estimate(probe, function_object_of_probe(probe));
    }

    task_time_estimate task_time_estimator::estimate(
        llvm::Function& f, captured_values::argument_set const objects)
    {
        std::pair const key(&f, objects);
        std::size_t const depth_left = max_call_depth - in_progress_.size();
        if (auto const it = cache_.find(key); it != cache_.end() &&
            (!it->second.time.too_deep || depth_left <= it->second.depth_left))
        {
            return it->second.time;
        }

        in_progress_.insert(&f);
        task_time_estimate result = compute(f, objects);
        in_progress_.erase(&f);

        cache_.insert_or_assign(key, cached_estimate{result, depth_left});
        return result;
    }

    task_time_estimate task_time_estimator::call_cycles(
        llvm::CallBase const& call, llvm::TargetTransformInfo const& tti,
        llvm::TargetLibraryInfo const& tli, captured_values& captures)
    {
        if (call.isInlineAsm())
        {
            return unknown("contains inline assembly", call.getDebugLoc());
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
            return unknown(
                "calls a function through a pointer", call.getDebugLoc());
        }

        if (auto const* mem = llvm::dyn_cast<llvm::AnyMemIntrinsic>(&call))
        {
            auto const* length =
                llvm::dyn_cast<llvm::ConstantInt>(mem->getLength());
            if (length == nullptr)
            {
                return unknown("copies or sets a number of bytes that is known "
                               "only at run time",
                    call.getDebugLoc());
            }
            task_time_estimate time = instruction_cycles(tti, call);
            if (time.known())
            {
                time.cycles = (std::max) (time.cycles,
                    static_cast<double>(length->getZExtValue()) /
                        copied_bytes_per_cycle);
            }
            return time;
        }

        if (auto const* intrinsic = llvm::dyn_cast<llvm::IntrinsicInst>(&call))
        {
            task_time_estimate time = instruction_cycles(tti, call);
            if (auto const cycles = math_intrinsic_cycles(*intrinsic);
                cycles && time.known())
            {
                time.cycles = (std::max) (time.cycles, *cycles);
            }
            return time;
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
                call.getDebugLoc());
        }

        if (in_progress_.contains(callee))
        {
            return unknown("is recursive, through " + readable_name(*callee),
                call.getDebugLoc());
        }
        if (in_progress_.size() >= max_call_depth)
        {
            std::string reason = "calls functions nested more than " +
                std::to_string(max_call_depth) + " deep";
            task_time_estimate time =
                unknown(std::move(reason), call.getDebugLoc());
            time.too_deep = true;
            return time;
        }

        task_time_estimate const callee_time =
            estimate(*callee, captures.objects_of(call));
        if (!callee_time.known())
        {
            task_time_estimate time =
                unknown("calls " + readable_name(*callee) + ", which " +
                        callee_time.unknown_reason,
                    callee_time.location ? callee_time.location :
                                           call.getDebugLoc());
            time.too_deep = callee_time.too_deep;
            return time;
        }

        task_time_estimate const overhead = instruction_cycles(tti, call);
        if (!overhead.known())
        {
            return overhead;
        }
        return known(callee_time.cycles + overhead.cycles);
    }

    task_time_estimate task_time_estimator::compute(
        llvm::Function& f, captured_values::argument_set const objects)
    {
        if (f.isDeclaration())
        {
            return unknown("has no definition", llvm::DebugLoc());
        }

        auto const& tti = fam_.getResult<llvm::TargetIRAnalysis>(f);
        auto const& tli = fam_.getResult<llvm::TargetLibraryAnalysis>(f);
        auto& loops = fam_.getResult<llvm::LoopAnalysis>(f);
        auto& scev = fam_.getResult<llvm::ScalarEvolutionAnalysis>(f);
        auto const& bfi = fam_.getResult<llvm::BlockFrequencyAnalysis>(f);
        auto const& bpi = fam_.getResult<llvm::BranchProbabilityAnalysis>(f);
        llvm::DataLayout const& dl = f.getParent()->getDataLayout();
        captured_values captures(
            f, objects, fam_.getResult<llvm::AAManager>(f));

        double const entry =
            static_cast<double>(bfi.getEntryFreq().getFrequency());
        if (entry <= 0.0)
        {
            return known(0.0);
        }

        // A cycle with more than one entry is no loop to LoopInfo: there is
        // no trip count for it, only the guess of BlockFrequencyInfo.
        llvm::ReversePostOrderTraversal<llvm::Function const*> const order(&f);
        if (llvm::containsIrreducibleCFG<llvm::BasicBlock const*>(order, loops))
        {
            return unknown(
                "has a loop with more than one entry", llvm::DebugLoc());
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

        // A function that can't return, such as an endless loop, runs only
        // blocks that don't count: it would get the smallest estimate.
        if (!returning.contains(&f.getEntryBlock()))
        {
            return unknown("never returns", llvm::DebugLoc());
        }

        // BlockFrequencyInfo guesses how often a loop iterates from the
        // probabilities of its branches. Each loop that is entered gets the
        // factor that turns that guess into its trip count, or the bound of
        // its trip count if the count itself isn't constant (an upper bound,
        // as too few cores for a loop cost far more than too many). With the
        // counts of a profile there is nothing to correct.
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

            if (has_profile_ && scev.getSmallConstantTripCount(l) == 0 &&
                has_counted_iterations(*l, returning))
            {
                continue;
            }

            std::optional<std::uint64_t> const trip_count =
                trip_count_bound(scev, *l);
            if (!trip_count)
            {
                return unknown(
                    "loops without a known trip count", l->getStartLoc());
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
                if (accesses_memory_by_data(inst, scev, loops, captures, dl))
                {
                    return unknown("accesses memory at addresses computed from "
                                   "data it loads, whose cost depends on the "
                                   "cache",
                        inst.getDebugLoc());
                }

                auto const* call = llvm::dyn_cast<llvm::CallBase>(&inst);
                task_time_estimate const time = call != nullptr ?
                    call_cycles(*call, tti, tli, captures) :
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
