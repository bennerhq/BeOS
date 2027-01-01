#!/usr/bin/env bash
set -euo pipefail

test_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
binary="${test_dir}/test_geometry"

g++ -std=c++20 -Wall -Wextra -Werror "${test_dir}/test_geometry.cpp" -o "${binary}"
"${binary}"
rm -f "${binary}"

echo "geometry tests passed"
