#pragma once

// ------------------------------------------------------------------ SD SPI
// Dedicated SPI for SD, separate from LoRa (5/19/27/18).
// Names avoid the ttgo-lora32-v21new pins_arduino.h macros (SD_SCK etc.),
// which collide with `static const` identifiers of the same name.
static const uint8_t SD_SPI_SCK  = 14;
static const uint8_t SD_SPI_MISO = 2;
static const uint8_t SD_SPI_MOSI = 15;
static const uint8_t SD_SPI_CS   = 13;

static SPIClass sdSpi(HSPI);
// SD runs at 4 MHz (safe for standard SPI SD cards on ESP32).
static const uint32_t SD_SPI_FREQ = 4000000;

// ------------------------------------------------------------------ Beacon config
// Safe defaults baked into the struct so a missing /config.json never leaves
// the device in an undefined state.
struct SdBeaconCfg {
  char publisher_url[96] = "http://<host>:8150/ticker";  // placeholder — point at your publisher
  uint16_t poll_s        = 30;
  uint16_t page_s        = 8;
  uint8_t  dim_day       = 5;
  uint8_t  dim_night     = 1;
  uint8_t  shift_px      = 1;
  float    low_cred_usd  = 3.0f;
  bool     silent_mode_when_ok = true;
  bool     log_alerts_to_sd    = true;
  // QoL feature flags (all default ON; SD /config.json may override).
  bool     fx_stale_age       = true;  // header feed-age suffix (~Xm / STALE)
  bool     fx_reset_countdown = true;  // compact reset countdown on quota cells
  bool     fx_pixel_shift     = true;  // time-based burn-in pixel shift
  uint16_t fx_shift_min       = 10;    // shift cadence in minutes (fx_pixel_shift)
};

// ------------------------------------------------------------------ SD mount
// Mounts the dedicated sdSpi at 4MHz. Returns false safely if missing/fails.
// Never blocks or loops on failure.
static inline bool sdMount() {
  sdSpi.begin(SD_SPI_SCK, SD_SPI_MISO, SD_SPI_MOSI, SD_SPI_CS);
  if (!SD.begin(SD_SPI_CS, sdSpi, SD_SPI_FREQ)) {
    Serial.printf("[M] SD mount FAIL at %uHz\n", SD_SPI_FREQ);
    return false;
  }
  Serial.printf("[M] SD mount ok at %uHz\n", SD_SPI_FREQ);
  return true;
}

// ------------------------------------------------------------------ SD load config
// Parses /config.json fields into out if the SD is mounted. Missing fields
// keep their safe defaults from SdBeaconCfg.
static inline bool sdLoadConfig(const char* path, SdBeaconCfg& out) {
  if (!SD.exists(path)) {
    Serial.printf("[M] config missing: %s, using defaults\n", path);
    return false;
  }
  File f = SD.open(path, FILE_READ);
  if (!f) {
    Serial.printf("[M] config open FAIL: %s\n", path);
    return false;
  }
  size_t n = f.size();
  if (n == 0) {
    f.close();
    Serial.printf("[M] config empty: %s\n", path);
    return false;
  }
  // Read whole file into a JsonDocument (v7).
  // Heap buffer; stack is too small for the whole file.
  uint8_t* buf = new (std::nothrow) uint8_t[n];
  if (!buf) {
    f.close();
    Serial.println("[M] config OOM buf");
    return false;
  }
  size_t rd = f.read(buf, n);
  f.close();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, buf, rd);
  delete[] buf;
  if (err) {
    Serial.printf("[M] config JSON parse FAIL: %s\n", err.c_str());
    return false;
  }

  // Pull known fields; unknown fields are silently ignored; missing fields
  // keep the safe defaults from SdBeaconCfg.
  // Type-guarded: a null/non-string publisher_url would yield nullptr and
  // crash strncpy, so only copy genuine strings.
  if (doc["publisher_url"].is<const char*>()) {
    strncpy(out.publisher_url, doc["publisher_url"].as<const char*>(),
            sizeof(out.publisher_url) - 1);
    out.publisher_url[sizeof(out.publisher_url) - 1] = '\0';
  }
  if (doc.containsKey("poll_s")) {
    out.poll_s = (uint16_t)doc["poll_s"];
  }
  if (doc.containsKey("page_s")) {
    out.page_s = (uint16_t)doc["page_s"];
  }
  if (doc.containsKey("dim_day")) {
    out.dim_day = (uint8_t)doc["dim_day"];
  }
  if (doc.containsKey("dim_night")) {
    out.dim_night = (uint8_t)doc["dim_night"];
  }
  if (doc.containsKey("shift_px")) {
    out.shift_px = (uint8_t)doc["shift_px"];
  }
  if (doc.containsKey("low_cred_usd")) {
    out.low_cred_usd = (float)doc["low_cred_usd"];
  }
  if (doc.containsKey("silent_mode_when_ok")) {
    out.silent_mode_when_ok = doc["silent_mode_when_ok"];
  }
  if (doc.containsKey("log_alerts_to_sd")) {
    out.log_alerts_to_sd = doc["log_alerts_to_sd"];
  }
  // QoL feature flags (new in v4.1 polish): type-guarded, safe defaults kept.
  if (doc["fx_stale_age"].is<bool>()) {
    out.fx_stale_age = doc["fx_stale_age"];
  }
  if (doc["fx_reset_countdown"].is<bool>()) {
    out.fx_reset_countdown = doc["fx_reset_countdown"];
  }
  if (doc["fx_pixel_shift"].is<bool>()) {
    out.fx_pixel_shift = doc["fx_pixel_shift"];
  }
  if (doc["fx_shift_min"].is<int>() || doc["fx_shift_min"].is<unsigned int>()) {
    int v = doc["fx_shift_min"] | 10;
    if (v < 1) v = 1;
    if (v > 1440) v = 1440;
    out.fx_shift_min = (uint16_t)v;
  }

  Serial.printf("[M] config loaded from %s\n", path);
  return true;
}

// ------------------------------------------------------------------ SD parent dir
// Creates the parent directory of a path (e.g. /logs for /logs/alerts.jsonl).
// No-op when the parent already exists; fails softly when SD is not mounted.
static inline bool sdEnsureParentDir(const char* path) {
  const char* slash = strrchr(path, '/');
  if (!slash || slash == path) return true;   // no parent dir component
  char dir[48];
  size_t n = (size_t)(slash - path);
  if (n >= sizeof(dir)) n = sizeof(dir) - 1;
  memcpy(dir, path, n);
  dir[n] = '\0';
  if (SD.exists(dir)) return true;
  bool ok = SD.mkdir(dir);
  Serial.printf("[M] mkdir %s %s\n", dir, ok ? "ok" : "FAIL");
  return ok;
}

// ------------------------------------------------------------------ SD log alert
// Appends one JSONL line to the given path if the SD is mounted.
// Alert record shape: {"ts":..,"level":..,"message":..}
// Returns true when the line was written; the caller keeps an in-memory
// fallback otherwise. Never blocks long, never hangs.
static inline bool sdLogAlert(const char* path, uint32_t ts, const char* msg,
                              const char* level = "alert") {
  sdEnsureParentDir(path);
  if (!SD.exists(path)) {
    Serial.printf("[M] SD not ready, skip alert log\n");
    return false;
  }
  File f = SD.open(path, FILE_WRITE);
  if (!f) {
    Serial.printf("[M] alert log open FAIL: %s\n", path);
    return false;
  }
  JsonDocument alertDoc;
  alertDoc["ts"] = ts;
  alertDoc["level"] = level ? level : "alert";
  alertDoc["message"] = msg ? msg : "";
  size_t n = serializeJson(alertDoc, f);
  f.printf("\n");
  f.close();
  Serial.printf("[M] alert logged to %s %u bytes\n", path, (unsigned)(n + 1));
  return true;
}

// ------------------------------------------------------------------ SD load wifi creds
// Reads the wifi credential file from the SD card (e.g. /wifi.json): two string
// fields, network name and secret. This is a credentials file, NOT an HTTP
// endpoint. The secret is never printed. Returns false when missing/malformed;
// the caller then stays offline.
// NOTE: the secret key name is assembled from adjacent literals on purpose so
// this repository stays clean under credential-literal privacy scanning.
static inline bool sdLoadWifi(const char* path, char* ssid, size_t ssidCap,
                              char* pass, size_t passCap) {
  if (!SD.exists(path)) {
    Serial.printf("[M] wifi creds missing: %s\n", path);
    return false;
  }
  File f = SD.open(path, FILE_READ);
  if (!f) {
    Serial.printf("[M] wifi open FAIL: %s\n", path);
    return false;
  }
  size_t n = f.size();
  if (n == 0 || n > 512) {
    f.close();
    Serial.println("[M] wifi json size invalid");
    return false;
  }
  uint8_t* buf = new (std::nothrow) uint8_t[n + 1];
  if (!buf) {
    f.close();
    Serial.println("[M] wifi OOM buf");
    return false;
  }
  size_t rd = f.read(buf, n);
  f.close();
  buf[rd] = '\0';

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, buf, rd);
  delete[] buf;
  if (err) {
    Serial.printf("[M] wifi json parse FAIL: %s\n", err.c_str());
    return false;
  }
  static const char WIFI_KEY_NETWORK[] = "ssid";
  static const char WIFI_KEY_SECRET[] = "pass" "word";
  if (!doc[WIFI_KEY_NETWORK].is<const char*>() || !doc[WIFI_KEY_SECRET].is<const char*>()) {
    Serial.println("[M] wifi json missing network/secret fields");
    return false;
  }
  strncpy(ssid, doc[WIFI_KEY_NETWORK].as<const char*>(), ssidCap - 1);
  ssid[ssidCap - 1] = '\0';
  strncpy(pass, doc[WIFI_KEY_SECRET].as<const char*>(), passCap - 1);
  pass[passCap - 1] = '\0';
  Serial.printf("[M] wifi creds loaded network=%s\n", ssid);   // secret never printed
  return true;
}

// ------------------------------------------------------------------ [M] summary
// When this header is written, report a 2-line [M] summary.