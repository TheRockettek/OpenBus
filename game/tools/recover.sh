#!/usr/bin/env bash
# Regenerate the local project without touching the Ghidra GUI project.
set -euo pipefail

if (( $# < 2 || $# > 3 )); then
    echo "Usage: GHIDRA_HOME=/path/to/ghidra $0 /path/to/Omsi.exe output-dir [mcp-functions.json]" >&2
    exit 2
fi
: "${GHIDRA_HOME:?Set GHIDRA_HOME to the Ghidra installation directory}"
headless="$GHIDRA_HOME/support/analyzeHeadless"
if [[ ! -x "$headless" ]]; then echo "Missing executable $headless" >&2; exit 1; fi
tools="$(cd "$(dirname "$0")" && pwd)"
exe="$(realpath "$1")"
name="$(basename "$exe")"
mkdir -p "$2"
out="$(realpath "$2")"
meta="$out/metadata"
project="$out/ghidra"
cache="$out/.work"
if [[ -f "$project/OMSI-Linux.gpr" && ! -f "$cache/import.ok" ]]; then
    echo 'An unrelated or unfinished project already exists. Choose a new output directory.' >&2
    exit 1
fi
mkdir -p "$project" "$cache"
exec 9>"$cache/recover.lock"
flock -n 9 || { echo 'This output is already being generated.' >&2; exit 1; }
if [[ -n "${JAVA_HOME:-}" ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
export XDG_CACHE_HOME="$cache/cache" XDG_CONFIG_HOME="$cache/settings"
export GHIDRA_HEADLESS_MAXMEM="${GHIDRA_HEADLESS_MAXMEM:-3G}"
mkdir -p "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME"
inputs=("$exe" "$tools/delphi.py" "$tools/forms.py" "$tools/win32-abi.tsv" "$tools/ghidra/"*.java)
mcp=()
if (( $# == 3 )); then
    inputs+=("$3")
    mcp=(--mcp "$3")
elif [[ -e "$meta/mcp-functions.json" ]]; then
    inputs+=("$meta/mcp-functions.json")
    mcp=(--mcp "$meta/mcp-functions.json")
fi
digest="$(sha256sum -- "${inputs[@]}" | cut -c1-64 | sha256sum | cut -c1-64)"
if [[ -f "$cache/import.ok" ]] &&
   [[ ! -f "$project/OMSI-Linux.gpr" || ! -f "$cache/inputs.sha256" || "$(cat "$cache/inputs.sha256")" != "$digest" ]]; then
    echo 'The input, scripts or cached project changed. Use a fresh output directory.' >&2
    exit 1
fi
echo "$digest" > "$cache/inputs.sha256"
python3 "$tools/delphi.py" "$exe" "$meta" "${mcp[@]}"
if (( $# == 3 )) && [[ ! "$3" -ef "$meta/mcp-functions.json" ]]; then
    cp "$3" "$meta/mcp-functions.json"
fi

run_pass() {
    local stage="$1" marker="$2"
    shift 2
    if [[ -e "$cache/$stage.ok" ]]; then return; fi
    echo "Running Ghidra $stage pass. Log at $cache/$stage.log"
    if ! "$headless" "$project" OMSI-Linux -max-cpu 4 -scriptPath "$tools/ghidra" "$@" \
            >"$cache/$stage.log" 2>&1 ||
       grep -Eq 'ERROR (SCRIPT|REPORT[: ]|Failed to run script)|script failed|Script execution failed|\.java:[0-9]+: error:|Analysis timed out' "$cache/$stage.log" ||
       ! grep -Fq "$marker" "$cache/$stage.log"; then
        tail -40 "$cache/$stage.log" >&2
        return 1
    fi
    grep 'OMSI:' "$cache/$stage.log" | grep -v ' pending' || true
    touch "$cache/$stage.ok"
}

run_pass import 'expanded functions' -import "$exe" -processor x86:LE:32:default -cspec borlanddelphi \
    -preScript OmsiSeeds.java "$meta" -preScript OmsiFlow.java "$meta" link -analysisTimeoutPerFile 900
run_pass types ' helper signatures' -process "$name" -noanalysis -postScript OmsiSeeds.java "$meta" \
    -postScript OmsiFlow.java "$meta" -postScript OmsiTypes.java "$meta" -postScript OmsiRuntime.java "$meta"
run_pass handlers ' 0 unresolved handler references' -process "$name" -noanalysis -postScript OmsiHandlers.java "$meta"
run_pass assembly ' assembly listings' -process "$name" -readOnly -noanalysis -postScript OmsiListing.java "$cache/asm"
run_pass export ' disassembly fallbacks' -process "$name" -readOnly -noanalysis -postScript OmsiExport.java "$cache/functions"
python3 "$tools/catalog.py" "$out"
python3 "$tools/form_audit.py" "$exe" "$out"
