#!/bin/sh
# Host-side unit tests for pure logic (no SDK, no FreeRTOS). Needs a host gcc.
set -e
cd "$(dirname "$0")"
mkdir -p ../../build
CFLAGS="-std=c11 -Wall -Wextra -Werror -I../../src"
gcc $CFLAGS -o ../../build/host_test_cli_line test_cli_line.c ../../src/cli_line.c
../../build/host_test_cli_line
gcc $CFLAGS -o ../../build/host_test_gate_ctl test_gate_ctl.c ../../src/gate_ctl.c ../../src/cli_line.c
../../build/host_test_gate_ctl
gcc $CFLAGS -o ../../build/host_test_debounce test_debounce.c ../../src/debounce.c
../../build/host_test_debounce
gcc $CFLAGS -o ../../build/host_test_report test_report.c ../../src/report.c -lm
../../build/host_test_report
gcc $CFLAGS -o ../../build/host_test_start_rules test_start_rules.c ../../src/start_rules.c
../../build/host_test_start_rules
gcc $CFLAGS -o ../../build/host_test_deploy test_deploy.c ../../src/deploy.c ../../src/report.c -lm
../../build/host_test_deploy
