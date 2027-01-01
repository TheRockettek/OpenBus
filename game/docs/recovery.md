# Recovering and auditing the Windows reference

[Overview](../README.md) · [Coverage](coverage.md) · [Runtime](runtime.md) · [Validation](validation.md) · [Local browser](../recovered/index.html)

## What to open

The [Windows forms and Linux features guide](forms.md) pairs each recovered form with user actions and source files. Open the private [form explorer](../recovered/forms.html) to search design-time captions, names, field offsets and handler addresses. Select a method to open the corresponding C-like listing. Links in the source browser's **Form events** section return directly to the component.

There are two independent products in this workspace. The **reference export** describes machine code from one supplied 32-bit Windows build. The **Linux source** in [native/](../native/) implements the supported workflows in C++23. No generated source file, class layout or Windows import stub is included in the Linux executable. The desktop and simulation tests work with the entire `recovered/` directory absent.

For source-level investigation open [recovered/index.html](../recovered/index.html) from this checkout. It is an offline browser. The JavaScript data shards live under `recovered/browser/`. Keep the file tree together and permit scripts from local files. No HTTP server, Steam process or Java runtime is needed to browse. If a local browser policy disables scripts, the tab-separated indexes and ordinary text files under `recovered/src/` remain accessible. See also the generated [landmark index](../recovered/README.md).

For interactive analysis open [OMSI-Linux.gpr](../recovered/ghidra/OMSI-Linux.gpr) in Ghidra with the adjacent `OMSI-Linux.rep/` directory present. The small project file is insufficient by itself. Close the project before reusing the headless tools. For experiments, copy the project **and** its backing directory to an independent location while closed. Changes made in a GUI project will not refresh the cached assembly and pseudocode automatically.

Keep generated program material private and outside distributable Linux builds. The recovery directory is approximately 453 MiB on this machine. It includes analysis caches, intermediate machine listings, function JSON, a Ghidra database and the browsable export. The content installation, Ghidra application, local game binary and generated export are separate from this project's native source files.

## Identify the exact input first

| Property | Value for this export |
|---|---|
| Ghidra MCP program | `/Omsi.exe` |
| Embedded release string | `Release 2.3.004` at `00641bcc` |
| SHA-256 | `7de4dee3a03384b53ee5b77e60596886a0374e7edaa1f674648b81b2198f8b18` |
| Address basis | PE32 preferred image, base `00400000`, little endian |
| Language and compiler spec | `x86:LE:32:default`, `borlanddelphi` |
| Ghidra and JDK used locally | Ghidra 12.2 public distribution, OpenJDK 25 |
| Local MCP metadata at inspection | 12 memory blocks, 8,561,664 memory bytes, 9,784 function records, 36,740 symbols |
| Analysis scope | Application code in `.text` and `.itext`, metadata and read-only resource observations |

All eight-digit addresses in the tables are preferred virtual addresses in hexadecimal. For a relative virtual address subtract `0x00400000`. To locate bytes in the file use the PE section's virtual and physical offsets. The section alignment means an RVA alone is often an incorrect file offset. The scripts perform this translation with range checks. The native Linux code has its own addresses, types and calling conventions.

```sh
export OPENBUS_DIR="$HOME/.local/share/Steam/steamapps/common/OMSI 2"
sha256sum -- "$OPENBUS_DIR/Omsi.exe"
file -- "$OPENBUS_DIR/Omsi.exe"
```

The extraction tools gate build-specific observations on this digest. A changed binary needs an independent audit and a new output directory. Do not apply these addresses, method signatures or opcode locations as facts about a different build. The recovery process does not run the Windows program. The Steam startup wrapper in `.bind`, code from imported DLLs and protected asset payloads are outside its scope.

## Ghidra MCP evidence and the second analysis

The read-only MCP queries started with `get_metadata` for the supplied program. The original Ghidra analysis recorded 9,040 internal functions. Four entries in the startup wrapper were excluded. The remaining **9,036 distinct internal addresses** form the [original inventory](../recovered/metadata/mcp-functions.json). The server count also includes external symbols. The second, Delphi-aware analysis discovered further entries and split exception fragments out for independent inspection.

For a new inventory, query `find_functions` with the exact program, `is_external=false`, address sorting and explicit `limit` and `offset`. Page until the response total is covered. Include thunks and retain the original addresses, symbols and flags. Restrict entries to the intended executable sections by consulting the program memory map. Record the program identity beside the result. Avoid renaming or modifying the loaded program to reproduce an inspection.

To retain the initial decompiler results, group the selected addresses in batches of up to 20 and pass a comma-separated list to `get_functions`. Preserve the returned objects, including `address`, `entry_point`, `decompiled_code` and any `decompiled_code_note`. The local result has 452 files named by zero-based first index under `metadata/mcp/batch-00000.json` through `batch-09020.json`. Each file is a JSON object keyed by the normalized eight-digit entry address. The verifier demands exactly one reply per inventory address, even if it contains no decompiler body.

| Status in the original MCP replies | Count | Interpretation |
|---|---:|---|
| Provided | 9,026 | Body present without a truncation note |
| Truncated | 8 | 120,000 characters at each cap, retained for provenance |
| Unavailable | 2 | No body returned for `005efb98` or `007860b0` |
| Total | 9,036 | Every address has a corresponding entry in the final local catalog |

The [MCP audit](../recovered/metadata/mcp-audit.tsv) keeps the original symbol, status, character count and current symbol side by side. The missing replies are the complex object loader and the global map loader. Both have C-like listings and instruction views in the headless export. The second analysis also supplies uncapped results for the eight capped replies. The browser displays the second analysis. It does not splice text from the original MCP batches into those functions.

## Rebuild the export

Use Python 3.10 or later, Bash, `flock`, `sha256sum`, a working JDK and Ghidra with the Delphi compiler spec. The path below is an example. Set it to the Ghidra directory containing `support/analyzeHeadless`. The local Ghidra tree is outside the checkout.

```sh
export GHIDRA_HOME="$HOME/Documents/ghidra_12.2_PUBLIC_20261016/ghidra_12.2_PUBLIC"
export JAVA_HOME=/usr/lib/jvm/java-25-openjdk
export GHIDRA_HEADLESS_JAVA_OPTIONS="-Duser.home=$PWD/build/ghidra-home"
mkdir -p build/ghidra-home
test -x "$GHIDRA_HOME/support/analyzeHeadless"

./tools/recover.sh "$OPENBUS_DIR/Omsi.exe" build/recovery-fresh \
  recovered/metadata/mcp-functions.json
python3 tools/verify_recovery.py "$OPENBUS_DIR/Omsi.exe" build/recovery-fresh \
  --mcp-dir recovered/metadata/mcp
```

The third argument is optional. Without it the script uses the output's own `metadata/mcp-functions.json` when present. Starting with no inventory forfeits that source of candidate entries, so do not assume identical coverage. A fresh run copies the supplied inventory into the new output. The raw batches can be kept separately and supplied to the verifier with `--mcp-dir`. If neither an explicit folder nor `metadata/mcp/` is available, the verifier cannot report the raw reply classifications.

For an unchanged, completed local project, the following reuses the cached passes, reconstructs the human-readable indexes and audits the result. It writes generated output files. Run this against a working copy if you have manually annotated those files.

```sh
./tools/recover.sh "$OPENBUS_DIR/Omsi.exe" recovered
python3 tools/verify_recovery.py "$OPENBUS_DIR/Omsi.exe" recovered
python3 tests/browser_test.py recovered
```

`tests/browser_test.py` requires matching Chromium and ChromeDriver executables and a permitted local loopback socket for WebDriver. It starts a disposable profile, disables background network services, loads the local file and verifies that all page resources use file URLs. Its checks cover the C and x86 toggle, method links, class layout, form events, string and API navigation, COM slots, handler notes, interior instructions and the large global map parser. The test terminates its driver and temporary session.

### Pipeline, outputs and failure boundaries

| Stage | Primary implementation | Input and output |
|---|---|---|
| Read PE and Delphi data | [delphi.py](../tools/delphi.py), [forms.py](../tools/forms.py) | PE headers, RTTI, type records, unit initialization, forms, dispatch tables, literals, imports and evidence-backed candidate entries |
| Import | [OmsiSeeds.java](../tools/ghidra/OmsiSeeds.java), [OmsiFlow.java](../tools/ghidra/OmsiFlow.java) | New project with candidate entries, Delphi switch destinations and normal continuations before auto-analysis |
| Type application | [OmsiTypes.java](../tools/ghidra/OmsiTypes.java), [OmsiRuntime.java](../tools/ghidra/OmsiRuntime.java) | Native analysis types for references, fields, records, published methods, runtime helpers and selected external calls |
| Exception entries | [OmsiHandlers.java](../tools/ghidra/OmsiHandlers.java) | Handler fragments and explicit edges for interrupted-frame exits |
| Assembly export | [OmsiListing.java](../tools/ghidra/OmsiListing.java) | One ordered instruction listing per body, with bytes and preferred addresses |
| Decompilation | [OmsiExport.java](../tools/ghidra/OmsiExport.java) | Per-function JSON, signature, C-like text, references and fallback state |
| Catalog | [catalog.py](../tools/catalog.py), [layouts.py](../tools/layouts.py), [browser.html](../tools/browser.html) | Indexed source files, address ranges, browser data, cross-references, warnings and packed reference layouts |
| Independent checks | [verify_recovery.py](../tools/verify_recovery.py) | Verifies extracted evidence against the PE, joins the catalogs and emits `metadata/verification.json` |

[recover.sh](../tools/recover.sh) takes an exclusive lock on `.work/recover.lock`. It records a digest of the input executable, metadata parser, form decoder, ABI table, Java scripts and optional inventory. It rejects an unrelated project or an import with mismatched inputs. The stage logs and success markers are `.work/{import,types,handlers,assembly,export}.{log,ok}`. A stage is successful only when the headless process and expected script marker agree. A completed stage is skipped on matching input. The last two Ghidra passes open the database read-only. Temporary XDG configuration and caches live below `.work/`. The configured headless memory defaults to 3 GiB, uses a four-CPU limit and gives the initial analysis 900 seconds per file.

Check the corresponding log first on a failed run. An unfinished initial project, different executable, changed Java analysis script, changed inventory or inconsistent cache calls for a **fresh output directory**. Keep the old directory available for comparison. Changing the Ghidra release or JDK also warrants a clean comparison because they are external to the digest. Do not fabricate success markers or combine a function cache from one build with the database of another.

## What the numbers mean

The local [input summary](../recovered/metadata/summary.json), [export coverage](../recovered/metadata/coverage.json) and [verification result](../recovered/metadata/verification.json) answer different questions. Counts in these files may overlap. The following are the measured values for the supplied digest.

| Measure | Count | How to interpret it |
|---|---:|---|
| Ordinary function entries | 14,474 | Includes 1,010 thunks. An entry may be a short forwarder. |
| Exception fragments | 686 | Separate listings covering 32,285 bytes of handlers sharing interrupted frames |
| C-like bodies and corresponding assembly listings | 15,160 each | Ordinary entries plus fragments. Zero fallback-only bodies in this export. |
| Instructions and covered bytes | 892,306 and 2,780,889 | Each listed instruction compared to the file and checked for body overlap |
| Ranges | 19,475 | Contiguous half-open ownership intervals. A function can have multiple ranges. |
| C-like lines and files | 624,953 and 958 | Generated text grouped by owner, including helper and address groups |
| Named entries | 10,005 | Names may be recovered, supplied, inferred or derived from dispatch slots |
| Known direct calls | 101,534 | Indirect user code and unresolved virtual dispatch can add other edges |
| Types, classes, declared fields | 2,977, 1,024, 5,780 | Input observations from the Delphi data |
| Method records and unique addresses | 5,644 and 5,636 | Aliasing is possible. Every distinct method address occurs in the catalog. |
| Units, globals, strings and PE imports | 322, 45, 8,515, 745 | The metadata inventory is wider than the subset referenced by one path |
| VMT, interface and dynamic dispatch slots | 25,206, 379, 972 | Includes inherited entries. Count unique target addresses separately. |
| Runtime signatures, typed imports | 105 each | Two separate sets, one for internal Delphi helpers and one for DLL interfaces |
| DirectX tables, slots and recognized pseudocode references | 20, 439, 339 | The references occur in 82 bodies. Indirect calls require instruction-level review. |
| Form roots, child controls, event bindings, handlers | 44, 1,274, 627, 421 | A component can have several events, and several events can share one target. |
| Packed layouts and asserted fields | 1,424 and 32,557 | Includes inherited members. 388 uncertain or overlapping fields are explicitly excluded. |
| Compared native script opcodes | 48 | Token, numeric ordinal, store, dispatch and stack masks checked against bytes |

Neither an empty missing-seed list nor complete coverage of the MCP inventory proves that all application code has been identified. A complete listing also provides no guarantee of correct decompiler semantics. Data embedded in executable sections, inlined logic, indirect references, misidentified entry points, aliases and runtime-generated behaviour all complicate coverage. Treat these as reproducible observations about the export.

### Delphi exception handling

An exception handler can resume in the stack frame of the interrupted function. Counting every handler as a normal callable function would overstate the application function count. There are 4,115 registration sites and 4,120 recorded entries, including 3,456 finally entries, 292 except entries, 366 typed `on` entries, five else entries and one runtime case. Several entries can lead to the same code. See `registrations.tsv`, `handlers.tsv` and `handler-edges.tsv` for the many-to-one mappings.

The browser terminates the fragment view at a handler exit and records explicit continuation edges. The current export has 2,289 call, 581 fallthrough and 85 jump edges in that table. Follow the owner and continuation before inferring a missing return, duplicated cleanup or an unreachable branch. A standalone prototype on a fragment is a presentation aid. It cannot express the complete incoming register and stack state.

### Names, ABIs and types

A Delphi method name obtained directly from RTTI is stronger evidence than a slot label inferred from a class or a generic `FUN_` symbol. Compare `methods.tsv`, `seeds.tsv` and `dispatch.tsv`. Negative VMT slots are intentional. The `pointer` column is the address of the slot, the `target` column is the value read from the slot and the `base` column is the table reference point. The checker reads the pointer value from the original file and verifies that the target exists.

A 32-bit Delphi register call can use EAX, EDX and ECX before stack parameters. Self pointers, hidden result storage, managed string temporaries, floating-point returns and cleanup ownership need individual review. `helpers.tsv` records the inferred runtime convention with stack locations relative to entry ESP. `untyped.tsv` identifies signatures intentionally left alone. `win32-abi.tsv` records selected platform facts obtained using local C header declarations. This table describes the target ABI and does not link the application against a Windows library.

A concrete discrepancy remains in [the Direct3D initializer](../recovered/index.html#006793a8). The decompiled `Reset` expression shows three apparent arguments at a call for which the x86 shows two including the interface pointer. Check the actual stack setup, indirect slot and return cleanup before adopting that declaration. The local header and observed font interface disagree on the layout of `ID3DXFont`. It was left out of the typed interface set. A reopened sample of six representative functions produced identical C-like bodies. One signature at `005d4b00` lost its textual `__register` annotation on reopen. This illustrates why ABI evidence must survive separately from rendered text.

### Warnings and excluded fields

There are 28,932 decompiler warnings across 5,003 listings. [warnings.tsv](../recovered/metadata/warnings.tsv) reports 19,747 non-returning-call messages and 6,246 switch-related messages. The latter include restored Delphi finally continuations. DLL forwarding thunks account for 1,524 warnings. These groups overlap. Other messages include unreachable blocks, uncertain jump tables, overlapping globals, write attempts to read-only symbols and type propagation failures. Consider a warning in context before carrying behaviour into a native routine.

The packed [layouts.hpp](../recovered/metadata/layouts.hpp) uses opaque 32-bit addresses, explicit byte storage and static assertions. It is a reference for inspecting copied little-endian values. Do not reinterpret local OS handles, native pointers, C++ strings or live Linux object memory as these layouts. Fields that cannot be placed confidently have a reason in [layout-exclusions.tsv](../recovered/metadata/layout-exclusions.tsv). The following command rechecks layout assertions without creating any object files.

```sh
for compiler in g++ clang++; do
  printf '#include "layouts.hpp"\n' |
    "$compiler" -x c++ -std=c++20 -Wall -Wextra -Wpedantic -Werror \
      -Irecovered/metadata -fsyntax-only - || exit 1
done
```

## Three ways to follow the evidence

### Trace a menu command

1. In the browser, search for `form_menu2.Panel1.OnClick`. Compare the component path and event name in `events.tsv`.
2. Follow the target [00675614](../recovered/index.html#00675614). Compare its class and published method with `methods.tsv`.
3. Use **Show x86** to examine the actual branch and calls, then follow the relevant direct callees. If an indirect call is involved, compare the interface or dispatch slot separately.
4. Write down the user-visible action, preconditions and state changes. The native chooser in [setup.cpp](../native/app/setup.cpp) uses its own event model, layout and error handling. No VCL event object is passed to Linux code.

### Trace a script token

1. Open [005d1e68](../recovered/index.html#005d1e68), the script parser. Locate the token in [script-ops.tsv](../recovered/metadata/script-ops.tsv).
2. Check the literal comparison, stored ordinal and four-byte slot address. The dispatcher table begins at `005d4c2f`. Each target must be an instruction in [005d4b00](../recovered/index.html#005d4b00).
3. Review the two numeric-stack masks at `005d5c5c`, the arithmetic and the default edge. Follow the string stack separately.
4. Compare [program.cpp](../native/program.cpp), [machine.cpp](../native/machine.cpp) and [tests/script.cpp](../tests/script.cpp). The verifier checks the tokens, byte stores, jump targets and masks directly. Arithmetic corner cases and observable stack effects need the native tests as well.

### Trace a terrain or route discrepancy

Use [007860b0](../recovered/index.html#007860b0) for the global map loader, [007922a0](../recovered/index.html#007922a0) for the tile parser, [007a795c](../recovered/index.html#007a795c) for the elevation file and [007ab6ac](../recovered/index.html#007ab6ac) for height sampling. Compare the width and latitude helpers at [007f283c](../recovered/index.html#007f283c) and [007f26a0](../recovered/index.html#007f26a0). Check the actual tile, row direction, triangle split, road overlay and vehicle-local transform before concluding that an elevation mismatch is a coordinate conversion problem.

For a wrong stop sequence, compare [00729154](../recovered/index.html#00729154), [00734374](../recovered/index.html#00734374) and [0072d434](../recovered/index.html#0072d434) with [service.cpp](../native/service.cpp) and the [navigation guide](navigation.md). A timetable match by name alone cannot disambiguate two platforms with identical labels.

### Query an interior instruction from the shell

The browser can resolve an instruction inside a function. This small read-only example uses the same range semantics. An address at the exclusive end belongs to the following range only if that range starts there. A gap has no owner.

```sh
python3 - <<'PY'
import csv
from pathlib import Path
folder = Path("recovered/metadata")
def rows(name):
    with (folder / name).open(encoding="utf-8", newline="") as f:
        yield from csv.DictReader(f, delimiter="\t", quoting=csv.QUOTE_NONE)
address = int("005d4cef", 16)
owners = {r["function"] for r in rows("ranges.tsv")
          if int(r["first"], 16) <= address < int(r["exclusive_end"], 16)}
for row in rows("functions.tsv"):
    if row["address"] in owners:
        print(row["address"], row["symbol"], row["path"], row["line"])
PY
```

Record the digest, virtual address, observation, interpretation, confidence level and a focused test when translating a new behaviour. Prefer a small fixture that distinguishes two competing interpretations. A successful native test establishes what the C++ code does. A matching reference observation is needed to claim the same behaviour in the Windows build.
