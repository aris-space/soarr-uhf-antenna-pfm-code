#!/bin/sh
# Host-side unit tests for pure logic (no SDK, no FreeRTOS). Needs a host gcc.
set -e
cd "$(dirname "$0")"
OUT="../../build/host_test_cli_line"; mkdir -p ../../build
gcc -std=c11 -Wall -Wextra -Werror -I../../src -o "$OUT" test_cli_line.c ../../src/cli_line.c
"$OUT"
