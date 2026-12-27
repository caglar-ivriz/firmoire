# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# Measures Zephyr's own way to load modules (LLEXT) with our mbedTLS module: tests/llext/run.sh
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(llext_compare C)
target_include_directories(app PRIVATE ../../include)
target_sources(app PRIVATE src/main.c)
generate_inc_file_for_target(app ${EXTENSION} ${ZEPHYR_BINARY_DIR}/include/generated/extension.inc)
