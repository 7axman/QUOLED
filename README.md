![QUOLED hero](docs/img/hero.svg)

# QUOLED

**quota + OLED** — a tiny always-on status display: API quota/spend gauges and
fleet health on a 128×64 SSD1306, driven by a $10-class ESP32 board. It polls one
local JSON feed over LAN and renders two rotating pages. MIT licensed.

![QUOLED state gallery](docs/img/quoled-strip.png)

*Rendered from firmware framebuffer (demo data)*

## What it does

- **Two-page rotating UI** — page 1: "OR TODAY" header over the spend figure,
  credit-left column, free-request bar;
  page 2: a 2×2 grid of vertical quota gauges (weekly + 5-hour windows, two
  providers) with live reset countdowns (`4h12` / `37m`).
- **Measured budget, no PSRAM** — static RAM 58,856 B / 327,680 B (**18.0%**);
  flash used 1,185,489 B of the 3,145,728 B huge_app app partition (**37.7%**; 4 MB chip)
  (PlatformIO size report; runtime heap headroom after WiFi connect is a separate,
  pending bench measurement).
- **Default cadence** — poll every 30 s (`poll_s`), page dwell 8 s (`page_s`), both
  configurable per device from the SD card.
- **Graceful degradation everywhere** — no SD → built-in defaults; no wifi
  credentials → stays offline on the embedded frame; poll failure → keeps the last
  good frame and ages it visibly instead of lying.
- **Stale-feed awareness** — once the last good frame passes 2× the poll interval
  the header shows its age (`~5m`); past the stale threshold it says `STALE`.
  Countdown cells keep ticking on frame epoch + elapsed age while stale.
- **Anti-burn-in** — every page change *and* a wall-clock tick (default every
  10 min) translates the whole UI by a pixel phase; page 2's gauge orientation is
  deliberately orthogonal to page 1's bar.
- **Alerts ride along** — `alert=1` switches the header to `ALERT / QUOTAS`, prints
  `!ALERT`, blinks an LED at 4 Hz, and appends JSONL alerts to the SD card with a
  100-entry in-memory ring as fallback.
- **Everything configurable from the card** — `/config.json` seeds cadence, dims,
  shift, thresholds and the three QoL feature flags (all default ON).

## Screenshots

All frames below are *rendered from firmware framebuffer (demo data)* — invented
values through the real parser/renderer path (simulator or host harness), never
from a production feed.

| Page 1 — OpenRouter-style spend | Page 2 — quota grid |
|---|---|
| ![page1](docs/img/quoled-page1-openrouter.png) | ![page2](docs/img/quoled-page2-quotas.png) |

*Rendered from firmware framebuffer (demo data)* — Page 2 gauge legend: **G** = Gemini · **O** = Claude/GPT ("other") · **7** = weekly window · **5** = 5-hour window · **2h59m** = time to reset (UTC correct).

| Gauge label | Meaning |
|---|---|
| **G** | Gemini |
| **O** | Claude/GPT ("other") |
| **7** | weekly window |
| **5** | 5-hour window |
| **2h59m** | time to reset (UTC correct) |

| Alert state | Feed aging | Stale |
|---|---|---|
| ![alert](docs/img/quoled-alert.png) | ![age](docs/img/quoled-feed-age.png) | ![stale](docs/img/quoled-stale.png) |

## Hardware

| Item | Value |
|---|---|
| Board | LilyGO T3 LoRa32 (ESP32-PICO-D4, 4 MB flash, **no PSRAM**) |
| Display | onboard SSD1306 0.96″ 128×64 mono, I2C @ 0x3C |
| Storage (optional) | onboard microSD — config seed + alert JSONL log |
| LED (optional) | GPIO 25 alert blinker |

| Function | GPIO |
|---|---|
| OLED SDA / SCL | 21 / 22 |
| OLED RST | 16 (board-variant dependent; firmware tolerates absence) |
| microSD CS / MOSI / MISO / SCK | 13 / 15 / 2 / 14 (dedicated HSPI) |
| Alert LED | 25 |

Bench note: on PICO-D4 silicon, GPIO 16/17 are bonded to the in-package flash —
never drive them.

## Quick start

1. Clone this repo and `cd` into it.
2. `cp include/sd_config.example.h include/sd_config.h`, then set `publisher_url`
   to your feed (placeholder format: `http://<host>:8150/ticker`).
3. Optional: seed the microSD root with `/config.json` (see
   [`config.example.json`](config.example.json)) and a wifi credential file — the
   loader contract is documented in `include/sd_config.example.h`.
4. Build: `pio run`. This project is **sim-first**: it is proven in Wokwi
   ([`diagram.json`](diagram.json) + [`wokwi.toml`](wokwi.toml)) before any hardware.
   Screenshot tooling: build with `-DQUOLED_DEMO=1` (loads
   [`docs/demo/ticker.demo.json`](docs/demo/ticker.demo.json) via
   [`tools/embed_demo.py`](tools/embed_demo.py)) — no network involved.
5. Flash when you're ready: `pio run -t upload`. Treat flashing as its own
   deliberate step; the sim proves logic, not radio behaviour.

## `ticker.v1` wire schema

Compact flat JSON (`,`/`:` separators, epoch `ts`). Every field is optional with a
safe default — an old publisher can never break a new firmware:

| Field | Type | Meaning |
|---|---|---|
| `v` | int | schema version (must equal 1) |
| `ts` | epoch s | frame timestamp (anchors countdown math) |
| `dim` | 1–8 | brightness level (maps to SSD1306 contrast) |
| `shift_px` | 0–2 | burn-in shift amplitude |
| `page_s` | s | page dwell time |
| `alert` / `alert_msg` | 0/1, str | alert flag + message |
| `rgb30.{batt_pct,batt_status,charge_en,temp_c}` | num/str/bool | battery sensor block (RGB30 handheld) |
| `fleet.{up,total,down[]}` | num/num/str[] | fleet health block |
| `or.{spend_today,cred_left,free_used,free_limit,currency}` | num/str | API spend + free-quota block |
| `g.{gem_wk,gem_5h,gem_5h_reset,cld_wk,cld_5h,cld_5h_reset}` | num/str | provider quota block (`-1` = unknown sentinel; resets accept short `DDThh:mm` or full ISO `Z` stamps) |
| `status.{uptime_s,heap,wifi,rssi,src}` | num/str | telemetry passthrough |

## Configuration keys (`/config.json`)

| Key | Default | Meaning |
|---|---|---|
| `publisher_url` | compile-time placeholder | feed endpoint polled over HTTP |
| `poll_s` / `page_s` | 30 / 8 | poll interval / page dwell |
| `dim_day` / `dim_night` | 5 / 1 | brightness levels |
| `shift_px` | 1 | burn-in shift amplitude (0 disables) |
| `low_cred_usd` | 3.0 | low-credit warning threshold |
| `silent_mode_when_ok` / `log_alerts_to_sd` | true / true | alert behaviour toggles |
| `fx_stale_age` / `fx_reset_countdown` / `fx_pixel_shift` | true | QoL feature flags |
| `fx_shift_min` | 10 | time-based shift cadence (minutes) |

## Design notes & honest limits

- Verified at **build and simulator level only** (Wokwi CLI screenshots + a host
  framebuffer render path). Runtime hardware behaviour — wifi heap headroom, real
  RSSI/power draw, SD endurance — awaits a bench window. The RAM figure counts
  static DRAM only.
- The public wire schema names the battery block `rgb30` (RGB30 = the Powkiddy
  RGB30 handheld whose sensor block this is); the operator's live host still
  emits the legacy key name until updated — firmware built from this repo
  expects `rgb30` (see CHANGELOG v4.2.2).
- Framework choice is deliberate: see the
  [LVGL feasibility memo](docs/LVGL-FEASIBILITY.md) — verdict: *feasible but not
  recommended* for this target (retained-mode UI buys zero here). Sources cited.
- Architecture diagrams: [`docs/DIAGRAMS.md`](docs/DIAGRAMS.md).

## Roadmap

- **2026-12-26 · v4.2.0** — de-cluttered UI, QoL flag trio, ISO reset-stamp fix,
  demo-data screenshot infrastructure, measured-budget docs.
- **Q1 2027** — runtime heap telemetry (`ESP.getFreeHeap()` sampling on the status
  page candidate list); night-dim scheduling (`dim_night` is plumbed but unused);
  LVGL spike build *only if* an interactive UI enters scope; bench validation when
  a hardware window opens.

## License

MIT — see [LICENSE](LICENSE). Copyright (c) 2026 7axman.

Build-budget figures were produced by PlatformIO size reports archived beside the
working tree; the public copy sanitizes comments/log labels only (behaviour
identical to the measured build).