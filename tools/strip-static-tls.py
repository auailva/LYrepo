#!/usr/bin/env python3
"""Clear the PE TLS data directory of a MinGW-built plugin DLL.

Cabbird maps plugins manually and rejects images that need loader-managed
static TLS (StartAddressOfRawData != EndAddressOfRawData or SizeOfZeroFill != 0).
The Zig/MinGW CRT startup objects always emit an empty 8-byte .tls placeholder
plus a __dyn_tls_init callback even when the plugin uses no thread_local data;
clearing the TLS directory entry keeps the image loadable by the host while
leaving all code and data untouched. Run after linking; safe to run twice.
"""
import struct
import sys


def strip(path):
    data = bytearray(open(path, "rb").read())
    if data[:2] != b"MZ":
        raise SystemExit(f"{path}: not a PE image")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise SystemExit(f"{path}: missing PE signature")
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic != 0x20B:
        raise SystemExit(f"{path}: expected a PE32+ (x64) image")
    directory = opt + 112 + 9 * 8  # IMAGE_DIRECTORY_ENTRY_TLS
    rva, size = struct.unpack_from("<II", data, directory)
    struct.pack_into("<II", data, directory, 0, 0)
    open(path, "wb").write(data)
    return rva, size


if __name__ == "__main__":
    for target in sys.argv[1:]:
        rva, size = strip(target)
        print(f"{target}: cleared TLS directory (was rva={rva:#x} size={size})")
