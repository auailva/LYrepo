#!/usr/bin/env bash
# Build Appearance Studio with a portable Zig toolchain (no Visual Studio needed).
# Usage: tools/build-zig.sh [output-dir]
#   ZIG=/path/to/zig  overrides toolchain discovery.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$ROOT/dist/AppearanceStudio}"
BUILD="$ROOT/.build/zig"
GEN="$BUILD/generated"

if [[ -z "${ZIG:-}" ]]; then
    for candidate in "$ROOT/../.tools/zig-windows-x86_64-0.13.0/zig.exe" "$(command -v zig || true)"; do
        if [[ -n "$candidate" && -x "$candidate" ]]; then ZIG="$candidate"; break; fi
    done
fi
if [[ -z "${ZIG:-}" || ! -x "$ZIG" ]]; then
    echo "zig not found; set ZIG=/path/to/zig" >&2
    exit 1
fi

mkdir -p "$GEN" "$OUT"

# Generate cmake/plugin_metadata.hpp.in's output straight from manifest.json.
python - "$ROOT/plugins/AppearanceStudio/manifest.json" "$GEN/plugin_metadata.hpp" <<'PY'
import json, sys
manifest = json.load(open(sys.argv[1], encoding="utf-8"))
def esc(value):
    return value.replace("\\", "\\\\").replace('"', '\\"')
with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as out:
    out.write("#pragma once\n\nnamespace plugin_metadata {\n")
    for field in ("id", "name", "author", "version"):
        out.write(f'inline constexpr char {field}[] = "{esc(manifest[field])}";\n')
    out.write("}\n")
PY

SOURCES=(
    "$ROOT/plugins/AppearanceStudio/plugin.cpp"
    "$ROOT/plugins/AppearanceStudio/runtime.cpp"
    "$ROOT/plugins/AppearanceStudio/world.cpp"
    "$ROOT/plugins/AppearanceStudio/world_dorm.cpp"
    "$ROOT/plugins/AppearanceStudio/world_wardrobe.cpp"
)

# -fms-extensions keeps the SDK's SEH (__try/__except) guards compiling under
# clang; MSVC builds (CMake preset) use native SEH.
"$ZIG" c++ -target x86_64-windows-gnu -std=c++20 -O2 -shared -fms-extensions \
    -DUNICODE -D_UNICODE \
    -Wno-c++11-narrowing -Wno-dll-attribute-on-redeclaration \
    -o "$OUT/plugin.dll" \
    -I "$ROOT/third_party/cabbird-sdk/include" \
    -I "$ROOT/third_party" \
    -I "$GEN" \
    -I "$ROOT/plugins/AppearanceStudio" \
    -I "$ROOT/plugins" \
    "${SOURCES[@]}"

# Cabbird maps plugins manually and rejects loader-managed static TLS; the
# MinGW CRT always emits an empty TLS placeholder, so clear the directory.
python "$ROOT/tools/strip-static-tls.py" "$OUT/plugin.dll"
rm -f "$OUT/plugin.lib" "$OUT/plugin.pdb"

cp "$ROOT/plugins/AppearanceStudio/manifest.json" "$OUT/manifest.json"
rm -rf "$OUT/locales" "$OUT/profile"
cp -r "$ROOT/plugins/AppearanceStudio/locales" "$OUT/locales"
cp -r "$ROOT/plugins/AppearanceStudio/profile" "$OUT/profile"

echo "Built package: $OUT"
ls -la "$OUT"
