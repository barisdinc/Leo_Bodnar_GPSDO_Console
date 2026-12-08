#!/bin/sh
# Builds and runs the PC-side tests of lib/gpsdo.
set -e
cd "$(dirname "$0")/.."
mkdir -p .build
g++ -std=c++17 -O2 -Wall -Wextra -Ilib/gpsdo lib/gpsdo/gpsdo.cpp test/host_test.cpp -o .build/host_test
.build/host_test
