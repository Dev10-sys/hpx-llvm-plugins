; Copyright (c) 2026 Dev10-sys
;
; SPDX-License-Identifier: BSL-1.0
; Distributed under the Boost Software License, Version 1.0. (See accompanying
; file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

; The analyses follow calls 64 deep. A chain of calls within that gets an
; estimate and is proven never to suspend:
; RUN: %{python} %inputs/call_chain.py 60 > %t.60.ll
; RUN: %opt -passes=hpx-task-size -S %t.60.ll | FileCheck --check-prefix=SHALLOW %s
; SHALLOW-DAG: store i64 {{[1-9][0-9]*}}, ptr %chain_time
; SHALLOW-DAG: store i32 1, ptr %chain_no_stack

; A deeper one gets neither, and a chain of 20000 calls doesn't exhaust the
; stack of opt:
; RUN: %{python} %inputs/call_chain.py 20000 > %t.deep.ll
; RUN: %opt -passes=hpx-task-size -S %t.deep.ll \
; RUN:   -pass-remarks-missed=hpx-task-size 2> %t.remarks \
; RUN:   | FileCheck --check-prefix=DEEP %s
; DEEP-DAG: store i64 0, ptr %chain_time
; DEEP-DAG: store i32 0, ptr %chain_no_stack
; RUN: FileCheck --check-prefix=REMARK %s < %t.remarks
; REMARK-DAG: no run time estimate for a call of chain_probe: it calls f0, {{.*}} calls functions nested more than 64 deep
; REMARK-DAG: a call of chain_probe may suspend: it calls f0, {{.*}} calls functions nested more than 64 deep

; f60 calls 9 functions, but is reached 61 deep from the first probe. Called
; directly, it gets an estimate and the proof, whichever probe is asked about
; first: what was cut short by the depth isn't kept for a shallower call. (A
; result computed in full holds at any depth, so the first probe gets one
; too if the second is asked about first.)
; RUN: %{python} %inputs/call_chain.py 70 60 > %t.70.ll
; RUN: %opt -passes=hpx-task-size -S %t.70.ll | FileCheck --check-prefix=SHARED %s
; RUN: %{python} %inputs/call_chain.py 70 60 second-first > %t.70.second.ll
; RUN: %opt -passes=hpx-task-size -S %t.70.second.ll | FileCheck --check-prefix=SHARED %s
; SHARED-DAG: store i64 {{[1-9][0-9]*}}, ptr %second_time
; SHARED-DAG: store i32 1, ptr %second_no_stack
