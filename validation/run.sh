#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
#
# Runs the Python validation: the library's designs against formulas written separately in high precision, and the
# formulas against SciPy (README.md). The first run makes a Python environment with the packages of requirements.txt, in
# .venv here or in the folder named by MICRO_DSP_VENV (needed where links cannot be made, such as /mnt/d in WSL). Needs
# python3 (3.11 or later) with venv, and g++ with C++20 support.
# usage: validation/run.sh [pytest arguments]
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
VENV="${MICRO_DSP_VENV:-$HERE/.venv}"
cd "$HERE"
if [ ! -x "$VENV/bin/python" ]; then
  python3 -m venv "$VENV"
  "$VENV/bin/python" -m pip install --quiet -r requirements.txt
fi
exec "$VENV/bin/python" -m pytest -q "$@"
