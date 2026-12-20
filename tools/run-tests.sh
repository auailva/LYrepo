#!/usr/bin/env bash
# Host-side checks that do not need the game running.
# Usage: tools/run-tests.sh   (ZIG=/path/to/zig overrides toolchain discovery)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

if [[ -z "${ZIG:-}" ]]; then
    for candidate in "$ROOT/../.tools/zig-windows-x86_64-0.13.0/zig.exe" "$(command -v zig || true)"; do
        if [[ -n "$candidate" && -x "$candidate" ]]; then ZIG="$candidate"; break; fi
    done
fi

echo "== settings codec / migration tests"
mkdir -p .build
if [[ -n "${ZIG:-}" && -x "$ZIG" ]]; then
    "$ZIG" c++ -std=c++20 -O1 -o .build/settings_test.exe -I third_party tests/settings_test.cpp 2>/dev/null
    ./.build/settings_test.exe
else
    echo "zig not found; skipping settings_test build"
fi

echo "== locale key check"
python tools/check-locales.py | tail -1

echo "== package entry smoke test"
if [[ -f dist/AppearanceStudio/plugin.dll ]]; then
    python tools/test-entry.py
else
    echo "dist/AppearanceStudio/plugin.dll not built; run tools/build-zig.sh first"
fi

echo "== host load smoke test (mock Cabbird v1.6.0 services)"
if [[ -f dist/AppearanceStudio/plugin.dll ]]; then
    if [[ -n "${ZIG:-}" && -x "$ZIG" ]]; then
        "$ZIG" c++ -target x86_64-windows-gnu -std=c++20 -O1 \
            -I third_party/cabbird-sdk/include -I third_party \
            -o .build/host_smoke.exe tests/host_smoke.cpp 2>/dev/null
        ./.build/host_smoke.exe dist/AppearanceStudio
    else
        echo "zig not found; skipping host_smoke build"
    fi
else
    echo "dist/AppearanceStudio/plugin.dll not built; skipping host_smoke"
fi
