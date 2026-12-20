#!/usr/bin/env python3
"""Load the built plugin.dll in-process and call CabbirdPluginEntryV1 with a
host-shaped descriptor. Verifies the DLL loads without extra runtime DLLs,
exports the entry point and fills the identity fields / callbacks."""
import ctypes
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class StringView(ctypes.Structure):
    _fields_ = [("data", ctypes.c_char_p), ("size", ctypes.c_size_t)]


class Status(ctypes.Structure):
    _fields_ = [("code", ctypes.c_uint32), ("reserved", ctypes.c_uint32),
                ("message", StringView)]


CALLBACK = ctypes.CFUNCTYPE(Status, ctypes.c_void_p, ctypes.c_void_p)
CALLBACK_START = ctypes.CFUNCTYPE(Status, ctypes.c_void_p)
CALLBACK_STOP = ctypes.CFUNCTYPE(Status, ctypes.c_void_p, ctypes.c_uint32)
CALLBACK_UNLOAD = ctypes.CFUNCTYPE(None, ctypes.c_void_p)
CALLBACK_UPDATE = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_double)
CALLBACK_DRAW = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p)


class Descriptor(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32), ("api_major", ctypes.c_uint16), ("api_minor", ctypes.c_uint16),
        ("id", StringView), ("name", StringView), ("author", StringView), ("version", StringView),
        ("on_load", CALLBACK), ("on_start", CALLBACK_START), ("on_stop", CALLBACK_STOP),
        ("on_unload", CALLBACK_UNLOAD), ("on_update", CALLBACK_UPDATE), ("on_draw", CALLBACK_DRAW),
    ]


def main():
    package = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "dist", "AppearanceStudio")
    manifest = json.load(open(os.path.join(package, "manifest.json"), encoding="utf-8"))
    dll_path = os.path.join(package, manifest["entry"])
    dll = ctypes.CDLL(os.path.abspath(dll_path))
    entry = dll.CabbirdPluginEntryV1
    entry.argtypes = [ctypes.POINTER(Descriptor)]
    entry.restype = Status

    descriptor = Descriptor()
    descriptor.struct_size = ctypes.sizeof(Descriptor)
    descriptor.api_major = 1
    descriptor.api_minor = 0
    status = entry(ctypes.byref(descriptor))
    assert status.code == 0, f"entry returned {status.code}"
    got = {
        "id": descriptor.id.data[:descriptor.id.size].decode(),
        "name": descriptor.name.data[:descriptor.name.size].decode(),
        "author": descriptor.author.data[:descriptor.author.size].decode(),
        "version": descriptor.version.data[:descriptor.version.size].decode(),
    }
    for field in ("id", "name", "author", "version"):
        assert got[field] == manifest[field], (field, got[field], manifest[field])
    assert all([descriptor.on_load, descriptor.on_start, descriptor.on_stop,
                descriptor.on_unload, descriptor.on_update, descriptor.on_draw])
    print("entry ok:", got)
    print("callbacks:", "load/start/stop/unload/update/draw present")


if __name__ == "__main__":
    main()
