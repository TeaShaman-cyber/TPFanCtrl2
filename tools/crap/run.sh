#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
out="$(realpath -m "${1:?new output directory required}")"
test -z "$(git status --porcelain --untracked-files=all)"
test -z "$(git ls-files --others --ignored --exclude-standard)"
export PYTHONDONTWRITEBYTECODE=1
export PYTEST_ADDOPTS="-p no:cacheprovider"
mkdir -p "$out/gcov"
test -z "$(ls -A "$out/gcov")"
test ! -e "$out/report.json"
export COVROOT="$PWD" COVDEST="$out/gcov"
export PATH="$PWD/tools/crap/bin:$PATH"
python -m pytest tools/crap/test_report.py -q
python -m pytest tests -q
for f in tests/check_*.py; do python "$f"; done
python tools/crap/report.py --root "$PWD" --raw "$COVDEST" --output "$out/report.json" | tee "$out/summary.txt"
test -z "$(git status --porcelain --untracked-files=no)"
