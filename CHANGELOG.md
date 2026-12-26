# Changelog

## v4.2.2 — 2026-12-26 (BD fix)

- Rename: the battery-block JSON key is now `rgb30` (lowercase, like the
  sibling keys); prose uses RGB30 (Powkiddy RGB30 handheld). Applied repo-wide;
  the legacy spelling is privacy-gate-scanned (its grep must stay at 0).
- Page-1 collision fix: header title is now "OR TODAY" (≤ 8 chars so the age
  suffix always fits beside it); the "today" label under the spend figure is
  gone; the credit column keeps "left" above "$11.49" (2 decimals); footer
  reads "Free 312/1000"; the request bar sits at its original y.
- Pixel-level layout QC in the render harness: every text bbox is asserted
  in-bounds and non-intersecting (against other text and the bar), and the
  age/STALE suffix presence is asserted.
- docs/img regenerated with this repo as the source of truth; sha256-verified
  against the working-tree renders (pages/alert via simulator, age/stale via
  the host framebuffer harness).
- Measured: static RAM 58,856 B (18.0%) unchanged; flash per build archived
  in the working-tree evidence logs.

## v4.2.1 — 2026-12-26 (polish)

- Page-1 legibility (legend-free reading): credit column right-aligned as
  "left" above the figure with 2 decimals; bar shifted 1 px down for margins.
  (Superseded by the v4.2.2 collision fix.)
- Gauge legend documented: README caption + table and an llms.txt line —
  G = Gemini, O = Claude/GPT ("other"), 7 = weekly window, 5 = 5-hour window,
  countdown = time to reset (UTC correct).
- Wire-schema rename: the battery block moved from the legacy internal key to
  the public name (final key: `rgb30`, see v4.2.2). The operator's live host
  still emits the legacy key name until updated; the host must emit `rgb30`
  before any firmware built from this repo is flashed (flashing stays a
  separate, gated decision). The legacy name is gate-scanned.
- PROFILE-README.draft.md moved out of this repository (kept as a local-only
  draft elsewhere, figures still labeled UNATTESTED); the repo ships no
  profile content.
- Measured delta vs v4.2.0: static RAM unchanged 58,856 B (18.0%); flash
  +88 B → 1,185,577 B (37.7%) for the page-1 label redesign (the sanitized
  repo copy builds at 1,185,517 B; comment/log-label sanitization accounts
  for the difference).

## v4.2.0 — 2026-12-26

- UI de-clutter: page-indicator dots and the `dim/sh` footer telemetry removed;
  the footer now prints `!ALERT` only while an alert is active.
- Three QoL features, each behind a config flag (default ON):
  - **Feed-age indicator**: header shows `~Xm` once the last good frame ages past
    2× the poll interval, and `STALE` past the stale threshold.
  - **Compact reset countdown**: 5h quota cells show `4h12` / `37m` instead of raw
    stamps, with a graceful `HH:MM` fallback; the countdown keeps ticking while the
    feed is stale (frame epoch advanced by elapsed time since the last good frame).
  - **Time-based pixel shift**: burn-in protection advances on a wall-clock cadence
    (`fx_shift_min`, default 10), independent of page changes.
- **Fix**: 5h reset-stamp buffers widened 12 → 24 bytes. Full ISO-8601 `Z` stamps
  (what live publishers emit) were silently truncated, breaking countdown parsing.
- Demo-data infrastructure: `docs/demo/ticker.demo.json` (sanitized, invented
  values), sim-only `-DQUOLED_DEMO=1` build flag, and a host-framebuffer render
  path that injects the demo frame through the real parse path for screenshot
  generation. Output pipeline: Wokwi CLI screenshots + 4× nearest-neighbour PNGs.
- Docs: LVGL feasibility memo rev 2.1 (independent red-team pass applied);
  Mermaid data-flow + page-cycle diagrams (`docs/DIAGRAMS.md`); hero SVG.
- Measured build budget (PlatformIO, env `ttgo-lora32-v21`):
  static RAM 58,856 B / 327,680 B (18.0%); flash used (ELF) 1,185,489 B /
  3,145,728 B (37.7%); `firmware.bin` image 1,201,504 B. Size reports archived
  beside the working tree.

## v4.1.x lineage (pre-public development)

- SD beacon config (`/config.json`, wifi credential file on the card), HTTP
  polling of the `ticker.v1` feed, alert JSONL logging with a 100-entry in-memory
  ring fallback, and graceful degradation at every step (no SD → defaults,
  no credentials → offline, poll failure → hold last good frame).
- Page 2 reworked into a 2×2 vertical-gauge quota grid (weekly + 5h windows for
  two providers), orientation deliberately orthogonal to page 1's single
  horizontal bar for anti-burn-in.

Hardware flashing remains a separate, explicitly gated decision. Everything in
this release line is verified at build/simulator level only.