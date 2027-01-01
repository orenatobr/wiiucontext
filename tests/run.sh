#!/bin/sh
# Host test for the plugin logic, with the address and undefined-behavior sanitizers on.
set -eu
cd "$(dirname "$0")/.."
mkdir -p tests/bin
c++ -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/host_test.cpp -o tests/bin/host_test
tests/bin/host_test
