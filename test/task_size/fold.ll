; Copyright (c) 2026 Dev10-sys
;
; SPDX-License-Identifier: BSL-1.0
; Distributed under the Boost Software License, Version 1.0. (See accompanying
; file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

; The pass on its own: which queries it folds to what, which probes it removes.

; RUN: %opt -passes=hpx-task-size -S %s | FileCheck %s
; Running it again changes nothing:
; RUN: %opt -passes=hpx-task-size,hpx-task-size -S %s | FileCheck %s
; The length of a cycle scales the estimates. Since LLVM 24 opt passes the
; options of a plugin with -plugin-arg only, clang with -mllvm as well as
; with -fpass-plugin-arg:
; RUN: %opt -passes=hpx-task-size -S %s \
; RUN:   %if opt-plugin-arg %{ -plugin-arg=hpx_task_size,-hpx-task-size-cycle-ps=1000 %} \
; RUN:   %else %{ -hpx-task-size-cycle-ps=1000 %} \
; RUN:   | FileCheck --check-prefix=SLOW %s
; RUN: %clangxx --target=x86_64-unknown-linux-gnu -x ir -O0 -S -emit-llvm \
; RUN:   -mllvm -hpx-task-size-cycle-ps=1000 %s -o - \
; RUN:   | FileCheck --check-prefix=SLOW %s
; RUN: %if clang-plugin-arg %{ %clangxx --target=x86_64-unknown-linux-gnu -x ir -O0 \
; RUN:   -S -emit-llvm -fpass-plugin-arg=hpx_task_size,-hpx-task-size-cycle-ps=1000 \
; RUN:   %s -o - | FileCheck --check-prefix=SLOW %s %}
; RUN: %if opt-plugin-arg %{ %not %opt -passes=hpx-task-size -S %s -o /dev/null \
; RUN:   -plugin-arg=hpx_task_size,-hpx-task-size-no-such-option 2>&1 \
; RUN:   | FileCheck --check-prefix=BAD-ARG %s %}
; BAD-ARG: hpx_task_size: Unknown command line argument '-hpx-task-size-no-such-option'

target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

define weak i64 @hpx_task_time_ps_v1(ptr %probe) {
  ret i64 0
}

define weak i32 @hpx_task_never_suspends_v1(ptr %probe) {
  ret i32 0
}

; CHECK-NOT: define {{.*}}@probe_extern(

define linkonce_odr i32 @probe_add(i32 %a, i32 %b) {
  %s = add i32 %a, %b
  ret i32 %s
}

define linkonce_odr void @probe_extern() {
  call void @external()
  ret void
}

declare void @external()

; CHECK: define internal i32 @probe_called(
define internal i32 @probe_called(i32 %a) {
  %m = mul i32 %a, 3
  ret i32 %m
}

declare i32 @__gxx_personality_v0(...)

; CHECK-LABEL: define i64 @known(
; CHECK-NEXT: ret i64 333
; SLOW-LABEL: define i64 @known(
; SLOW-NEXT: ret i64 1000
define i64 @known() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_add)
  ret i64 %t
}

; CHECK-LABEL: define i64 @unknown(
; CHECK-NEXT: ret i64 0
define i64 @unknown() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_extern)
  ret i64 %t
}

; A probe both queries ask about, removed once both are answered: one that
; calls nothing never suspends, one that calls a function that isn't defined
; may.
; CHECK-LABEL: define i32 @never_suspends(
; CHECK-NEXT: ret i32 1
define i32 @never_suspends() {
  %r = call i32 @hpx_task_never_suspends_v1(ptr @probe_add)
  ret i32 %r
}

; CHECK-LABEL: define i32 @may_suspend(
; CHECK-NEXT: ret i32 0
define i32 @may_suspend() {
  %r = call i32 @hpx_task_never_suspends_v1(ptr @probe_extern)
  ret i32 %r
}

; A probe that is not known at compile time has no estimate.
; CHECK-LABEL: define i64 @selected(
; CHECK-NOT: call {{.*}}@hpx_task_time_ps_v1
; CHECK: ret i64 0
define i64 @selected(i1 %c) {
  %p = select i1 %c, ptr @probe_add, ptr @probe_called
  %t = call i64 @hpx_task_time_ps_v1(ptr %p)
  ret i64 %t
}

; A query that may throw becomes a call that doesn't.
; CHECK-LABEL: define i64 @invoked(
; CHECK-NOT: invoke
; CHECK: ret i64 333
define i64 @invoked() personality ptr @__gxx_personality_v0 {
  %t = invoke i64 @hpx_task_time_ps_v1(ptr @probe_add)
          to label %ok unwind label %lp
ok:
  ret i64 %t
lp:
  %l = landingpad { ptr, i32 } cleanup
  resume { ptr, i32 } %l
}

; A probe that is also called is kept.
; CHECK-LABEL: define i32 @calls_probe(
; CHECK: call i32 @probe_called(i32 1)
define i32 @calls_probe() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_called)
  %r = call i32 @probe_called(i32 1)
  ret i32 %r
}

; The address of the query alone is no query.
; CHECK-LABEL: define ptr @address(
; CHECK-NEXT: ret ptr @hpx_task_time_ps_v1
define ptr @address() {
  ret ptr @hpx_task_time_ps_v1
}

; A bound wider than 64 bits is read as well: this loop runs at most 16 times.
; CHECK-LABEL: define i64 @wide_bound(
; CHECK-NEXT: ret i64 {{[1-9][0-9]*$}}
define i64 @wide_bound() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_wide_bound)
  ret i64 %t
}

define linkonce_odr void @probe_wide_bound(i128 %n) {
entry:
  %m = call i128 @llvm.smin.i128(i128 %n, i128 16)
  %enter = icmp sgt i128 %m, 0
  br i1 %enter, label %loop, label %exit
loop:
  %i = phi i128 [ 0, %entry ], [ %i.next, %loop ]
  %i.next = add nsw i128 %i, 1
  %more = icmp slt i128 %i.next, %m
  br i1 %more, label %loop, label %exit
exit:
  ret void
}

declare i128 @llvm.smin.i128(i128, i128)

; A loop with two entries is no loop to LoopInfo: it has no trip count.
; CHECK-LABEL: define i64 @irreducible(
; CHECK-NEXT: ret i64 0
define i64 @irreducible() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_irreducible)
  ret i64 %t
}

define linkonce_odr void @probe_irreducible(i1 %c) {
entry:
  br i1 %c, label %left, label %right
left:
  %l = phi i32 [ 0, %entry ], [ %r.next, %right ]
  %l.next = add i32 %l, 1
  br label %right
right:
  %r = phi i32 [ 0, %entry ], [ %l.next, %left ]
  %r.next = add i32 %r, 1
  %done = icmp eq i32 %r.next, 100
  br i1 %done, label %exit, label %left
exit:
  ret void
}
