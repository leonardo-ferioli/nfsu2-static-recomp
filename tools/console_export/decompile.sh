#!/usr/bin/env bash
# Write the C of every function of an analysed program, for tools/console_view.py (see DecompileAll.java). The project is opened read-only.
#
#   tools/console_export/decompile.sh <project folder> <project name> <program> <output .jsonl.gz> [returns]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
ghidra=${GHIDRA:-C:/str/ghidra_12.1.4_PUBLIC}
headless="$ghidra/support/analyzeHeadless"
[ -f "$headless.bat" ] && headless="$headless.bat"
exec "$headless" "$1" "$2" -process "$3" -noanalysis -readOnly -scriptPath "$here" -postScript DecompileAll.java "${@:4}"
