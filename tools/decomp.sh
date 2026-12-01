#!/bin/sh
# Usage: tools/decomp.sh 0x53e690 str:GetPlayerSpeedMPH ...
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
GHIDRA_HEADLESS_MAXMEM=8G /opt/ghidra/support/analyzeHeadless "$ROOT/ghidra" NFS11 -process NFS11.exe -noanalysis -readOnly \
  -scriptPath "$ROOT/tools/ghidra_scripts" -postScript Decomp.java "$@" 2>&1 \
  | sed -n '/^\/\/ /,$p' | grep -vE '^(INFO|WARN) |^ *\(?(HeadlessAnalyzer|GhidraScript)'
