# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""Builds library_driver.cpp against this checkout's include/ and src/, runs it, and gives its JSON output. The build
and run happen once per test run, in a temporary folder that is removed when the run ends."""

import atexit
import functools
import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

VALIDATION = Path(__file__).resolve().parents[1]
LIBRARY = VALIDATION.parent  # the folder with include/ and src/


@functools.lru_cache(maxsize=1)
def outputs() -> dict:
    folder = Path(tempfile.mkdtemp(prefix="micro_dsp_validation_"))
    atexit.register(shutil.rmtree, folder, ignore_errors=True)
    program = folder / "library_driver"
    sources = [LIBRARY / "src" / name for name in ("micro_dsp.cpp", "micro_dsp_response.cpp", "micro_dsp_formats.cpp")]
    subprocess.run(
        [os.environ.get("CXX", "g++"), "-std=c++20", "-O2", f"-I{LIBRARY / 'include'}", f"-I{LIBRARY / 'src'}",
         str(VALIDATION / "library_driver.cpp"), *map(str, sources), "-o", str(program)],
        check=True,
    )
    result = subprocess.run([str(program)], check=True, capture_output=True, text=True)
    return json.loads(result.stdout)
