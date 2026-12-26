#!/bin/bash
# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Builds masks.cpp with the include directories of an HPX that is only
# configured and runs it: masks.sh <build directory> <flags>...
set -e
src=$(cd "$(dirname "$0")" && pwd)
cd "$1"
shift
command=$(ninja -t commands vector_pack_traits_datapar_test |
    grep -E -- '-c [^ ]*/vector_pack_traits_datapar\.cpp' | tail -1)
flags=$(grep -oE -- '(-isystem |-I)[^ ]+|-DHPX_[^ ]+|-D_GNU[^ ]+' <<< "$command" |
    tr '\n' ' ')
eval "$CXX -std=c++20 -w $* $flags -c $src/masks.cpp -o masks.o"
# the library isn't built, the program only refers to its version
version=$(nm -u masks.o | grep -oE 'hpx_check_version[^ ]*' | sort -u)
$CXX "$@" masks.o -o masks -Wl,--defsym,"$version"=0
echo "$CXX $*:"
./masks
