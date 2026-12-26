# LVGL Feasibility on the QUOLED Target Hardware

Compiled 2026-12-26 · Revision 2.1 — independent red-team pass applied (findings and
dispositions recorded at the bottom); baseline refreshed for the v4.2 build (reset-stamp
buffers widened 12→24 B for full ISO Z stamps). Build-only analysis: nothing in this
memo was flashed to hardware; all figures come from `pio run` size reports on the
working tree (logs archived beside it).

## Question

QUOLED renders API quota/spend gauges + fleet health on a 128×64 SSD1306 driven by
a LilyGO T3 LoRa32 (ESP32-PICO-D4, 4 MB flash, **no PSRAM**). Current firmware draws
directly with Adafruit_GFX + Adafruit_SSD1306. Is switching to **LVGL v9** feasible
and worthwhile versus staying on Adafruit_GFX or moving to U8g2?

## Measured baseline (this project, `pio run`, env `ttgo-lora32-v21`)

| Metric | Value | Notes |
|---|---|---|
| Static RAM used | 58,856 B of 327,680 B (**18.0%**) | PlatformIO size report; counts statically allocated DRAM only |
| Flash used (ELF) | 1,185,489 B of 3,145,728 B (**37.7%**) | App budget = `huge_app.csv` app0 slot, 0x300000 B (see `platformio.ini`) |
| Firmware image | 1,201,504 B (`firmware.bin`) | Merged image incl. headers; a different metric from the ELF flash-usage figure above |
| Display | SSD1306 128×64 mono, I2C 0x3C | Wiring proven in the Wokwi simulator (logic/wiring only — not a RAM/flash/timing proof) |
| Chip | ESP32-PICO-D4, 4 MB flash, no PSRAM | Board variant `ttgo-lora32-v21` |

Size-report logs for these builds are archived in the project's working evidence
log (kept beside the working tree; not shipped inside this repository).

Two corrections carried from the red-team pass:

- **The display framebuffer is NOT in the static RAM figure.** The sketch constructs
  `Adafruit_SSD1306` without an external buffer, so the 1,024-byte frame buffer is
  allocated from the heap at runtime inside `begin()`. PlatformIO's RAM percentage
  counts static DRAM only.
- **Static headroom ≠ runtime headroom.** WiFi/lwIP consume tens of KB of heap once
  connected; an LVGL forum thread puts the classic ESP32 at "a total of 520KB of
  RAM … about 320KB available for user use", noting "if you are using WiFi or
  Bluetooth that number drops significantly" [1]. That is external guidance, not a
  measurement of this device. Runtime availability must be measured on hardware
  (`ESP.getFreeHeap()` after WiFi connect) before any adoption decision — that test
  is owner-gated (project policy: no flashing without GO).

## LVGL v9 specifics for a 1-bit 128×64 panel

From the official LVGL documentation:

- **Color format**: `LV_COLOR_DEPTH 1` / `LV_COLOR_FORMAT_I1` renders directly in
  1-bit for monochrome displays; bits are row-mapped, MSB first. [2][3]
- **Layout caveat (red-team correction)**: LVGL's I1 buffers are row-major, while
  SSD1306 page memory is column/page-major. LVGL ships
  `lv_draw_sw_i1_convert_to_vtiled()` precisely because controllers may need a
  different draw-buffer mapping — a port must transpose in the flush callback and
  honour the `Nx8` rounding rules (updated areas start/end on `Nx8` coordinates,
  buffer 8 bytes larger). [2]
- **Draw buffer math**: in full/direct rendering modes the buffer must hold the whole
  screen: `(horizontal_resolution × vertical_resolution / 8) + 8` bytes → for
  128×64 that is **1,032 bytes**. Partial rendering allows smaller stripe buffers;
  the docs recommend a display buffer of at least the horizontal resolution in
  pixels, ideally 10×. [2][4]
- **Minimum requirements** (official): Flash/ROM "> 64 kB for the very essential
  components (> 180 kB recommended)"; static RAM ~2 kB; stack > 2 kB (> 8 kB
  recommended); dynamic heap (one fixed `LV_MEM_SIZE` pool allocated at init) > 2 KB,
  with > 48 KB recommended if using many GUI widgets. [4]
- Espressif's LVGL adapter documentation recommends small stripe buffers (default
  buffer height 10 rows) on targets **without PSRAM**, and notes full-screen RGB565
  buffering typically requires PSRAM — irrelevant here because I1 at 128×64 needs
  only ~1 KB per buffer. Source [5] is **ESP-IDF-scoped** (the adapter requires
  ESP-IDF ≥ 5.5); this project is Arduino/PlatformIO, where the same guidance
  transfers but the port must be hand-written: `lv_port_disp`, a flush callback
  (with the I1→vtiled transpose above), and `lib_deps` wiring in `platformio.ini`.

**Footprint: estimate, not built.** Nothing here has been compiled against LVGL.
The documented "> 180 kB recommended" flash figure plus unquantified font costs
(Montserrat sizes, glyph sets) make **≥150–250 KB flash** a plausible planning
number, and RAM beyond the library baseline low-single-digit KB — but both must be
confirmed by a spike build before any adoption decision. Against the measured
budget (≈1.9 MB free flash per the table above) that estimate would fit, with
runtime heap headroom still unverified.

## Comparison

| Criterion | Adafruit_GFX + SSD1306 (current) | U8g2 | LVGL v9 |
|---|---|---|---|
| Draw model | immediate-mode drawing onto a 1 KB framebuffer (runtime heap) | constructor-selectable: `_F` full-frame mode keeps the whole frame in RAM; `_1`/`_2` page modes keep one/two pages [6][7] | retained-mode widget tree + software renderer |
| RAM overhead | 1,024 B framebuffer (heap, outside the static 18.0% figure) | derived from [6]: full frame = 128×64/8 = 1,024 B; each page = 128 B → 128–256 B in page modes | widget objects + the fixed `LV_MEM_SIZE` pool (docs: min ~2 kB, ~48 kB recommended for widget-heavy UIs) [4] + draw buffer ≥ 1,032 B [2] |
| Flash overhead | already in the measured baseline | library + selected fonts from a large catalog [6] | estimate ≥150–250 KB, not built (docs figure: > 180 kB recommended) [4] |
| Fonts | bitmap fonts compiled in | extensive built-in selection, page-buffer friendly [6] | converter toolchain; built-in Montserrat family |
| Fit for 4 static gauge pages | excellent — direct control, zero extra deps | good, marginal benefit over the current stack | poor ROI — no touch, no animation, no widget interaction needed |
| Risk on no-PSRAM ESP32 | none (stack lineage serial-validated on bench hardware; this build is sim/build-level only) | none | low technically; adds hand-written porting surface (flush/transpose/rounding) and heap pressure for zero feature gain |

## Verdict

**Feasible: likely, unmeasured. Recommended: no — stay on Adafruit_GFX +
Adafruit_SSD1306 for QUOLED v1.**

LVGL v9 plausibly runs on this hardware in I1 mode within the budget envelope
(≈1 KB direct-mode buffer, estimated ≥150–250 KB flash against ≈1.9 MB free), but
the estimate is unmeasured and runtime heap after WiFi is unverified. QUOLED's UI is
two fixed pages of gauges updated once per poll: no touch input, no scrolling, no
animation, no widget interaction. Retained-mode rendering would add a hand-written
porting surface, a larger flash image, and heap pressure for **zero user-visible
gain**, while the current immediate-mode path is already sim-proven at 18.0% static
RAM / 37.7% flash. U8g2 likewise offers no advantage over the existing Adafruit
stack here (its page-buffer mode saves well under 1 KB versus the framebuffer we
already carry at runtime).

**Re-evaluate LVGL only if** QUOLED grows an interactive UI (menus, touch/encoder
navigation, animated transitions, rich themes) — at that point the I1/direct-mode
recipe above (with the vtiled transpose) is the starting architecture.

**Falsifiers that would flip this memo** (from the red-team pass):
- a measured LVGL v9 I1 spike build exceeding the 3 MB app partition or leaving
  < ~60 KB runtime heap after WiFi connect → "feasible" flips to no;
- LVGL 9.x partial-mode I1 rendering proven unusable on 1-bit panels → feasibility
  collapses to direct-mode-only, strengthening "not recommended";
- encoder/touch/menu requirements entering scope → the zero-ROI argument dissolves;
- the Adafruit_GFX/SSD1306 stack breaking or going unmaintained → migration
  pressure toward U8g2 or LVGL.

## Sources

1. LVGL forum — "LVGL Memory usage" (ESP32 RAM budget discussion): https://forum.lvgl.io/t/lvgl-memory-usage/22858
2. LVGL docs — Color Format / Monochrome Displays (I1, buffer math `(h×v/8)+8`, vtiled conversion, Nx8 rounding): https://lvgl.io/docs/open/9.3/details/main-modules/display/color_format
3. LVGL docs — Display interface, color formats: https://lvgl.io/docs/open/9.2/porting/display
4. LVGL docs — Requirements (minimal RAM/flash/stack figures): https://lvgl.io/docs/open/introduction/requirements
5. Espressif — ESP LVGL Adapter (buffer modes, no-PSRAM stripe guidance; ESP-IDF-scoped): https://docs.espressif.com/projects/esp-iot-solution/en/latest/display/tools/esp_lvgl_adapter.html
6. U8g2 FAQ (full vs page buffer modes, constructor naming): https://github.com/olikraus/u8g2/blob/master/doc/faq.txt
7. U8g2 wiki — constructor/setup reference (buffer modes F/1/2): https://github.com/olikraus/u8g2/wiki/u8g2setupcpp

URLs 1–6 were fetched live on 2026-12-26 and their quoted passages verified against
the fetched text; URL 7's existence was verified by HTTP 200 on the same date.

## Red-team disposition (verification overlay)

An independent deep-review pass (produced by an independent deep-review worker, exit code 0,
full output archived with the run log) returned **AGREE-WITH-CHANGES** with 13
findings and 8 required edits. All 8 were applied in this revision: author line
anonymized; framebuffer/runtime-heap correction; "feasible" downgraded to
likely-unmeasured with the footprint labelled estimate-not-built; I1 vtiled/rounder
caveat added; RAM headroom reframed as static-only with a `ESP.getFreeHeap()`
measurement TODO; baseline regenerated from a fresh `pio run` with the size report
archived; source [5] flagged ESP-IDF-scoped with an Arduino friction paragraph;
U8g2 byte figures re-cited/labelled derived. Its citation audit passed verbatim on
sources 1–5. Disagreements surfaced and resolved are kept here as provenance, not
noise. Publication of this memo remains owner-gated.