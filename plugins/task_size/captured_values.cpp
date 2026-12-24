//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "captured_values.hpp"

#include <llvm/ADT/STLExtras.h>
#include <llvm/Analysis/AliasAnalysis.h>
#include <llvm/Analysis/MemoryLocation.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/Argument.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/Support/Casting.h>

#include <limits>

namespace hpx::llvm_plugins {

    namespace {

        constexpr unsigned max_arguments =
            std::numeric_limits<captured_values::argument_set>::digits;

        constexpr captured_values::argument_set bit_of(unsigned const argument)
        {
            return captured_values::argument_set(1) << argument;
        }

        bool writes_beyond_stack(llvm::Instruction const& inst)
        {
            if (!inst.mayWriteToMemory())
            {
                return false;
            }
            if (auto const* intrinsic =
                    llvm::dyn_cast<llvm::IntrinsicInst>(&inst))
            {
                return !intrinsic->isAssumeLikeIntrinsic();
            }
            auto const* store = llvm::dyn_cast<llvm::StoreInst>(&inst);
            return store == nullptr ||
                !llvm::isa<llvm::AllocaInst>(
                    llvm::getUnderlyingObject(store->getPointerOperand()));
        }
    }    // namespace

    captured_values::captured_values(
        llvm::Function& f, argument_set const objects, llvm::AAResults& aa)
      : objects_(objects)
      , aa_(aa)
    {
        if (objects_ == 0)
        {
            return;
        }
        for (llvm::Instruction const& inst : llvm::instructions(f))
        {
            if (writes_beyond_stack(inst))
            {
                writes_.push_back(&inst);
            }
        }
    }

    bool captured_values::contains(llvm::Value const* v)
    {
        auto const* load = llvm::dyn_cast<llvm::LoadInst>(v);
        if (objects_ == 0 || load == nullptr || !load->isSimple())
        {
            return false;
        }
        if (auto const it = known_.find(v); it != known_.end())
        {
            return it->second;
        }

        bool const captured = points_to_object(load->getPointerOperand()) &&
            llvm::none_of(writes_, [&](llvm::Instruction const* write) {
                return llvm::isModSet(
                    aa_.getModRefInfo(write, llvm::MemoryLocation::get(load)));
            });
        known_.try_emplace(v, captured);
        return captured;
    }

    captured_values::argument_set captured_values::objects_of(
        llvm::CallBase const& call)
    {
        // the callee can't see what the code around the call changes
        if (objects_ == 0 ||
            llvm::any_of(writes_,
                [&](llvm::Instruction const* write) { return write != &call; }))
        {
            return 0;
        }

        argument_set objects = 0;
        for (llvm::Use const& argument : call.args())
        {
            unsigned const number = call.getArgOperandNo(&argument);
            if (number < max_arguments && points_to_object(argument.get()))
            {
                objects |= bit_of(number);
            }
        }
        return objects;
    }

    bool captured_values::points_to_object(llvm::Value const* pointer)
    {
        if (!pointer->getType()->isPointerTy())
        {
            return false;
        }
        pointer = pointer->stripInBoundsConstantOffsets();
        if (auto const* argument = llvm::dyn_cast<llvm::Argument>(pointer))
        {
            return argument->getArgNo() < max_arguments &&
                (objects_ & bit_of(argument->getArgNo())) != 0;
        }
        return contains(pointer);
    }

    captured_values::argument_set function_object_of_probe(
        llvm::Function const& probe)
    {
        // a result that is returned in memory comes before the arguments
        unsigned const first = probe.hasStructRetAttr() ? 1 : 0;
        return first < probe.arg_size() &&
                probe.getArg(first)->getType()->isPointerTy() ?
            bit_of(first) :
            0;
    }
}    // namespace hpx::llvm_plugins
