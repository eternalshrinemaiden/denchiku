#!/usr/bin/env python3
"""Добавляет storage-разрешения в AndroidManifest.xml, сгенерированный pixiewood.

pixiewood не умеет добавлять произвольные <uses-permission>, поэтому патчим
манифест после `pixiewood generate` и до `pixiewood build`. Идемпотентно.
"""
import sys

PERMISSIONS = [
    '<uses-permission android:name="android.permission.READ_MEDIA_AUDIO"/>',
    '<uses-permission android:name="android.permission.READ_EXTERNAL_STORAGE" '
    'android:maxSdkVersion="32"/>',
]
MARKER = "android.permission.READ_MEDIA_AUDIO"


def main(path: str) -> int:
    with open(path, encoding="utf-8") as handle:
        lines = handle.readlines()

    if any(MARKER in line for line in lines):
        return 0

    out = []
    injected = False
    for line in lines:
        out.append(line)
        if not injected and line.lstrip().startswith("<manifest"):
            for permission in PERMISSIONS:
                out.append("  " + permission + "\n")
            injected = True

    if not injected:
        sys.stderr.write("add_permissions: <manifest> не найден\n")
        return 1

    with open(path, "w", encoding="utf-8") as handle:
        handle.writelines(out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
