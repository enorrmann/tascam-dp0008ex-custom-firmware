#!/usr/bin/env bash
# Decompila a C un volcado RAW de la flash (imagen en claro, sin header TASCAM).
# Uso: ./decompile_dump.sh flash_dump.bin [base=0xFF600000]
# Salida: decompiled/<nombre>.c
set -euo pipefail
DUMP=$(realpath "$1"); BASE=${2:-0xFFE00000}
HERE=$(cd "$(dirname "$0")" && pwd)
GHIDRA=/home/emilio/ghidras/ghidra_11.3.2_PUBLIC/support/analyzeHeadless
mkdir -p "$HERE/decompiled" "$HERE/ghidra_project_dump"
"$GHIDRA" "$HERE/ghidra_project_dump" tascam_dump \
  -import "$DUMP" -overwrite \
  -processor "68000:BE:32:Coldfire" -loader BinaryLoader -loader-baseAddr "$BASE" \
  -scriptPath "$HERE/ghidra_scripts" \
  -preScript TascamSetup.java \
  -preScript SeedEntryPoints.java \
  -postScript ExportDecompiledC.java "$HERE/decompiled/$(basename "$DUMP").c"
