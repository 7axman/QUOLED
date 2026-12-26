# QUOLED diagrams

Rendered natively by GitHub/GitLab from the fenced Mermaid blocks below (and kept
as standalone `.mmd` sources for tooling).

## Data flow: host collector → OLED

```mermaid
flowchart LR
    subgraph HOST["Host (always-on machine)"]
        COL["collectors<br/>API quota / spend / fleet probes"]
        PUB["ticker publisher<br/>HTTP JSON endpoint"]
        COL --> PUB
    end
    subgraph T3["LilyGO T3 LoRa32 (ESP32-PICO-D4)"]
        POLL["poller<br/>HTTP GET every poll_s"]
        PARSE["parser<br/>ticker.v1 schema, clamped fields"]
        FRAME["frame state<br/>last-good timestamp"]
        DRAW["immediate-mode renderer<br/>Adafruit_GFX + SSD1306"]
        SD["optional: SD config<br/>+ alert JSONL log"]
        POLL --> PARSE --> FRAME --> DRAW
        SD -.-> POLL
        SD -.-> DRAW
    end
    PUB -- "ticker.v1 JSON over LAN" --> POLL
```

Wire style: compact flat JSON (`ticker.v1`), epoch `ts`, safe-default fallbacks for
every missing field so an old publisher never breaks a new firmware.

## Page cycle & burn-in state machine

```mermaid
stateDiagram-v2
    [*] --> PageOR: boot (fixture or first frame)
    PageOR --> PageQuotas: after page_s dwell
    PageQuotas --> PageOR: after page_s dwell
    PageOR --> PageOR: time-based pixel shift tick (fx_shift_min)
    PageQuotas --> PageQuotas: time-based pixel shift tick (fx_shift_min)
    note right of PageOR
        Every page change AND every shift tick
        advances the global phase -> whole UI
        translates by shift_px (anti-burn-in).
    end note
    note right of PageQuotas
        Header shows feed age suffix when the
        last good frame ages past 2x poll_s
        ("~Xm"), and STALE past the stale
        threshold. Countdown cells keep ticking
        on frame ts + elapsed age.
    end note
```

Alerts ride on top of the cycle independently: `alert=1` switches the quota page
header to `ALERT / QUOTAS`, prints `!ALERT` in the footer, blinks the GPIO LED at
4 Hz, and logs to SD `/logs/alerts.jsonl` (in-memory ring fallback when SD absent).