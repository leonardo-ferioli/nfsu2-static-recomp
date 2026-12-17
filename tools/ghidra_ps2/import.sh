#!/usr/bin/env bash
# Import and analyse the PlayStation 2 executable in Ghidra, headless, into a project outside the repository; then query it with Ps2Query.
#
#   tools/ghidra_ps2/import.sh <SLES_527.25> <project folder>          # once: about ten minutes
#   tools/ghidra_ps2/import.sh <SLES_527.25> <project folder> query <out.txt> f:0x248d30 r:0x51e8c0-0x51e8c0 d:0x518600:8
#
# The ELF comes from the user's disc (python tools/console_iso.py extract "<iso>" <scratch> --only SLES_527.25) and, like the project,
# stays out of the repository. GHIDRA defaults to C:/str/ghidra_12.1.4_PUBLIC.
set -euo pipefail
elf=$1
project=$2
shift 2
here=$(cd "$(dirname "$0")" && pwd)
ghidra=${GHIDRA:-C:/str/ghidra_12.1.4_PUBLIC}
headless="$ghidra/support/analyzeHeadless"
[ -f "$headless.bat" ] && headless="$headless.bat"
mkdir -p "$project"

if [ "${1:-}" = "query" ]; then
    shift
    exec "$headless" "$project" nfsu2_ps2 -process "$(basename "$elf")" -noanalysis -readOnly -scriptPath "$here" -postScript Ps2Query.java "$@"
fi

# No R5900 language in Ghidra: MIPS64 little-endian with 32-bit addresses decodes the EE's ld/sd; n32 passes arguments in a0-a3 and t0-t3
# as the EE compiler does.
exec "$headless" "$project" nfsu2_ps2 -import "$elf" -overwrite \
    -processor "MIPS:LE:64:64-32addr" -cspec n32 \
    -scriptPath "$here" -preScript Ps2Prepare.java
