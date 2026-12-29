#!/usr/bin/env bash
# The Apple input backend is Objective-C++ despite its filename.
set -euo pipefail
cppcheck --std=c++20 --quiet -j3 --error-exitcode=1 --template=gcc --library=qt \
  '-DQ_DISABLE_COPY_MOVE(x)=' '-DKOL_VERSION="0.0.0"' -I native \
  -i native/platform/mac_input.cpp -i native/tests native
