//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// A function object both translation units of two_units.cpp query, so that
// both instantiate the same probe.
struct shared_body
{
    void operator()(double& x) const
    {
        x = x * 0.5 + 2.0;
    }
};
