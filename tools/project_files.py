"""Shared inventory for the native source viewer and rebuildable source archive."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# The two generated data trees, installed content and build trees are never
# walked. Restrict non-source formats to the explicit synthetic fixtures.
TOP = {"README.md", "AGENTS.md", "LICENSE", "CMakeLists.txt", "CMakePresets.json", "build.sh", "build-trace.sh", "build-benchmark.sh", "omsi-linux", "omsi-proton", ".gitignore"}
TOP.update({"build.bat", "build-trace.bat", "build-benchmark.bat",
            "windows_build_parallel.bat", "windows_clang_env.bat"})
FIXTURES = {
    "tests/quality/data.json", "tests/quality/mutations.json", "tests/quality/render_mutations.json", "tests/quality/system_mutations.json", "tests/quality/scenarios.json",
    "tests/quality/README.md", "tests/quality/AGENTS.md", "tests/quality/overlay.omsp",
    "tests/world/porto108.drive", "tests/quality/snow-braking.drive", "tests/quality/berlin-junction.drive",
    "examples/coupling.drive", "examples/counter.osc", "examples/climate.drive", "examples/maintenance.drive", "examples/doors.drive", "examples/manual.drive", "examples/terminal.drive", "examples/wheel.controls", "tests/app/lamps.drive",
    "tests/passengers/cabin.cfg", "tests/passengers/curve.cfg", "tests/passengers/fixture.bus", "tests/passengers/head.cfg",
    "tests/passengers/middle.cfg", "tests/passengers/paths.cfg", "tests/passengers/rear.cfg",
    "tests/ticketing/cash.bus", "tests/ticketing/comfort.otp", "tests/ticketing/currency.cfg",
    "tests/ticketing/desk.osc", "tests/ticketing/desk.otp", "tests/ticketing/mode.otp",
    "tests/vehicle/instruments.bus", "tests/vehicle/instruments.osc",
    "tests/vehicle/chain.bus", "tests/vehicle/joint.bus", "tests/vehicle/manual.bus",
    "tests/vehicle/manual.osc", "tests/vehicle/middle.bus", "tests/vehicle/tail.bus",
    "tests/vehicle/test.bus", "tests/vehicle/test.osc",
    "native/render/diligent/shaders/fsr1/LICENSE.txt",
    "native/render/diligent/shaders/smaa/LICENSE.txt",
    "native/render/diligent/shaders/smaa/SMAA.hlsl",
    "native/render/diligent/shaders/smaa/AreaTex.h",
    "native/render/diligent/shaders/smaa/SearchTex.h",
    "docs/early-test-writes.tsv", "tools/win32-abi.tsv", "tools/browser.html",
    "tools/manual.html", "tools/form_view.html",
}
FORMATS = {"native": {".cpp", ".hpp", ".hlsli", ".vert", ".frag", ".comp", ".glsl", ".cmake"}, "tests": {".cpp", ".hpp", ".py", ".hlsl"},
           "examples": {".cpp", ".hpp"}, "docs": {".md"}, "tools": {".py", ".java", ".sh"}}


def project_files(manual=False):
    names = set(TOP) | FIXTURES
    if manual:
        names.add("docs/index.html")
    for directory, suffixes in FORMATS.items():
        for path in (ROOT/directory).rglob("*"):
            if path.name in ("CMakeLists.txt", "AGENTS.md") or path.suffix in suffixes:
                names.add(path.relative_to(ROOT).as_posix())
    for name in sorted(names):
        file = ROOT / name
        if not file.is_file() or file.resolve() != file or file.stat().st_size > 16_000_000:
            raise ValueError(f"expected local regular source file {name}")
        yield name, file


def source_texts():
    for name, file in project_files():
        if (file.suffix != ".md" and name != ".gitignore") or name == "tests/quality/README.md":
            # The pinned upstream shader contains Latin-1 annotation bytes.
            # Preserve the distributed source bytes and decode only for the viewer.
            encoding = "latin-1" if name == "native/render/diligent/shaders/smaa/SMAA.hlsl" else "utf-8"
            yield name, file.read_text(encoding=encoding)
