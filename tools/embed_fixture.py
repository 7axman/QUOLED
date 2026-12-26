#!/usr/bin/env python3
"""Embed sim/fixture.json into include/fixture_default.h.

Compacts the fixture to the host publisher's wire style:
separators=(",", ":"), one flat-ish JSON object.
Run this after editing sim/fixture.json, before `pio run`.
"""
from __future__ import annotations

import json
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
SRC = ROOT / "sim" / "fixture.json"
DST = ROOT / "include" / "fixture_default.h"

REQUIRED_TOP = {"v", "ts", "dim", "shift_px", "page_s", "alert"}
REQUIRED_NESTED = {
    "rgb30": {"batt_pct", "batt_status", "charge_en", "temp_c"},
    "fleet": {"up", "total", "down"},
    "or": {"spend_today", "cred_left", "free_used", "free_limit", "currency"},
    "status": {"uptime_s", "heap", "wifi", "rssi", "src"},
}


def validate(doc: dict) -> list[str]:
    problems = []
    for key in sorted(REQUIRED_TOP):
        if key not in doc:
            problems.append("missing top-level key: %s" % key)
    for section, keys in REQUIRED_NESTED.items():
        node = doc.get(section)
        if not isinstance(node, dict):
            problems.append("missing or non-object section: %s" % section)
            continue
        for key in sorted(keys):
            if key not in node:
                problems.append("missing %s.%s" % (section, key))
    if not isinstance(doc.get("fleet", {}).get("down", []), list):
        problems.append("fleet.down must be a list")
    return problems


def main() -> int:
    # Optional arg lets a variant fixture be proven without touching the
    # canonical sim/fixture.json:  embed_fixture.py sim/fixture-alert.json
    src = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else SRC
    raw = src.read_text(encoding="utf-8")
    doc = json.loads(raw)

    problems = validate(doc)
    if problems:
        print("fixture.json FAILED schema validation:")
        for p in problems:
            print("  - " + p)
        return 1

    # host publisher wire style: compact separators, no trailing whitespace.
    compact = json.dumps(doc, separators=(",", ":"), ensure_ascii=False)
    if '")JSON"' in compact:
        print("refusing to emit: fixture contains the raw-string terminator")
        return 1

    header = """// GENERATED FILE -- do not edit by hand.
// Regenerate:  python3 tools/embed_fixture.py
// Source:      sim/fixture.json  (compact host-publisher wire style)
#pragma once

// ticker.v1 fixture, embedded so the Wokwi sim runs with no network and no
// filesystem. A real deployment swaps this for a publisher feed; the schema
// and the parser stay identical.
static const char TICKER_FIXTURE_JSON[] = R"JSON(%s)JSON";
""" % compact

    DST.parent.mkdir(parents=True, exist_ok=True)
    DST.write_text(header, encoding="utf-8")
    print("wrote %s (%d bytes of JSON, header %d bytes)"
          % (DST.relative_to(ROOT), len(compact), len(header)))
    return 0


if __name__ == "__main__":
    sys.exit(main())