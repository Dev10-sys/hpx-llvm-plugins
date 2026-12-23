//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "task_time_query.hpp"

#include "shared_body.hpp"

std::int64_t second_unit_estimate()
{
    shared_body body;
    return task_time_of<double&>(body);
}
