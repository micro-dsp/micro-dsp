#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
#
# ESPHome's clang-format and clang-tidy (.clang-format, .clang-tidy) on the library's src/ and include/; clang-tidy
# reports the headers too, as ESPHome's script does. Run by test/run.sh (step 7) and by the pre-push hook
# (.githooks/pre-push). A tool that is not installed is skipped, or with --require fails. CLANG_FORMAT and CLANG_TIDY
# name other binaries; ~/mdsp-lint (a Python environment with the clang-format 13 wheel and clang-tidy) is used when
# present.
# usage: test/lint.sh [--require]
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
[ -f "$HOME/mdsp-lint/bin/activate" ] && . "$HOME/mdsp-lint/bin/activate"
FORMAT="${CLANG_FORMAT:-clang-format}"
TIDY="${CLANG_TIDY:-clang-tidy}"
status=0
REQUIRE=0
[ "${1:-}" = "--require" ] && REQUIRE=1
missing() {
  if [ $REQUIRE = 1 ]; then
    echo "$1: not installed, failed (--require)"
    status=1
  else
    echo "$1: not installed, skipped"
  fi
}
if command -v "$FORMAT" > /dev/null; then
  for f in "$ROOT"/src/* "$ROOT"/include/*; do
    "$FORMAT" --style=file "$f" | cmp -s - "$f" || { echo "not formatted: ${f#"$ROOT"/}"; status=1; }
  done
  echo "clang-format: checked ($("$FORMAT" --version | grep -o 'version [0-9.]*'))"
else
  missing clang-format
fi
if command -v "$TIDY" > /dev/null; then
  for f in "$ROOT"/src/*.cpp; do
    "$TIDY" --quiet "--header-filter=^$ROOT/(src|include)/" "$f" -- -std=gnu++20 -I"$ROOT/include" -I"$ROOT/src" \
      2> /dev/null || status=1
  done
  echo "clang-tidy: checked ($("$TIDY" --version | grep -o 'version [0-9.]*'))"
else
  missing clang-tidy
fi
exit $status
