#!/usr/bin/env bash
# Export an already analysed console program in the format of the generator (see ConsoleExport.java). The project and the output stay outside
# the repository (docs/CONSOLE_RECOMP.md).
#
#   tools/console_export/export.sh <project folder> <project name> <program> <sections.json> <output folder> [seed=<file>] [switches=0]
set -euo pipefail
project=$1; name=$2; program=$3; sections=$4; out=$5
shift 5
here=$(cd "$(dirname "$0")" && pwd)
ghidra=${GHIDRA:-C:/str/ghidra_12.1.4_PUBLIC}
headless="$ghidra/support/analyzeHeadless"
[ -f "$headless.bat" ] && headless="$headless.bat"
exec "$headless" "$project" "$name" -process "$program" -noanalysis -readOnly -scriptPath "$here" -postScript ConsoleExport.java "$out" "$sections" "$@"
