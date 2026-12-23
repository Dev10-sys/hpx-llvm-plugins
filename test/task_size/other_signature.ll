; Copyright (c) 2026 Dev10-sys
;
; SPDX-License-Identifier: BSL-1.0
; Distributed under the Boost Software License, Version 1.0. (See accompanying
; file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

; Functions with the names of the queries but other signatures are no
; queries: their calls stay as they are.

; RUN: %opt -passes=hpx-task-size -S %s | FileCheck %s

target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

declare void @hpx_task_time_ps_v1(ptr)
declare i32 @hpx_task_never_suspends_v1(i64)

define void @probe() {
  ret void
}

; CHECK-LABEL: define void @queries(
; CHECK: call void @hpx_task_time_ps_v1(ptr @probe)
; CHECK: call i32 @hpx_task_never_suspends_v1(i64 1)
define void @queries() {
  call void @hpx_task_time_ps_v1(ptr @probe)
  %r = call i32 @hpx_task_never_suspends_v1(i64 1)
  ret void
}
