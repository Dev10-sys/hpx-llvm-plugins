//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A function and an array the tests don't see the definitions of: they are
// in another translation unit.

void opaque_update(double& x)
{
    x += 1.0;
}

int table_of_unknown_length[1 << 20];
