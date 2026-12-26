#!/usr/bin/env python3
"""Embed docs/demo/ticker.demo.json into include/demo_frame.h.

Used only by QUOLED_DEMO sim builds (-DQUOLED_DEMO=1) that render the sanitized
demo frame for screenshot generation. Run after editing the demo JSON.
The demo frame carries no hosts, IPs, network names, secrets, or personal names.
"""
from __future__ import annotations

import json
import pathlib

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
SRC = ROOT / "docs" / "demo" / "ticker.demo.json"
DST = ROOT / "include" / "demo_frame.h"

REQUIRED_TOP = {"v", "ts", "dim", "shift_px", "page_s", "alert"}


def main() -> int:
    doc = json.loads(SRC.read_text())
    missing = REQUIRED_TOP - set(doc)
    if missing:
        raise SystemExit(f"demo json missing required keys: {sorted(missing)}")
    compact = json.dumps(doc, separators=(",", ":"))
    header = (
        "// GENERATED FILE -- do not edit by hand.\n"
        "// Regenerate:  python3 tools/embed_demo.py\n"
        "// Source:      docs/demo/ticker.demo.json (sanitized demo frame;\n"
        "//              loaded only by QUOLED_DEMO sim builds, never by default)\n"
        "#pragma once\n\n"
        f'static const char QUOLED_DEMO_JSON[] = R"JSON({compact})JSON";\n'
    )
    DST.write_text(header)
    print(f"wrote {DST.relative_to(ROOT)} ({len(compact)} bytes of JSON, header {len(header)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())