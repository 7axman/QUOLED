<!-- DRAFT profile README for the 7axman GitHub account. Handle-only: no real
     name, no location, no employer. Facts below tie to measured artifacts or
     published research notes; anything unmeasured is phrased as such. -->

# 7axman

Maker-engineer building small always-on observability hardware and the local-first
tooling around it: quota gauges on glass, LAN telemetry feeds, and simulator-proven
firmware workflows.

**Focus areas**

1. Tiny always-on displays — ESP32 + monochrome OLED, strict RAM/flash budgets.
2. Local-first telemetry — compact JSON feeds, quota/spend observability, graceful
   offline degradation.
3. BLE-MIDI device research — catalogue work on shipping custom-firmware options
   and emulator-based testing.

**Pinned projects**

- **QUOLED** — quota + OLED status ticker for ESP32/SSD1306 128×64. Measured:
  18.0% static RAM and 37.7% flash on a no-PSRAM ESP32-PICO-D4 (PlatformIO size
  report); sim-proven screenshot pipeline included. `C++ · PlatformIO · MIT`
- **fm1-ble-m5stopwatch** — BLE stopwatch/MIDI experiment plus a fleet survey:
  ~31 shipping BLE-MIDI custom firmwares catalogued, with a ~500 ms boot-spike
  observation noted per device class. Research notes; repo access on request.
- *(third slot reserved — next public build gets pinned here.)*

**Stack**

`ESP32` · `PlatformIO` · `C++` · `ArduinoJson` · `Wokwi` · `Python` · `MIT`

**Now / next (Q1 2027)**

- Now: QUOLED v4.2 polish — de-cluttered UI, stale-feed awareness, demo-data
  screenshot infrastructure; public-readiness review underway.
- Next: bench validation window for QUOLED hardware; runtime heap telemetry;
  LVGL spike measurement if an interactive UI ever earns its RAM.