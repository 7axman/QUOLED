// Dim T3 OLED Fleet & Quota Ticker
// Target: LilyGO T3 LoRa32 V2.1.6 (PlatformIO board ttgo-lora32-v21,
//         variant ttgo-lora32-v21new), ESP32-PICO-D4, 4 MB flash, no PSRAM.
//
// SIM-FIRST: proven in the Wokwi simulator. Hardware flashing is a separate,
// explicitly gated decision.
//
// Consumes ticker.v1 JSON (compact separators, flat keys, epoch "ts")
// in the host publisher's wire style.
// The embedded fixture keeps the Wokwi sim deterministic and offline.
//
// v4 (2026-12-24): alert JSONL to SD /logs/alerts.jsonl with a 100-entry
// in-memory ring fallback, Wi-Fi creds from SD /wifi.json, and HTTP polling
// of the publisher feed (HTTPClient) to keep the ticker live. Every step
// degrades gracefully: no SD -> fixture only, no creds -> offline, poll fail
// -> keep the last good frame.

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <HTTPClient.h>
// sd_config.h depends on these (SPIClass / SD / File); keep the order.
#include <SPI.h>
#include <SD.h>
#include <new>   // std::nothrow for the config buffer

#include "fixture_default.h"
#include "sd_config.h"

#ifdef QUOLED_DEMO
// SIM-ONLY demo path (-DQUOLED_DEMO=1): render the bundled sanitized demo frame
// (docs/demo/ticker.demo.json via tools/embed_demo.py) for screenshot generation.
// Wi-Fi and publisher polling stay disabled in this mode. Production builds must
// NOT define this flag; the default build parses the offline fixture exactly as
// before.
#include "demo_frame.h"
#endif

// ------------------------------------------------------------------ pins
static const uint8_t PIN_OLED_SDA = 21;
static const uint8_t PIN_OLED_SCL = 22;
static const uint8_t PIN_OLED_RST = 16;
static const uint8_t PIN_LED      = 25;

static const uint8_t SCREEN_W = 128;
static const uint8_t SCREEN_H = 64;
static const uint8_t OLED_ADDR = 0x3C;

// dim level 1..8 maps onto the SSD1306 contrast register 0x00..0xFF.
static const uint8_t DIM_MIN = 1;
static const uint8_t DIM_MAX = 8;
static const uint8_t CONTRAST_FLOOR = 24;

// burn-in shift cycles through 0..shift_px inclusive on every page change.
static const uint8_t SHIFT_MAX = 2;

static const uint8_t PAGE_COUNT = 2;

// ------------------------------------------------------------------ state
struct TickerState {
  uint32_t ts        = 0;
  uint8_t  dim       = 5;
  uint8_t  shift_px  = 1;
  uint16_t page_s    = 8;
  uint8_t  alert     = 0;
  char     alert_msg[24] = "";

  int      rgb30_batt_pct = -1;
  char     rgb30_status[16]  = "?";
  bool     rgb30_charge_en   = false;
  float    rgb30_temp_c      = 0.0f;

  int      fleet_up    = 0;
  int      fleet_total = 0;
  char     fleet_down[4][12];
  int      fleet_down_n = 0;

  float    or_spend      = 0.0f;
  float    or_cred_left  = -1.0f;
  int      or_free_used  = 0;
  int      or_free_limit = 1000;
  char     or_currency[8] = "USD";

  // Additive Google/Opus quota block ("g" in ticker.v1; -1 = unknown sentinel).
  int      g_gem_wk = -1;
  int      g_gem_5h = -1;
  char     g_gem_5h_reset[24] = "";   // holds full ISO Z stamps (was 12: truncated)
  int      g_cld_wk = -1;
  int      g_cld_5h = -1;
  char     g_cld_5h_reset[24] = "";   // holds full ISO Z stamps (was 12: truncated)

  uint32_t st_uptime_s = 0;
  uint32_t st_heap     = 0;
  int      st_wifi     = 0;
  int      st_rssi     = 0;
  char     st_src[12]  = "?";

  bool valid = false;
};

static Adafruit_SSD1306 display(SCREEN_W, SCREEN_H, &Wire, PIN_OLED_RST);
static TickerState g_state;

static uint8_t  g_shift_phase = 0;   // burn-in phase, advances per page change
static uint8_t  g_shift_x     = 0;   // current pixel offset applied to all draws
static uint8_t  g_page        = 0;
static uint32_t g_page_started = 0;
static bool     g_led_on      = false;
static uint32_t g_led_next    = 0;

// ------------------------------------------------------------------ v4 runtime
// SD / Wi-Fi / publisher-poll state. Everything degrades gracefully:
// no SD -> fixture only, no creds -> offline, poll fail -> keep last frame.
static const char ALERT_LOG_PATH[] = "/logs/alerts.jsonl";

static SdBeaconCfg g_cfg;                  // live config; safe defaults until SD load
static bool     g_sd_ready = false;
static uint32_t g_sd_recheck_at = 0;       // last SD re-mount attempt (millis)

static char     g_wifi_ssid[33] = "";
static char     g_wifi_pass[65] = "";
static bool     g_wifi_started = false;
static bool     g_wifi_ready   = false;
static uint32_t g_wifi_last_try = 0;

static uint32_t g_last_poll = 0;           // 0 = never polled (poll once online ASAP)
static uint32_t g_last_good_ms = 0;        // millis() of the last applied good frame
static uint32_t g_fx_shift_at  = 0;        // next time-based burn-in shift (millis)

// In-memory alert fallback ring: max 100 entries, oldest overwritten.
struct AlertRec { uint32_t ts; char level[8]; char msg[40]; };
static AlertRec g_alert_ring[100];
static uint8_t  g_ring_n = 0;
static uint8_t  g_ring_w = 0;
static uint8_t  g_prev_alert = 0;
static char     g_prev_msg[24] = "";
static bool     g_low_cred_flag = false;

// All x coordinates go through sx() so the burn-in shift moves the whole page.
static inline int sx(int x) { return x + g_shift_x; }

// ------------------------------------------------------------------ helpers
static void copyStr(char* dst, size_t dstLen, const char* src) {
  if (!dst || dstLen == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  strncpy(dst, src, dstLen - 1);
  dst[dstLen - 1] = '\0';
}

static int clampInt(int v, int lo, int hi, int fallback) {
  if (v < lo || v > hi) return fallback;
  return v;
}

// ------------------------------------------------------------------ parser
// Accepts the compact host-publisher shape. Unknown or missing fields fall back
// to safe defaults rather than failing the whole frame.
static bool parseTicker(const char* text, TickerState& s) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, text);
  if (err) {
    Serial.printf("[M] parse error: %s\n", err.c_str());
    return false;
  }

  int version = doc["v"] | 0;
  if (version != TICKER_SCHEMA_VERSION) {
    Serial.printf("[M] schema version mismatch: got %d want %d\n",
                  version, (int)TICKER_SCHEMA_VERSION);
    return false;
  }

  s.ts       = doc["ts"] | 0;
  s.dim      = (uint8_t)clampInt(doc["dim"] | 5, DIM_MIN, DIM_MAX, 5);
  s.shift_px = (uint8_t)clampInt(doc["shift_px"] | 1, 0, SHIFT_MAX, 1);
  s.page_s   = (uint16_t)clampInt(doc["page_s"] | 8, 1, 3600, 8);
  s.alert    = (uint8_t)clampInt(doc["alert"] | 0, 0, 255, 0);
  copyStr(s.alert_msg, sizeof(s.alert_msg), doc["alert_msg"]);

  s.rgb30_batt_pct = clampInt(doc["rgb30"]["batt_pct"] | -1, -1, 100, -1);
  copyStr(s.rgb30_status, sizeof(s.rgb30_status), doc["rgb30"]["batt_status"]);
  s.rgb30_charge_en = doc["rgb30"]["charge_en"] | false;
  s.rgb30_temp_c    = doc["rgb30"]["temp_c"] | 0.0f;

  s.fleet_up    = clampInt(doc["fleet"]["up"] | 0, 0, 9999, 0);
  s.fleet_total = clampInt(doc["fleet"]["total"] | 0, 0, 9999, 0);
  s.fleet_down_n = 0;
  JsonArray down = doc["fleet"]["down"].as<JsonArray>();
  if (down) {
    for (JsonVariant v : down) {
      if (s.fleet_down_n >= (int)(sizeof(s.fleet_down) / sizeof(s.fleet_down[0]))) break;
      copyStr(s.fleet_down[s.fleet_down_n++], 12, v.as<const char*>());
    }
  }

  s.or_spend      = doc["or"]["spend_today"] | 0.0f;
  s.or_cred_left  = doc["or"]["cred_left"].is<float>() || doc["or"]["cred_left"].is<int>()
                      ? (float)(doc["or"]["cred_left"].as<float>())
                      : -1.0f;
  s.or_free_used  = clampInt(doc["or"]["free_used"] | 0, 0, 100000, 0);
  s.or_free_limit = clampInt(doc["or"]["free_limit"] | 1000, 1, 100000, 1000);
  copyStr(s.or_currency, sizeof(s.or_currency), doc["or"]["currency"]);

  s.g_gem_wk = clampInt(doc["g"]["gem_wk"] | -1, -1, 100, -1);
  s.g_gem_5h = clampInt(doc["g"]["gem_5h"] | -1, -1, 100, -1);
  copyStr(s.g_gem_5h_reset, sizeof(s.g_gem_5h_reset), doc["g"]["gem_5h_reset"]);
  s.g_cld_wk = clampInt(doc["g"]["cld_wk"] | -1, -1, 100, -1);
  s.g_cld_5h = clampInt(doc["g"]["cld_5h"] | -1, -1, 100, -1);
  copyStr(s.g_cld_5h_reset, sizeof(s.g_cld_5h_reset), doc["g"]["cld_5h_reset"]);

  s.st_uptime_s = doc["status"]["uptime_s"] | 0;
  s.st_heap     = doc["status"]["heap"] | 0;
  s.st_wifi     = clampInt(doc["status"]["wifi"] | 0, 0, 1, 0);
  s.st_rssi     = clampInt(doc["status"]["rssi"] | 0, -200, 0, 0);
  copyStr(s.st_src, sizeof(s.st_src), doc["status"]["src"]);

  s.valid = true;
  return true;
}

// ------------------------------------------------------------------ display
// SSD1306 2.5.x keeps `contrast` protected, so drive the 0x81 register
// directly through the public command hook.
static void setContrast(uint8_t value) {
  display.ssd1306_command(SSD1306_SETCONTRAST);
  display.ssd1306_command(value);
}

static uint8_t contrastForDim(uint8_t dim) {
  uint8_t d = clampInt(dim, DIM_MIN, DIM_MAX, DIM_MIN);
  // 1 -> CONTRAST_FLOOR (dimmest), 8 -> 255 (full).
  uint16_t span = 255 - CONTRAST_FLOOR;
  return (uint8_t)(CONTRAST_FLOOR + ((uint16_t)(d - DIM_MIN) * span) / (DIM_MAX - DIM_MIN));
}

static void applyShift() {
  // shift_px=1 -> phases 0,1 ; shift_px=2 -> phases 0,1,2
  uint8_t span = g_state.shift_px + 1;
  if (span < 2) span = 2;
  g_shift_x = g_shift_phase % span;
}

static void fmtUptime(uint32_t s, char* out, size_t n) {
  uint32_t h = s / 3600;
  uint32_t m = (s % 3600) / 60;
  snprintf(out, n, "%luh%02um", (unsigned long)h, (unsigned int)m);
}

// Feed-age suffix, right-aligned in the header: hidden while fresh, "~Xm"
// past 2x the poll interval, "STALE" past 15 minutes. Skipped when it would
// collide with a long title. Flag: cfg.fx_stale_age (default on).
static void drawHeaderAge() {
  if (!g_cfg.fx_stale_age || g_last_good_ms == 0) return;
  uint32_t age_s = (millis() - g_last_good_ms) / 1000;
  uint32_t warn_s = (uint32_t)g_cfg.poll_s * 2;
  char buf[12];
  const char* s;
  if (age_s >= 900) {
    s = "STALE";
  } else if (age_s >= warn_s) {
    uint32_t m = age_s / 60;
    if (m < 60) snprintf(buf, sizeof(buf), "~%um", (unsigned)m);
    else        snprintf(buf, sizeof(buf), "~%uh%02um", (unsigned)(m / 60), (unsigned)(m % 60));
    s = buf;
  } else {
    return;
  }
  int x = SCREEN_W - 2 - (int)strlen(s) * 6;   // text size 1 = 6 px/char
  if (x < 82) return;                          // would collide with the title
  display.setCursor(sx(x), 0);
  display.print(s);
}

static void drawFrameHeader(const char* title) {
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(sx(0), 0);
  display.print(title);
  drawHeaderAge();
  display.drawFastHLine(sx(0), 10, SCREEN_W - g_shift_x, SSD1306_WHITE);
}

static void drawFooter() {
  display.setTextSize(1);
  if (g_state.alert) {
    // "!ALERT" is 6*6=36px; keep it inside the panel even at max shift.
    display.setCursor(sx(SCREEN_W - 40), SCREEN_H - 8);
    display.print("!ALERT");
  }
}

static void drawPageOr() {
  // BD fix v4.2.2: collision-free page 1 — the title carries the "today"
  // context ("OR TODAY"), the spend figure stands alone, and the credit
  // column reads "left" above the figure. Title stays <= 8 chars so the
  // header age suffix (~Xm / STALE) always fits to its right.
  drawFrameHeader("OR TODAY");
  display.setTextSize(2);
  display.setCursor(sx(0), 15);
  display.printf("$%.2f", g_state.or_spend);
  display.setTextSize(1);
  if (g_state.or_cred_left >= 0.0f) {
    char crbuf[16];
    snprintf(crbuf, sizeof crbuf, "$%.2f", g_state.or_cred_left);
    display.setCursor(sx(SCREEN_W - 2 - 4 * 6), 15);                  // "left"
    display.print("left");
    display.setCursor(sx(SCREEN_W - 2 - (int)strlen(crbuf) * 6), 24); // "$11.49"
    display.print(crbuf);
  }

  // OR Free daily request bar: free_used / free_limit
  int16_t pct = (int16_t)(((int32_t)g_state.or_free_used * 100) / g_state.or_free_limit);
  pct = clampInt(pct, 0, 100, 0);
  uint16_t barW = SCREEN_W - 8 - g_shift_x;
  display.drawRect(sx(4), 35, barW, 8, SSD1306_WHITE);
  uint16_t fill = (uint16_t)((uint32_t)(barW - 2) * pct / 100);
  if (fill) display.fillRect(sx(5), 36, fill, 6, SSD1306_WHITE);

  // Explicit integer request counter above footer.
  display.setCursor(sx(0), 46);
  display.printf("Free %d/%d", g_state.or_free_used, g_state.or_free_limit);
  drawFooter();
}

// Compact countdown to the next UTC occurrence of a reset stamp such as
// "26T20:56" or "2026-12-26T20:56:33Z". Anchored to the newest frame's epoch
// ts (frames arrive every poll_s, so drift stays within one poll interval).
// Returns false when the stamp cannot be parsed; the caller falls back.
static bool fmtResetCountdown(const char* stamp, char* out, size_t n) {
  const char* p = nullptr;
  for (const char* q = stamp; *q; ++q) {
    if (*q == 'T' || *q == ' ') { p = q + 1; break; }
  }
  if (!p) p = stamp;
  int hh = 0, mm = 0;
  if (sscanf(p, "%d:%d", &hh, &mm) != 2) return false;
  if (hh > 23 || mm > 59) return false;
  // Keep the countdown ticking while the feed is stale: advance the frame
  // epoch by the time elapsed since the last good frame.
  uint32_t age_s = g_last_good_ms ? (millis() - g_last_good_ms) / 1000 : 0;
  uint32_t now_sod = (g_state.ts + age_s) % 86400;         // seconds into UTC day
  uint32_t target  = (uint32_t)hh * 3600 + (uint32_t)mm * 60;
  uint32_t delta   = (target + 86400 - now_sod) % 86400;   // next occurrence
  if (delta == 0) delta = 86400;                           // exact instant -> tomorrow
  if (delta >= 3600)    snprintf(out, n, "%uh%02um", (unsigned)(delta / 3600), (unsigned)((delta % 3600) / 60));
  else if (delta >= 60) snprintf(out, n, "%um", (unsigned)(delta / 60));
  else                  snprintf(out, n, "<1m");
  return true;
}

static void drawQuotaCell(int x, int y, const char* label, int pct, const char* resetShort) {
  // Cell footprint: 59x20 px with a VERTICAL gauge bar on the left
  // (deliberately orthogonal to Page 1's single horizontal bar for anti-burn-in).
  const int barX = sx(x + 1);
  const int barY = y + 1;
  const int barW = 7;
  const int barH = 18;
  display.drawRect(barX, barY, barW, barH, SSD1306_WHITE);
  if (pct >= 0) {
    int p = clampInt(pct, 0, 100, 0);
    int fillH = (p * (barH - 2)) / 100;
    if (fillH > 0) {
      display.fillRect(barX + 1, barY + barH - 1 - fillH, barW - 2, fillH, SSD1306_WHITE);
    }
  }
  display.setTextSize(1);
  display.setCursor(sx(x + 11), y + 1);
  display.print(label);
  if (resetShort && resetShort[0]) {
    display.setCursor(sx(x + 28), y + 1);
    char cd[8];
    if (g_cfg.fx_reset_countdown && fmtResetCountdown(resetShort, cd, sizeof(cd))) {
      display.print(cd);                     // compact: "4h12" / "37m"
    } else {
      // Fallback: micro HH:MM hint from the raw stamp.
      const char* t = strchr(resetShort, 'T');
      if (!t) t = strchr(resetShort, ' ');
      display.printf("%.5s", t ? t + 1 : resetShort);
    }
  }
  display.setCursor(sx(x + 11), y + 11);
  if (pct >= 0) display.printf("%3d%%", pct);
  else          display.print(" -- ");
}

static void drawPageQuotas() {
  drawFrameHeader(g_state.alert ? "ALERT / QUOTAS" : "QUOTAS");
  // 2x2 grid of vertical gauges + thin crosshairs (orthogonal to Page 1).
  drawQuotaCell(2,  12, "G7", g_state.g_gem_wk, "");
  drawQuotaCell(66, 12, "G5", g_state.g_gem_5h, g_state.g_gem_5h_reset);
  drawQuotaCell(2,  34, "O7", g_state.g_cld_wk, "");
  drawQuotaCell(66, 34, "O5", g_state.g_cld_5h, g_state.g_cld_5h_reset);
  display.drawFastVLine(sx(63), 12, 41, SSD1306_WHITE);
  display.drawFastHLine(sx(2),  32, 122, SSD1306_WHITE);
  drawFooter();
}

static void renderPage() {
  display.clearDisplay();
  switch (g_page) {
    case 0: drawPageOr();     break;
    default: drawPageQuotas(); break;
  }
  display.display();
}

// ------------------------------------------------------------------ LED
static void updateLed() {
  if (!g_state.alert) {
    if (g_led_on) { digitalWrite(PIN_LED, LOW); g_led_on = false; }
    return;
  }
  uint32_t now = millis();
  if ((int32_t)(now - g_led_next) >= 0) {
    g_led_on = !g_led_on;
    digitalWrite(PIN_LED, g_led_on ? HIGH : LOW);
    g_led_next = now + 125;  // 4 Hz blink
  }
}

// ------------------------------------------------------------------ alerts (v4)
static void ringAppend(uint32_t ts, const char* level, const char* msg) {
  AlertRec& r = g_alert_ring[g_ring_w];
  r.ts = ts;
  copyStr(r.level, sizeof(r.level), level);
  copyStr(r.msg, sizeof(r.msg), msg);
  g_ring_w = (uint8_t)((g_ring_w + 1) % 100);
  if (g_ring_n < 100) g_ring_n++;
}

// One alert: JSONL to SD when mounted, in-memory ring otherwise. Never blocks.
static void fireAlert(uint32_t ts, const char* level, const char* msg) {
  Serial.printf("[M] alert(%s): %s\n", level, msg);
  bool logged = false;
  if (g_sd_ready) logged = sdLogAlert(ALERT_LOG_PATH, ts, msg, level);
  if (!logged) ringAppend(ts, level, msg);
  Serial.flush();
}

// Dump ring-buffered alerts once the SD is back.
static void flushAlertRing() {
  if (!g_sd_ready || g_ring_n == 0) return;
  for (uint8_t i = 0; i < g_ring_n; i++) {
    if (!sdLogAlert(ALERT_LOG_PATH, g_alert_ring[i].ts,
                    g_alert_ring[i].msg, g_alert_ring[i].level)) break;
  }
  g_ring_n = 0;
  g_ring_w = 0;
  Serial.println("[M] alert ring flushed to SD");
  Serial.flush();
}

// Rising edge / message change of the frame alert field.
static void checkAlertEdge() {
  if (g_state.alert &&
      (g_prev_alert == 0 || strcmp(g_state.alert_msg, g_prev_msg) != 0)) {
    fireAlert(g_state.ts, "alert",
              g_state.alert_msg[0] ? g_state.alert_msg : "alert");
  }
  g_prev_alert = g_state.alert;
  copyStr(g_prev_msg, sizeof(g_prev_msg), g_state.alert_msg);
}

// Low-credit threshold crossing (cfg.low_cred_usd).
static void checkLowCredit() {
  bool low = (g_state.or_cred_left >= 0.0f && g_state.or_cred_left < g_cfg.low_cred_usd);
  if (low && !g_low_cred_flag) {
    g_low_cred_flag = true;
    char msg[40];
    snprintf(msg, sizeof(msg), "low credit $%.2f", g_state.or_cred_left);
    fireAlert(g_state.ts, "warning", msg);
  } else if (!low) {
    g_low_cred_flag = false;
  }
}

// ------------------------------------------------------------------ wifi (v4)
static void startWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(g_wifi_ssid, g_wifi_pass);   // credential never printed
  g_wifi_started = true;
  g_wifi_last_try = millis();
  Serial.printf("[M] wifi begin network=%s\n", g_wifi_ssid);
  Serial.flush();
}

static void wifiTick(uint32_t now) {
  if (!g_wifi_started) return;
  if (WiFi.status() == WL_CONNECTED) {
    if (!g_wifi_ready) {
      g_wifi_ready = true;
      Serial.printf("[M] wifi connected rssi=%d\n", WiFi.RSSI());
      Serial.flush();
    }
    return;
  }
  g_wifi_ready = false;
  if ((uint32_t)(now - g_wifi_last_try) >= 30000UL) {
    g_wifi_last_try = now;
    WiFi.disconnect();
    WiFi.begin(g_wifi_ssid, g_wifi_pass);
    Serial.println("[M] wifi retry");
    Serial.flush();
  }
}

// ------------------------------------------------------------------ publisher poll (v4)
// Adopt a parsed live frame (same clamp rules as the fixture path) and
// re-render immediately so updates are visible.
static void applyFrame(const TickerState& f) {
  uint8_t old_dim = g_state.dim;
  g_state = f;
  g_last_good_ms = millis();               // QoL: feed-age baseline for stale indicator
  if (g_state.dim != old_dim) setContrast(contrastForDim(g_state.dim));
  applyShift();
  renderPage();
  checkAlertEdge();
  checkLowCredit();
  Serial.printf("[M] frame ts=%lu dim=%u alert=%u or=$%.2f cr=%.2f fleet=%d/%d\n",
                (unsigned long)g_state.ts, g_state.dim, g_state.alert,
                g_state.or_spend, g_state.or_cred_left,
                g_state.fleet_up, g_state.fleet_total);
  Serial.flush();
}

static void pollPublisher(uint32_t now) {
  g_last_poll = now;
  HTTPClient http;
  http.setConnectTimeout(4000);   // ms
  http.setTimeout(5000);          // ms, TCP read
  if (!http.begin(String(g_cfg.publisher_url))) {
    Serial.println("[M] poll: url begin FAIL");
    return;
  }
  int code = http.GET();
  if (code == HTTP_CODE_OK) {
    String payload = http.getString();
    TickerState fresh;
    if (parseTicker(payload.c_str(), fresh)) applyFrame(fresh);
    else Serial.println("[M] poll: frame parse FAIL");
  } else {
    Serial.printf("[M] poll: HTTP %d\n", code);
  }
  http.end();
}

// ------------------------------------------------------------------ SD re-mount (v4)
// Slow 60s re-check while SD was absent at boot: on success reload config,
// pick up wifi creds, and flush ring-buffered alerts.
static void sdRecheck(uint32_t now) {
  if (g_sd_ready) return;
  if ((uint32_t)(now - g_sd_recheck_at) < 60000UL) return;
  g_sd_recheck_at = now;
  if (!sdMount()) return;
  g_sd_ready = true;
  Serial.println("[M] sd re-mounted, reloading");
  Serial.flush();
  if (sdLoadConfig("/config.json", g_cfg)) {
    g_state.page_s   = (uint16_t)clampInt((int)g_cfg.page_s, 1, 3600, g_state.page_s);
    g_state.dim      = (uint8_t)clampInt((int)g_cfg.dim_day, DIM_MIN, DIM_MAX, g_state.dim);
    g_state.shift_px = (uint8_t)clampInt((int)g_cfg.shift_px, 0, SHIFT_MAX, g_state.shift_px);
    setContrast(contrastForDim(g_state.dim));
    applyShift();
    renderPage();
    if (g_cfg.fx_pixel_shift && g_cfg.fx_shift_min > 0) {
      g_fx_shift_at = millis() + (uint32_t)g_cfg.fx_shift_min * 60000UL;
    }
  }
  if (!g_wifi_started &&
      sdLoadWifi("/wifi.json", g_wifi_ssid, sizeof(g_wifi_ssid),
                 g_wifi_pass, sizeof(g_wifi_pass))) {
    startWifi();
  }
  flushAlertRing();
}

// ------------------------------------------------------------------ setup
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("[M] t3-oled-ticker boot (sim-first)");

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
  Serial.println("[M] step1: led ok"); Serial.flush();

  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  Wire.setTimeOut(100);
  Wire.setClock(100000);
  Serial.println("[M] step2: wire ok (100kHz, 100ms timeout)"); Serial.flush();

  // Probe I2C before SSD1306 init so a missing/different address never trips WDT.
  Wire.beginTransmission(OLED_ADDR);
  uint8_t i2c_rc = Wire.endTransmission();
  Serial.printf("[M] step3: i2c probe 0x%02X rc=%u\n", OLED_ADDR, i2c_rc); Serial.flush();
  if (i2c_rc != 0) {
    Serial.print("[M] i2c scan:");
    for (uint8_t a = 0x08; a < 0x78; a++) {
      Wire.beginTransmission(a);
      if (Wire.endTransmission() == 0) Serial.printf(" 0x%02X", a);
    }
    Serial.println(); Serial.flush();
  }

  // Pass reset=false so we don't toggle a mismatched RST GPIO on V1.6.1/V2.1 variants.
  if (i2c_rc != 0 || !display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, false, false)) {
    Serial.println("[M] SSD1306 init FAILED/skipped (continuing without WDT hang)");
  } else {
    Serial.printf("[M] SSD1306 ok addr=0x%02X sda=%d scl=%d\n",
                  OLED_ADDR, PIN_OLED_SDA, PIN_OLED_SCL);
  }
  Serial.flush();

  // ---- SD beacon config (optional hardware): graceful no-SD fallback ----
  // Never blocks, never trips the WDT; failure simply keeps fixture defaults.
  bool sdReady = false;
  // g_cfg carries the safe defaults baked in by sd_config.h.
  if (sdMount()) {
    sdReady = true;
    g_sd_ready = true;
    if (sdLoadConfig("/config.json", g_cfg)) {
      Serial.printf("[M] step4: sd ok, config applied\n");
    } else {
      Serial.println("[M] step4: sd ok, using default config");
    }
  } else {
    Serial.println("[M] step4: sd absent/fail, continuing on defaults");
  }
  Serial.flush();

  display.clearDisplay();
  display.display();

#ifdef QUOLED_DEMO
  const char* boot_frame = QUOLED_DEMO_JSON;
#else
  const char* boot_frame = TICKER_FIXTURE_JSON;
#endif
  if (!parseTicker(boot_frame, g_state)) {
    Serial.println("[M] fixture rejected, rendering defaults");
    g_state.valid = true;
    g_state.dim = DIM_MIN + 4;
    g_state.shift_px = 1;
    g_state.page_s = 6;
  } else {
    Serial.printf("[M] fixture ok ts=%lu dim=%u shift=%u page_s=%u alert=%u\n",
                  (unsigned long)g_state.ts, g_state.dim, g_state.shift_px,
                  g_state.page_s, g_state.alert);
  }

  // SD config wins over fixture where present (still clamped to safe ranges).
  if (sdReady) {
    g_state.page_s   = (uint16_t)clampInt((int)g_cfg.page_s, 1, 3600, g_state.page_s);
    g_state.dim      = (uint8_t)clampInt((int)g_cfg.dim_day, DIM_MIN, DIM_MAX, g_state.dim);
    g_state.shift_px = (uint8_t)clampInt((int)g_cfg.shift_px, 0, SHIFT_MAX, g_state.shift_px);
    Serial.printf("[M] cfg applied page_s=%u dim=%u shift_px=%u\n",
                  g_state.page_s, g_state.dim, g_state.shift_px);
    Serial.flush();
  }

  setContrast(contrastForDim(g_state.dim));
  Serial.printf("[M] contrast=%u for dim=%u\n",
                (unsigned)contrastForDim(g_state.dim), (unsigned)g_state.dim);

  applyShift();
  g_page_started = millis();
  g_last_good_ms = millis();   // boot frame counts as the first good frame
  if (g_cfg.fx_pixel_shift && g_cfg.fx_shift_min > 0) {
    g_fx_shift_at = millis() + (uint32_t)g_cfg.fx_shift_min * 60000UL;
  }
  renderPage();
  Serial.printf("[M] page=%u shift_x=%u\n", g_page, g_shift_x);

  checkAlertEdge();
  checkLowCredit();

  // ---- Wi-Fi creds from SD /wifi.json (optional): stay offline when absent ----
#ifdef QUOLED_DEMO
  Serial.println("[M] demo mode: wifi/poll disabled by build flag");
#else
  if (sdReady &&
      sdLoadWifi("/wifi.json", g_wifi_ssid, sizeof(g_wifi_ssid),
                 g_wifi_pass, sizeof(g_wifi_pass))) {
    startWifi();
  } else {
    Serial.println("[M] wifi: no creds (SD /wifi.json), staying offline");
  }
#endif
  Serial.flush();
}

// ------------------------------------------------------------------ loop
void loop() {
  updateLed();

  uint32_t now = millis();
  uint32_t dwell_ms = (uint32_t)g_state.page_s * 1000UL;
  if (dwell_ms == 0) dwell_ms = 1000;

  if ((uint32_t)(now - g_page_started) >= dwell_ms) {
    g_page_started = now;
    g_page = (uint8_t)((g_page + 1) % PAGE_COUNT);
    g_shift_phase++;          // move the page to fight OLED burn-in
    applyShift();
    renderPage();
    Serial.printf("[M] page=%u shift_x=%u\n", g_page, g_shift_x);
  }

  // QoL: time-based burn-in shift, independent of page changes.
  // Flags: cfg.fx_pixel_shift (default on), cadence cfg.fx_shift_min minutes.
  if (g_cfg.fx_pixel_shift && g_cfg.fx_shift_min > 0) {
    uint32_t iv = (uint32_t)g_cfg.fx_shift_min * 60000UL;
    if ((int32_t)(now - g_fx_shift_at) >= 0) {
      g_fx_shift_at = now + iv;
      g_shift_phase++;
      applyShift();
      renderPage();
      Serial.printf("[M] fx shift phase=%u shift_x=%u\n",
                    (unsigned)g_shift_phase, (unsigned)g_shift_x);
    }
  }

  // v4: wifi keep-alive, publisher poll, slow SD re-mount check.
  wifiTick(now);
  if (g_wifi_ready) {
    uint32_t poll_ms = (uint32_t)g_cfg.poll_s * 1000UL;
    if (poll_ms == 0) poll_ms = 30000UL;
    if (g_last_poll == 0 || (uint32_t)(now - g_last_poll) >= poll_ms) {
      pollPublisher(now);
    }
  }
  sdRecheck(now);

  delay(5);
}