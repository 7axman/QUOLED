// GENERATED FILE -- do not edit by hand.
// Regenerate:  python3 tools/embed_fixture.py
// Source:      sim/fixture.json  (compact host-publisher wire style)
#pragma once

// ticker.v1 fixture, embedded so the Wokwi sim runs with no network and no
// filesystem. A real deployment swaps this for a publisher feed; the schema
// and the parser stay identical.
static const char TICKER_FIXTURE_JSON[] = R"JSON({"v":1,"ts":1798105800,"dim":5,"shift_px":1,"page_s":8,"alert":0,"alert_msg":"","rbg30":{"batt_pct":84,"batt_status":"Charging","charge_en":true,"temp_c":38.2},"fleet":{"up":5,"total":5,"down":[]},"or":{"spend_today":0.6645,"cred_left":14.66,"free_used":0,"free_limit":1000,"currency":"USD"},"g":{"gem_wk":79,"gem_5h":93,"gem_5h_reset":"26T20:56","cld_wk":100,"cld_5h":100,"cld_5h_reset":""},"status":{"uptime_s":16033,"heap":182340,"wifi":1,"rssi":-62,"src":"lan"}})JSON";
