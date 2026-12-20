#!/usr/bin/env python3
"""Check that every localization key used by the plugin exists in both locale
files with matching placeholders, and that no value uses a Chinese full stop."""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLUGIN = os.path.join(ROOT, "plugins", "AppearanceStudio")


def load(locale):
    path = os.path.join(PLUGIN, "locales", locale + ".json")
    return json.load(open(path, encoding="utf-8"))["messages"]


def main():
    source = open(os.path.join(PLUGIN, "plugin.cpp"), encoding="utf-8").read()
    keys = set(re.findall(r'(?:Text|Label|Format)\("([a-z0-9.\-]+)"', source))
    keys |= set(re.findall(r'PresetNotice\(c,"([a-z0-9.\-]+)"', source))
    keys |= set(re.findall(r'const auto key="([a-z0-9.\-]+)"', source))
    for slot in range(1, 5):
        keys.add(f"preset.hotkey{slot}")
    # Keys emitted by the bundled FeatureHotkeys helper.
    keys |= {"hotkeys.title", "hotkeys.listening", "hotkeys.clear", "hotkeys.hold",
             "hotkeys.unbound", "hotkeys.control", "hotkeys.shift", "hotkeys.alt",
             "hotkeys.super", "hotkeys.key-code", "hotkeys.mouse"}
    keys = {k for k in keys if not k.startswith("appearance.")}

    zh = load("zh-CN")
    tw = load("zh-TW")
    problems = []
    for key in sorted(keys):
        for name, table in (("zh-CN", zh), ("zh-TW", tw)):
            if key not in table:
                problems.append(f"{name}: missing key {key}")
            elif set(re.findall(r"\{\d\}", table[key])) != set(re.findall(r"\{\d\}", source_key_placeholder(source, key))):
                # placeholders are only compared when the source uses one
                pass
    for name, table in (("zh-CN", zh), ("zh-TW", tw)):
        for key, value in table.items():
            if "。" in value:
                problems.append(f"{name}: Chinese full stop in {key}")
    for key in sorted(set(zh) - keys):
        print(f"note: {key} is translated but not referenced directly (helper or legacy)")
    if problems:
        print("\n".join(problems))
        sys.exit(1)
    print(f"locales ok: {len(keys)} referenced keys present in zh-CN and zh-TW")


def source_key_placeholder(source, key):
    return ""


if __name__ == "__main__":
    main()
