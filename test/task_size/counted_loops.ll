;  Copyright (c) 2026 Dev10-sys
;
;  SPDX-License-Identifier: BSL-1.0
;  Distributed under the Boost Software License, Version 1.0. (See accompanying
;  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

; Loops whose iterations were counted in a run of the program: the weights of
; their branches in a module with the summary of a profile.

; RUN: %opt -passes=hpx-task-size -S %s | FileCheck %s
; RUN: %opt -passes='default<O2>' -S %s | FileCheck --check-prefix=O2 %s

target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

define weak i64 @hpx_task_time_ps_v1(ptr %probe) {
  ret i64 0
}

; 100 iterations, known at compile time, take 100 ns.
; CHECK-LABEL: define i64 @constant(
; CHECK-NEXT: ret i64 99{{[0-9][0-9][0-9]$}}
define i64 @constant() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_constant)
  ret i64 %t
}

; The average number of iterations of the profile.
; CHECK-LABEL: define i64 @counted(
; CHECK-NEXT: ret i64 99{{[0-9][0-9][0-9]$}}
; O2-LABEL: define {{.*}}i64 @counted(
; O2-NEXT: ret i64 {{[1-9][0-9]*$}}
define i64 @counted() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_counted)
  ret i64 %t
}

; A constant number of iterations is used whatever was counted.
; CHECK-LABEL: define i64 @constant_and_counted(
; CHECK-NEXT: ret i64 99{{[0-9][0-9][0-9]$}}
define i64 @constant_and_counted() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_constant_and_counted)
  ret i64 %t
}

; A loop that didn't run, or whose profile is out of date, has no weights.
; CHECK-LABEL: define i64 @no_counts(
; CHECK-NEXT: ret i64 0
define i64 @no_counts() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_no_counts)
  ret i64 %t
}

; The weights of __builtin_expect are no counts, before and after the loop is
; rotated.
; CHECK-LABEL: define i64 @expected(
; CHECK-NEXT: ret i64 0
; O2-LABEL: define {{.*}}i64 @expected(
; O2-NEXT: ret i64 0
define i64 @expected() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_expected)
  ret i64 %t
}

; Every way out of the loop needs its count.
; CHECK-LABEL: define i64 @one_exit_counted(
; CHECK-NEXT: ret i64 0
define i64 @one_exit_counted() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_one_exit_counted)
  ret i64 %t
}

; Other than the way to code that can't return.
; CHECK-LABEL: define i64 @bounds_check(
; CHECK-NEXT: ret i64 {{[1-9][0-9]*$}}
define i64 @bounds_check() {
  %t = call i64 @hpx_task_time_ps_v1(ptr @probe_bounds_check)
  ret i64 %t
}

define linkonce_odr void @probe_constant(ptr %x, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %i.next, %loop ]
  store atomic i64 %i, ptr %x monotonic, align 8
  %i.next = add nuw nsw i64 %i, 1
  %more = icmp ult i64 %i.next, 100
  br i1 %more, label %loop, label %exit
exit:
  ret void
}

define linkonce_odr void @probe_counted(ptr %x, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %i.next, %loop ]
  store atomic i64 %i, ptr %x monotonic, align 8
  %i.next = add nuw nsw i64 %i, 1
  %more = icmp ult i64 %i.next, %n
  br i1 %more, label %loop, label %exit, !prof !20
exit:
  ret void
}

define linkonce_odr void @probe_constant_and_counted(ptr %x, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %i.next, %loop ]
  store atomic i64 %i, ptr %x monotonic, align 8
  %i.next = add nuw nsw i64 %i, 1
  %more = icmp ult i64 %i.next, 100
  br i1 %more, label %loop, label %exit, !prof !21
exit:
  ret void
}

define linkonce_odr void @probe_no_counts(ptr %x, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %i.next, %loop ]
  store atomic i64 %i, ptr %x monotonic, align 8
  %i.next = add nuw nsw i64 %i, 1
  %more = icmp ult i64 %i.next, %n
  br i1 %more, label %loop, label %exit
exit:
  ret void
}

define linkonce_odr void @probe_expected(ptr %x, i64 %n) {
entry:
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %i.next, %body ]
  %more = icmp ult i64 %i, %n
  br i1 %more, label %body, label %exit, !prof !22
body:
  store atomic i64 %i, ptr %x monotonic, align 8
  %i.next = add nuw nsw i64 %i, 1
  br label %header
exit:
  ret void
}

define linkonce_odr void @probe_one_exit_counted(ptr %x, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %i.next, %latch ]
  %v = load atomic i64, ptr %x monotonic, align 8
  %found = icmp eq i64 %v, %i
  br i1 %found, label %exit, label %latch
latch:
  %i.next = add nuw nsw i64 %i, 1
  %more = icmp ult i64 %i.next, %n
  br i1 %more, label %loop, label %exit, !prof !20
exit:
  ret void
}

define linkonce_odr void @probe_bounds_check(ptr %x, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %i.next, %latch ]
  %v = load atomic i64, ptr %x monotonic, align 8
  %out_of_range = icmp eq i64 %v, %i
  br i1 %out_of_range, label %fail, label %latch
latch:
  %i.next = add nuw nsw i64 %i, 1
  %more = icmp ult i64 %i.next, %n
  br i1 %more, label %loop, label %exit, !prof !20
fail:
  call void @failed() noreturn
  unreachable
exit:
  ret void
}

declare void @failed()

!llvm.module.flags = !{!0}
!0 = !{i32 1, !"ProfileSummary", !1}
!1 = !{!2, !3, !4, !5, !6, !7, !8, !9}
!2 = !{!"ProfileFormat", !"InstrProf"}
!3 = !{!"TotalCount", i64 10000}
!4 = !{!"MaxCount", i64 1000}
!5 = !{!"MaxInternalCount", i64 1000}
!6 = !{!"MaxFunctionCount", i64 100}
!7 = !{!"NumCounts", i64 20}
!8 = !{!"NumFunctions", i64 10}
!9 = !{!"DetailedSummary", !10}
!10 = !{!11, !12}
!11 = !{i32 990000, i64 10, i32 20}
!12 = !{i32 999999, i64 1, i32 20}
!20 = !{!"branch_weights", i32 99, i32 1}
!21 = !{!"branch_weights", i32 9, i32 1}
!22 = !{!"branch_weights", !"expected", i32 2000, i32 1}
