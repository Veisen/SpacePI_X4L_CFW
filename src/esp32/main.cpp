#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <Update.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_wifi.h>
#include <math.h>
#include "localization.h"

extern const uint8_t mcu_fw_start[] asm("_binary_mcu_fw_bin_start");
extern const uint8_t mcu_fw_end[]   asm("_binary_mcu_fw_bin_end");

static const char *EXPECTED_MCU_VER  = "X4L-1.4.20";

enum DrySource : uint8_t {
    DRY_SRC_PRESET = 0u,
    DRY_SRC_MANUAL = 1u,
    DRY_SRC_PRINT  = 2u
};
static bool        g_mcu_ver_checked = false;
static bool        g_mcu_flashing    = false;
static bool        g_hitemp_synced   = false;
static bool        g_standby         = false;
static bool        g_standby_synced  = false;
static bool        g_lcd_language_synced = false;
static bool        g_lcd_unit_synced = false;
static bool        g_rhcfg_synced    = false;
static uint32_t    g_last_ver_ms     = 0;

static bool flash_embedded_mcu_fw();

/* ==================== VÝCHOZÍ KONFIGURACE (FALLBACK) ==================== */
static const char *DEFAULT_HOSTNAME = "filament-dryer";
static const char *DEFAULT_OTA_PASS = "dryer_ota";
static const char *AP_SSID          = "Filament-Dryer-Setup";
static const char *AP_PASS          = ""; /* prázdné = otevřené AP pro wizard */

static constexpr int      PIN_UART_RX        = 20;  /* -> GD32 PB6 (TX) */
static constexpr int      PIN_UART_TX        = 21;  /* -> GD32 PB7 (RX) */
static constexpr int      PIN_BOOT_BTN       = 9;   /* GPIO9 na Super Mini = reset cfg */
static constexpr uint32_t UART_BAUD          = 115200;

static constexpr uint32_t PING_INTERVAL_MS   = 1500;
static constexpr uint32_t STAT_INTERVAL_MS   = 1000;
static constexpr uint32_t GD32_OFFLINE_MS    = 4500;
static constexpr uint32_t WIFI_CONNECT_MS    = 15000;
static constexpr uint32_t MQTT_PUB_MS        = 5000;
static constexpr uint32_t TTL_REFRESH_STEP_S = 30;
static constexpr uint32_t GD32_LEASE_TTL_S   = 120;
static const char        *UPDATE_REPO_API    = "https://api.github.com/repos/Veisen/SpacePI_X4L_CFW/releases/latest";
static const char        *UPDATE_RELEASES_URL = "https://github.com/Veisen/SpacePI_X4L_CFW/releases/latest";
static const char        *UPDATE_ASSET_NAME  = "spacepi_x4l_esp32_ota.bin";
static constexpr uint32_t UPDATE_CHECK_INITIAL_MS  = 30000u;
static constexpr uint32_t UPDATE_CHECK_INTERVAL_MS = 12u * 3600u * 1000u;
static constexpr float    RH_FINISH_DEFAULT_PCT = 20.0f;
static constexpr float    RH_FINISH_MIN_PCT     = 5.0f;
static constexpr float    RH_FINISH_MAX_PCT     = 60.0f;
static constexpr float    SENSOR_TEMP_CAL_LIMIT_C = 5.0f;
static constexpr float    SENSOR_RH_CAL_LIMIT_PCT = 15.0f;
static constexpr uint8_t  PRESET_MAX_COUNT = 12u;
static constexpr uint8_t  PRESET_DEFAULT_COUNT = 4u;
static constexpr size_t   PRESET_LABEL_MAX = 6u;

struct DeviceConfig {
    String   wifi_ssid;
    String   wifi_pass;
    String   hostname;
    String   ota_pass;
    String   mqtt_host;
    uint16_t mqtt_port;
    String   mqtt_user;
    String   mqtt_pass;
    String   mqtt_base;
    String   language;
    bool     fahrenheit;
    bool     hi_temp;
    uint32_t rh_pause_s;
    float    rh_hyst_pct;
    uint32_t rh_resume_s;
};

/* ==================== STAV ==================== */
Preferences    prefs;
HardwareSerial DryerSerial(1);
WebServer      server(80);
DNSServer      dnsServer;
WiFiClient     wifiClient;
PubSubClient   mqtt(wifiClient);

static DeviceConfig g_cfg;
static bool         g_ap_active       = false;
static bool         g_sta_connecting  = false;
static bool         g_net_started     = false;
static bool         g_mqtt_configured = false;
static uint32_t     g_sta_start_ms    = 0;
static uint32_t     g_last_wifi_ms    = 0;

struct ZoneStat {
    float    temp_c    = 0.0f;
    float    rh_pct    = 0.0f;
    float    target_c  = 0.0f;
    uint32_t ttl_s     = 0;
    uint32_t cycle_duration_s = 0;
    uint32_t cycle_remaining_s = 0;
    uint32_t rh_stable_s = 0;
    uint32_t rh_extension_remaining_s = 0;
    float    rh_target_pct = RH_FINISH_DEFAULT_PCT;
    uint8_t  cycle_phase = 0;
    uint8_t  cycle_source = 0;
    bool     continuous = false;
    bool     ptc_on    = false;
    bool     fan_on    = false;
    bool     rh_valid   = false;
    bool     rh_finish_enabled = false;
    bool     cycle_reporting = false;
    uint8_t  fault     = 0;
    int      ntc_decic = -32768;
};

struct RunPlan {
    bool     active       = false;
    float    target_c     = 0.0f;
    bool     fan_on       = true;
    uint32_t remaining_s  = 0;
    uint32_t last_push_ms = 0;
    uint32_t start_grace_until_ms = 0;
    float    rh_target_pct = RH_FINISH_DEFAULT_PCT;
    bool     rh_finish_enabled = false;
    bool     gd32_managed = false;
};

struct AutoDry {
    bool     enabled           = false;
    bool     running           = false;
    float    rh_start          = 25.0f;
    float    target_c          = 60.0f;
    uint32_t max_mins          = 180;
    uint32_t high_since_ms     = 0;
    uint32_t started_ms        = 0;
    uint32_t cooldown_until_ms = 0;
};

struct SensorCalibration {
    float temp_offset_c = 0.0f;
    float rh_offset_pct = 0.0f;
};

struct PresetConfig {
    char label[PRESET_LABEL_MAX + 1u] = {};
    float target_c = 50.0f;
    uint32_t duration_s = 14400u;
    bool rh_finish_enabled = false;
    float rh_target_pct = RH_FINISH_DEFAULT_PCT;
    bool keep_dry = false;
};

static ZoneStat g_z[2];
static RunPlan  g_plan[2];
static AutoDry  g_auto[2];
static SensorCalibration g_sensor_cal[2];
static PresetConfig g_presets[PRESET_MAX_COUNT];
static uint8_t  g_preset_count = PRESET_DEFAULT_COUNT;
static bool     g_sensor_cal_synced = false;
static bool     g_preset_synced = false;
static uint8_t  g_preset_sync_idx = 0u;
static uint32_t g_last_sync_ms = 0u;
static bool     g_link_ok    = false;
static bool     g_has_stat   = false;
static uint32_t g_last_rx_ms = 0;

static uint32_t g_last_ping_ms = 0;
static uint32_t g_last_stat_ms = 0;
static uint32_t g_last_1s_ms   = 0;
static uint32_t g_last_mqtt_ms = 0;
static uint32_t g_last_pub_ms  = 0;
static bool     g_pub_dirty    = false;
static bool     g_presets_dirty = true;

static constexpr uint16_t HIST_CAP = 180u;            /* 180 * 4 min = 12 h */
static constexpr uint32_t HIST_INTERVAL_MS = 240000u; /* 4 min */
struct HistSample {
    int16_t temp_dC;
    uint8_t rh_pct;
    uint8_t phase;
};
static HistSample g_hist[2][HIST_CAP];
static uint16_t   g_hist_head = 0u;
static uint16_t   g_hist_count = 0u;
static uint32_t   g_hist_last_ms = 0u;
static bool       g_hist_started = false;
static bool       g_evt_init[2] = { false, false };
static uint8_t    g_evt_prev_phase[2] = { 0u, 0u };
static uint8_t    g_evt_prev_fault[2] = { 0u, 0u };

struct UpdateInfo {
    bool     checked     = false;
    bool     available   = false;
    String   latest_ver;
    String   release_url;
    String   asset_url;
    String   error;
    uint32_t last_check_ms = 0;
    bool     scheduled   = false;
};

static UpdateInfo g_update;
static bool       g_ota_ok    = false;
static size_t     g_ota_bytes = 0u;
static String     g_ota_err;

static char   g_rx_line[256];
static size_t g_rx_pos = 0;
static bool sensor_cal_valid(float temp_offset_c, float rh_offset_pct);
static bool preset_config_valid(const PresetConfig &preset);

static bool language_supported(const String &language) {
    return language == "cs" || language == "en" || language == "de" ||
           language == "pl" || language == "sk" || language == "ru" ||
           language == "fr" || language == "es";
}

static float max_target_c() {
    return g_cfg.hi_temp ? 90.0f : 70.0f;
}

static void reset_presets_to_defaults() {
    for (uint8_t i = 0u; i < PRESET_MAX_COUNT; i++) {
        snprintf(g_presets[i].label, sizeof(g_presets[i].label), "P%u",
                 (unsigned int)(i + 1u));
        g_presets[i].target_c = 50.0f;
        g_presets[i].duration_s = 14400u;
        g_presets[i].rh_finish_enabled = false;
        g_presets[i].rh_target_pct = RH_FINISH_DEFAULT_PCT;
    }

    strlcpy(g_presets[0].label, "PLA", sizeof(g_presets[0].label));
    g_presets[0].target_c = 50.0f;
    strlcpy(g_presets[1].label, "TPU", sizeof(g_presets[1].label));
    g_presets[1].target_c = 60.0f;
    g_presets[1].duration_s = 21600u;
    strlcpy(g_presets[2].label, "PETG", sizeof(g_presets[2].label));
    g_presets[2].target_c = 65.0f;
    g_presets[2].duration_s = 21600u;
    strlcpy(g_presets[3].label, "PC", sizeof(g_presets[3].label));
    g_presets[3].target_c = 70.0f;
    g_presets[3].duration_s = 28800u;
    g_preset_count = PRESET_DEFAULT_COUNT;
}

static bool preset_label_valid(const char *label) {
    size_t len = strlen(label);
    if (len == 0u || len > PRESET_LABEL_MAX) return false;
    for (size_t i = 0u; i < len; i++) {
        char c = label[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
    }
    return true;
}

static bool preset_config_valid(const PresetConfig &preset) {
    return preset_label_valid(preset.label) && isfinite(preset.target_c) &&
           preset.target_c >= 35.0f && preset.target_c <= 90.0f &&
           preset.duration_s >= 1800u && preset.duration_s <= 86400u &&
           isfinite(preset.rh_target_pct) &&
           (!preset.rh_finish_enabled ||
            (preset.rh_target_pct >= RH_FINISH_MIN_PCT &&
             preset.rh_target_pct <= RH_FINISH_MAX_PCT));
}

/* ==================== NVS KONFIGURACE ==================== */
static void load_config() {
    prefs.begin("dryer_cfg", true);
    g_cfg.wifi_ssid = prefs.getString("ssid", "");
    g_cfg.wifi_pass = prefs.getString("pass", "");
    g_cfg.hostname  = prefs.getString("host", DEFAULT_HOSTNAME);
    g_cfg.ota_pass  = prefs.getString("ota", DEFAULT_OTA_PASS);
    g_cfg.mqtt_host = prefs.getString("mq_host", "");
    g_cfg.mqtt_port = (uint16_t)prefs.getUInt("mq_port", 1883u);
    g_cfg.mqtt_user = prefs.getString("mq_user", "");
    g_cfg.mqtt_pass = prefs.getString("mq_pass", "");
    g_cfg.mqtt_base = prefs.getString("mq_base", "dryer");
    g_cfg.language   = prefs.getString("lang", "cs");
    g_cfg.fahrenheit = prefs.getBool("unit_f", false);
    g_cfg.hi_temp   = prefs.getBool("hi_temp", false);
    g_cfg.rh_pause_s  = prefs.getUInt("rh_ps", 300u);
    g_cfg.rh_hyst_pct = prefs.getFloat("rh_hy", 5.0f);
    g_cfg.rh_resume_s = prefs.getUInt("rh_rs", 30u);
    prefs.end();

    if (g_cfg.rh_pause_s < 30u || g_cfg.rh_pause_s > 3600u) g_cfg.rh_pause_s = 300u;
    if (!isfinite(g_cfg.rh_hyst_pct) || g_cfg.rh_hyst_pct < 1.0f || g_cfg.rh_hyst_pct > 20.0f) {
        g_cfg.rh_hyst_pct = 5.0f;
    }
    if (g_cfg.rh_resume_s < 10u || g_cfg.rh_resume_s > 600u) g_cfg.rh_resume_s = 30u;

    if (g_cfg.hostname.length() == 0) g_cfg.hostname = DEFAULT_HOSTNAME;
    if (g_cfg.mqtt_base.length() == 0) g_cfg.mqtt_base = "dryer";
    if (g_cfg.mqtt_port == 0) g_cfg.mqtt_port = 1883u;
    if (!language_supported(g_cfg.language)) {
        Serial.println("[LANG] Invalid saved language; using Czech");
        g_cfg.language = "cs";
    }
}

static void save_config(const DeviceConfig &c) {
    prefs.begin("dryer_cfg", false);
    prefs.putString("ssid", c.wifi_ssid);
    prefs.putString("pass", c.wifi_pass);
    prefs.putString("host", c.hostname);
    prefs.putString("ota", c.ota_pass);
    prefs.putString("mq_host", c.mqtt_host);
    prefs.putUInt("mq_port", c.mqtt_port);
    prefs.putString("mq_user", c.mqtt_user);
    prefs.putString("mq_pass", c.mqtt_pass);
    prefs.putString("mq_base", c.mqtt_base);
    prefs.putString("lang", c.language);
    prefs.putBool("unit_f", c.fahrenheit);
    prefs.putBool("hi_temp", c.hi_temp);
    prefs.end();
}

static bool save_language_config(const String &language) {
    if (!prefs.begin("dryer_cfg", false)) return false;
    size_t written = prefs.putString("lang", language);
    prefs.end();
    return written != 0u;
}

static bool save_temperature_unit_config(bool fahrenheit) {
    if (!prefs.begin("dryer_cfg", false)) return false;
    size_t written = prefs.putBool("unit_f", fahrenheit);
    prefs.end();
    return written != 0u;
}

static void clear_wifi_config() {
    prefs.begin("dryer_cfg", false);
    prefs.remove("ssid");
    prefs.remove("pass");
    prefs.end();
    g_cfg.wifi_ssid = "";
    g_cfg.wifi_pass = "";
}

static void save_auto_cfg() {
    prefs.begin("dryer_auto", false);
    for (uint8_t i = 0; i < 2u; i++) {
        char k[12];
        snprintf(k, sizeof(k), "en%u", i); prefs.putBool(k, g_auto[i].enabled);
        snprintf(k, sizeof(k), "rh%u", i); prefs.putFloat(k, g_auto[i].rh_start);
        snprintf(k, sizeof(k), "tc%u", i); prefs.putFloat(k, g_auto[i].target_c);
        snprintf(k, sizeof(k), "mm%u", i); prefs.putUInt(k, g_auto[i].max_mins);
    }
    prefs.end();
}

static void load_auto_cfg() {
    prefs.begin("dryer_auto", true);
    for (uint8_t i = 0; i < 2u; i++) {
        char k[12];
        snprintf(k, sizeof(k), "en%u", i); g_auto[i].enabled  = prefs.getBool(k, false);
        snprintf(k, sizeof(k), "rh%u", i); g_auto[i].rh_start = prefs.getFloat(k, 25.0f);
        snprintf(k, sizeof(k), "tc%u", i); g_auto[i].target_c = prefs.getFloat(k, 60.0f);
        snprintf(k, sizeof(k), "mm%u", i); g_auto[i].max_mins = prefs.getUInt(k, 180u);
    }
    prefs.end();
}

static bool save_sensor_cal_cfg() {
    if (!prefs.begin("dryer_cal", false)) return false;
    bool ok = true;
    for (uint8_t i = 0; i < 2u; i++) {
        char k[12];
        snprintf(k, sizeof(k), "tc%u", i);
        if (prefs.putFloat(k, g_sensor_cal[i].temp_offset_c) != sizeof(float)) ok = false;
        snprintf(k, sizeof(k), "rh%u", i);
        if (prefs.putFloat(k, g_sensor_cal[i].rh_offset_pct) != sizeof(float)) ok = false;
    }
    prefs.end();
    return ok;
}

static void load_sensor_cal_cfg() {
    if (!prefs.begin("dryer_cal", true)) {
        Serial.println("[CAL] Could not open calibration storage; using zero offsets");
        g_sensor_cal[0] = SensorCalibration{};
        g_sensor_cal[1] = SensorCalibration{};
        return;
    }
    for (uint8_t i = 0; i < 2u; i++) {
        char k[12];
        snprintf(k, sizeof(k), "tc%u", i);
        g_sensor_cal[i].temp_offset_c = prefs.getFloat(k, 0.0f);
        snprintf(k, sizeof(k), "rh%u", i);
        g_sensor_cal[i].rh_offset_pct = prefs.getFloat(k, 0.0f);
    }
    prefs.end();
    for (uint8_t i = 0u; i < 2u; i++) {
        if (!sensor_cal_valid(g_sensor_cal[i].temp_offset_c,
                              g_sensor_cal[i].rh_offset_pct)) {
            Serial.printf("[CAL] Invalid saved calibration for zone %u; using zero offsets\n",
                          (unsigned int)i);
            g_sensor_cal[i] = SensorCalibration{};
        }
    }
}

static bool save_preset_cfg(uint8_t index, bool save_count) {
    if (index >= PRESET_MAX_COUNT) return false;
    if (!prefs.begin("dryer_presets", false)) return false;
    char key[12];
    bool ok = true;
    snprintf(key, sizeof(key), "n%u", index);
    if (prefs.putString(key, g_presets[index].label) == 0u) ok = false;
    snprintf(key, sizeof(key), "t%u", index);
    if (prefs.putFloat(key, g_presets[index].target_c) == 0u) ok = false;
    snprintf(key, sizeof(key), "s%u", index);
    if (prefs.putUInt(key, g_presets[index].duration_s) == 0u) ok = false;
    snprintf(key, sizeof(key), "rh%u", index);
    if (prefs.putBool(key, g_presets[index].rh_finish_enabled) == 0u) ok = false;
    snprintf(key, sizeof(key), "rt%u", index);
    if (prefs.putFloat(key, g_presets[index].rh_target_pct) == 0u) ok = false;
    snprintf(key, sizeof(key), "kd%u", index);
    if (prefs.putBool(key, g_presets[index].keep_dry) == 0u) ok = false;
    if (save_count && prefs.putUInt("count", g_preset_count) == 0u) ok = false;
    prefs.end();
    return ok;
}

static bool save_preset_count_cfg(uint8_t count) {
    if (!prefs.begin("dryer_presets", false)) return false;
    bool ok = prefs.putUInt("count", count) != 0u;
    prefs.end();
    return ok;
}

static void load_preset_cfg() {
    reset_presets_to_defaults();
    if (!prefs.begin("dryer_presets", true)) {
        Serial.println("[PRESET] Could not open preset storage; using four defaults");
        return;
    }
    uint32_t count = prefs.getUInt("count", PRESET_DEFAULT_COUNT);
    if (count > 0u && count <= PRESET_MAX_COUNT) {
        g_preset_count = (uint8_t)count;
    } else {
        Serial.println("[PRESET] Invalid saved count; using four defaults");
    }

    for (uint8_t i = 0u; i < PRESET_MAX_COUNT; i++) {
        PresetConfig fallback = g_presets[i];
        char key[12];
        snprintf(key, sizeof(key), "n%u", i);
        String label = prefs.getString(key, fallback.label);
        strlcpy(g_presets[i].label, label.c_str(), sizeof(g_presets[i].label));
        snprintf(key, sizeof(key), "t%u", i);
        g_presets[i].target_c = prefs.getFloat(key, fallback.target_c);
        snprintf(key, sizeof(key), "s%u", i);
        g_presets[i].duration_s = prefs.getUInt(key, fallback.duration_s);
        snprintf(key, sizeof(key), "rh%u", i);
        g_presets[i].rh_finish_enabled = prefs.getBool(key, fallback.rh_finish_enabled);
        snprintf(key, sizeof(key), "rt%u", i);
        g_presets[i].rh_target_pct = prefs.getFloat(key, fallback.rh_target_pct);
        snprintf(key, sizeof(key), "kd%u", i);
        g_presets[i].keep_dry = prefs.getBool(key, fallback.keep_dry);
        if (!preset_config_valid(g_presets[i])) {
            Serial.printf("[PRESET] Invalid saved profile %u; using its default\n",
                          (unsigned int)(i + 1u));
            g_presets[i] = fallback;
        }
    }
    prefs.end();
}

static bool set_preset_config(uint8_t index, const char *label, float target_c,
                              uint32_t duration_s, bool rh_finish_enabled,
                              float rh_target_pct, bool keep_dry = false) {
    if (index >= PRESET_MAX_COUNT || label == nullptr || !isfinite(target_c) ||
        target_c < 35.0f || target_c > max_target_c() ||
        duration_s < 1800u || duration_s > 86400u ||
        !isfinite(rh_target_pct) ||
        (rh_finish_enabled &&
         (rh_target_pct < RH_FINISH_MIN_PCT || rh_target_pct > RH_FINISH_MAX_PCT))) {
        return false;
    }

    size_t label_len = strlen(label);
    if (label_len == 0u || label_len > PRESET_LABEL_MAX) return false;
    PresetConfig updated = g_presets[index];
    memset(updated.label, 0, sizeof(updated.label));
    for (size_t i = 0u; i < label_len; i++) {
        char c = label[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
        updated.label[i] = c;
    }
    updated.target_c = roundf(target_c * 10.0f) * 0.1f;
    updated.duration_s = duration_s;
    updated.rh_finish_enabled = rh_finish_enabled;
    updated.rh_target_pct = roundf(rh_target_pct * 10.0f) * 0.1f;
    updated.keep_dry = keep_dry;

    PresetConfig previous = g_presets[index];
    uint8_t previous_count = g_preset_count;
    g_presets[index] = updated;
    if (index >= g_preset_count) g_preset_count = (uint8_t)(index + 1u);
    if (!save_preset_cfg(index, index >= previous_count)) {
        g_presets[index] = previous;
        g_preset_count = previous_count;
        return false;
    }
    g_preset_synced = false;
    g_preset_sync_idx = 0u;
    g_presets_dirty = true;
    g_pub_dirty = true;
    return true;
}

static bool set_preset_count(uint8_t count) {
    if (count == 0u || count > PRESET_MAX_COUNT) return false;
    uint8_t previous = g_preset_count;
    g_preset_count = count;
    if (!save_preset_count_cfg(count)) {
        g_preset_count = previous;
        return false;
    }
    g_preset_synced = false;
    g_preset_sync_idx = 0u;
    g_presets_dirty = true;
    g_pub_dirty = true;
    return true;
}

static bool delete_preset_config(uint8_t index) {
    if (g_preset_count <= 1u || index >= g_preset_count) return false;
    PresetConfig backup[PRESET_MAX_COUNT];
    memcpy(backup, g_presets, sizeof(g_presets));
    uint8_t prev_count = g_preset_count;

    for (uint8_t i = index; i + 1u < g_preset_count; i++) {
        g_presets[i] = g_presets[i + 1u];
    }
    g_preset_count--;

    bool ok = true;
    for (uint8_t i = index; i < g_preset_count; i++) {
        if (!save_preset_cfg(i, false)) ok = false;
    }
    if (!save_preset_count_cfg(g_preset_count)) ok = false;
    if (!ok) {
        memcpy(g_presets, backup, sizeof(g_presets));
        g_preset_count = prev_count;
        return false;
    }
    g_preset_synced = false;
    g_preset_sync_idx = 0u;
    g_presets_dirty = true;
    g_pub_dirty = true;
    return true;
}

static bool parse_uint_text(const char *text, uint32_t *value) {
    if (text == nullptr || *text == '\0') return false;
    uint32_t parsed = 0u;
    for (const char *p = text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') return false;
        uint32_t digit = (uint32_t)(*p - '0');
        if (parsed > (UINT32_MAX - digit) / 10u) return false;
        parsed = parsed * 10u + digit;
    }
    *value = parsed;
    return true;
}

/* ==================== WI-FI / AP WIZARD ==================== */
static void start_setup_ap() {
    if (g_ap_active) return;

    WiFi.mode(WIFI_AP_STA);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    if (AP_PASS[0] != '\0') WiFi.softAP(AP_SSID, AP_PASS);
    else                    WiFi.softAP(AP_SSID);

    dnsServer.start(53, "*", WiFi.softAPIP());
    g_ap_active = true;
    Serial.printf("[WIZARD] AP %s @ %s\n", AP_SSID, WiFi.softAPIP().toString().c_str());
}

static void stop_setup_ap_if_connected() {
    if (!g_ap_active || WiFi.status() != WL_CONNECTED) return;
    dnsServer.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    g_ap_active = false;
}

static void begin_sta_connect(uint32_t now_ms) {
    if (g_cfg.wifi_ssid.length() == 0) {
        g_sta_connecting = false;
        start_setup_ap();
        return;
    }

    WiFi.mode(g_ap_active ? WIFI_AP_STA : WIFI_STA);
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    WiFi.setHostname(g_cfg.hostname.c_str());
    WiFi.begin(g_cfg.wifi_ssid.c_str(), g_cfg.wifi_pass.c_str());
    WiFi.setTxPower(WIFI_POWER_8_5dBm);

    g_sta_connecting = true;
    g_sta_start_ms   = now_ms;
    g_last_wifi_ms   = now_ms;
}

static void apply_mqtt_settings() {
    mqtt.disconnect();
    g_mqtt_configured = false;
    if (g_cfg.mqtt_host.length() == 0) return;

    mqtt.setServer(g_cfg.mqtt_host.c_str(), g_cfg.mqtt_port);
    mqtt.setBufferSize(2048);
    g_mqtt_configured = true;
    g_last_mqtt_ms = 0;
}

static void poll_boot_button(uint32_t now_ms) {
    static uint32_t press_start = 0;
    static bool     triggered   = false;

    bool pressed = (digitalRead(PIN_BOOT_BTN) == LOW);
    if (pressed) {
        if (press_start == 0) {
            press_start = now_ms;
            triggered = false;
        } else if (!triggered && (now_ms - press_start) >= 3000u) {
            triggered = true;
            Serial.println("[CFG] BOOT 3s -> reset Wi-Fi & open wizard");
            clear_wifi_config();
            start_setup_ap();
        }
    } else {
        press_start = 0;
        triggered = false;
    }
}

/* ==================== POMOCNÉ FUNKCE ==================== */
static const char *fault_to_str(uint8_t f) {
    switch (f) {
        case 0: return "NONE";
        case 1: return "WATCHDOG";
        case 2: return "TTL_EXPIRED";
        case 3: return "OVERTEMP";
        case 4: return "SENSOR";
        case 5: return "RH_TIMEOUT";
        case 6: return "PREHEAT_TIMEOUT";
        case 7: return "HEATER_NO_RISE";
        case 8: return "HEATER_STUCK_ON";
        default: return "UNKNOWN";
    }
}

static const char *cycle_phase_to_str(uint8_t phase) {
    switch (phase) {
        case 1: return "PREHEAT";
        case 2: return "DRYING";
        case 3: return "RH_FINISH";
        case 4: return "HOLD";
        default: return "IDLE";
    }
}

static const char *cycle_source_to_str(uint8_t source) {
    switch (source) {
        case DRY_SRC_MANUAL: return "MANUAL";
        case DRY_SRC_PRINT:  return "PRINT";
        default:             return "PRESET";
    }
}

static bool gd32_is_online(uint32_t now_ms) {
    return g_has_stat && ((now_ms - g_last_rx_ms) < GD32_OFFLINE_MS);
}

static void gd32_send(const char *cmd) {
    DryerSerial.print(cmd);
    DryerSerial.print('\n');
}

static void sync_lcd_language() {
    String command = "LANG " + g_cfg.language;
    gd32_send(command.c_str());
    g_lcd_language_synced = true;
}

static void sync_lcd_temperature_unit() {
    gd32_send(g_cfg.fahrenheit ? "UNIT F" : "UNIT C");
    g_lcd_unit_synced = true;
}

static bool sensor_cal_valid(float temp_offset_c, float rh_offset_pct) {
    return isfinite(temp_offset_c) && isfinite(rh_offset_pct) &&
           temp_offset_c >= -SENSOR_TEMP_CAL_LIMIT_C &&
           temp_offset_c <= SENSOR_TEMP_CAL_LIMIT_C &&
           rh_offset_pct >= -SENSOR_RH_CAL_LIMIT_PCT &&
           rh_offset_pct <= SENSOR_RH_CAL_LIMIT_PCT;
}

static void gd32_set_sensor_calibration(uint8_t ch) {
    if (ch >= 2u) return;
    char cmd[48];
    snprintf(cmd, sizeof(cmd), "CALZ %u %.1f %.1f",
             (unsigned int)ch, g_sensor_cal[ch].temp_offset_c,
             g_sensor_cal[ch].rh_offset_pct);
    gd32_send(cmd);
}

static void sync_sensor_calibration() {
    gd32_set_sensor_calibration(0u);
    gd32_set_sensor_calibration(1u);
    g_sensor_cal_synced = true;
}

static bool sync_next_preset_step() {
    char cmd[80];
    if (g_preset_sync_idx < g_preset_count) {
        const PresetConfig &preset = g_presets[g_preset_sync_idx];
        snprintf(cmd, sizeof(cmd), "PSET %u %s %.1f %lu %u %.1f %u",
                 (unsigned int)g_preset_sync_idx, preset.label, preset.target_c,
                 (unsigned long)preset.duration_s,
                 preset.rh_finish_enabled ? 1u : 0u, preset.rh_target_pct,
                 preset.keep_dry ? 1u : 0u);
        gd32_send(cmd);
        g_preset_sync_idx++;
        return true;
    }
    snprintf(cmd, sizeof(cmd), "PCNT %u", (unsigned int)g_preset_count);
    gd32_send(cmd);
    g_preset_sync_idx = 0u;
    g_preset_synced = true;
    return true;
}

static bool set_sensor_calibration(uint8_t ch, float temp_offset_c,
                                   float rh_offset_pct) {
    if (ch >= 2u || !sensor_cal_valid(temp_offset_c, rh_offset_pct)) return false;
    temp_offset_c = roundf(temp_offset_c * 10.0f) * 0.1f;
    rh_offset_pct = roundf(rh_offset_pct * 10.0f) * 0.1f;
    SensorCalibration previous = g_sensor_cal[ch];
    g_sensor_cal[ch].temp_offset_c = temp_offset_c;
    g_sensor_cal[ch].rh_offset_pct = rh_offset_pct;
    if (!save_sensor_cal_cfg()) {
        g_sensor_cal[ch] = previous;
        return false;
    }
    g_sensor_cal_synced = false;
    g_pub_dirty = true;
    return true;
}

static void gd32_sync_hitemp() {
    gd32_send(g_cfg.hi_temp ? "HITEMP 1" : "HITEMP 0");
    g_hitemp_synced = true;
}

static void gd32_sync_rhcfg() {
    char cmd[48];
    snprintf(cmd, sizeof(cmd), "RHCFG %lu %.1f %lu",
             (unsigned long)g_cfg.rh_pause_s, g_cfg.rh_hyst_pct,
             (unsigned long)g_cfg.rh_resume_s);
    gd32_send(cmd);
    g_rhcfg_synced = true;
}

static void history_record_if_due(uint32_t now_ms) {
    if (g_hist_started && (now_ms - g_hist_last_ms) < HIST_INTERVAL_MS) return;
    g_hist_started = true;
    g_hist_last_ms = now_ms;
    for (uint8_t i = 0u; i < 2u; i++) {
        int32_t td = (int32_t)roundf(g_z[i].temp_c * 10.0f);
        if (td < -400) td = -400;
        if (td > 1999) td = 1999;
        int32_t rh = (int32_t)roundf(g_z[i].rh_pct);
        if (rh < 0) rh = 0;
        if (rh > 100) rh = 100;
        g_hist[i][g_hist_head].temp_dC = (int16_t)td;
        g_hist[i][g_hist_head].rh_pct  = (uint8_t)rh;
        g_hist[i][g_hist_head].phase   = g_z[i].cycle_phase;
    }
    g_hist_head = (uint16_t)((g_hist_head + 1u) % HIST_CAP);
    if (g_hist_count < HIST_CAP) g_hist_count++;
}

static void mqtt_emit_event(uint8_t ch, const char *event) {
    if (!g_mqtt_configured || !mqtt.connected()) return;
    char body[160];
    snprintf(body, sizeof(body),
             "{\"zone\":\"%s\",\"event\":\"%s\",\"temp_c\":%.1f,\"rh_pct\":%.1f,\"fault\":%u,\"fault_str\":\"%s\"}",
             ch == 0u ? "L" : "R", event, g_z[ch].temp_c, g_z[ch].rh_pct,
             (unsigned int)g_z[ch].fault, fault_to_str(g_z[ch].fault));
    String topic = g_cfg.mqtt_base + "/event";
    mqtt.publish(topic.c_str(), body, false);
}

static void mqtt_check_transitions(uint8_t ch) {
    uint8_t ph = g_z[ch].cycle_phase;
    uint8_t fl = g_z[ch].fault;
    if (!g_evt_init[ch]) {
        g_evt_init[ch] = true;
        g_evt_prev_phase[ch] = ph;
        g_evt_prev_fault[ch] = fl;
        return;
    }
    uint8_t pp = g_evt_prev_phase[ch];
    uint8_t pf = g_evt_prev_fault[ch];
    g_evt_prev_phase[ch] = ph;
    g_evt_prev_fault[ch] = fl;

    if (fl != 0u && fl != pf) {
        mqtt_emit_event(ch, "FAULT");
    } else if (ph == 4u && pp != 4u) {
        mqtt_emit_event(ch, "HOLD_ENTER");
    } else if (pp == 4u && (ph == 1u || ph == 2u)) {
        mqtt_emit_event(ch, "HOLD_RESUME");
    } else if (ph == 0u && pp != 0u && fl == 0u) {
        mqtt_emit_event(ch, "DRY_DONE");
    }
}

static void apply_standby_mode(bool en, bool notify_gd32 = true) {
    bool changed = (g_standby != en);
    g_standby = en;
    if (en) {
        for (uint8_t ch = 0u; ch < 2u; ch++) {
            g_plan[ch].active = false;
            g_plan[ch].target_c = 0.0f;
            g_plan[ch].remaining_s = 0u;
            g_plan[ch].start_grace_until_ms = 0u;
            g_plan[ch].gd32_managed = false;
            g_auto[ch].running = false;
        }
        setCpuFrequencyMhz(80);
        esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    } else {
        setCpuFrequencyMhz(160);
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    }
    if (notify_gd32) {
        gd32_send(en ? "STANDBY 1" : "STANDBY 0");
        g_standby_synced = true;
    } else if (changed) {
        g_standby_synced = true;
    }
    g_pub_dirty = true;
}

static void gd32_push_zone(uint8_t ch, float target_c, uint32_t ttl_s, bool fan_on) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "SETZ %u %.1f %lu %u",
             (unsigned int)ch, target_c, (unsigned long)ttl_s, fan_on ? 1u : 0u);
    gd32_send(cmd);
}

static void gd32_start_cycle(uint8_t ch, float target_c, uint32_t duration_s,
                             bool fan_on, bool rh_finish_enabled, float rh_target_pct,
                             uint8_t source = DRY_SRC_PRESET,
                             bool continuous = false) {
    char cmd[112];
    snprintf(cmd, sizeof(cmd), "RUNZ %u %.1f %lu %u %u %.1f %u %u",
             (unsigned int)ch, target_c, (unsigned long)duration_s,
             fan_on ? 1u : 0u, rh_finish_enabled ? 1u : 0u, rh_target_pct,
             (unsigned int)source, continuous ? 1u : 0u);
    gd32_send(cmd);
}

static void stop_zone(uint8_t ch, bool keep_auto = false) {
    if (ch >= 2u) return;
    g_plan[ch].active       = false;
    g_plan[ch].target_c     = 0.0f;
    g_plan[ch].remaining_s  = 0;
    g_plan[ch].start_grace_until_ms = 0;
    g_plan[ch].gd32_managed = false;
    g_auto[ch].running     = false;
    if (!keep_auto && g_auto[ch].enabled) {
        g_auto[ch].enabled = false;
        save_auto_cfg();
    }
    char cmd[16];
    snprintf(cmd, sizeof(cmd), "STOP %u", (unsigned int)ch);
    gd32_send(cmd);
    g_pub_dirty = true;
}

static void stop_all() {
    bool changed = false;
    for (uint8_t ch = 0; ch < 2u; ch++) {
        g_plan[ch].active      = false;
        g_plan[ch].target_c    = 0.0f;
        g_plan[ch].remaining_s = 0;
        g_plan[ch].start_grace_until_ms = 0;
        g_plan[ch].gd32_managed = false;
        g_auto[ch].running     = false;
        if (g_auto[ch].enabled) {
            g_auto[ch].enabled = false;
            changed = true;
        }
    }
    if (changed) save_auto_cfg();
    gd32_send("STOP");
    g_pub_dirty = true;
}

static void start_zone(uint8_t ch, float target_c, uint32_t duration_s, bool fan_on,
                       bool rh_finish_enabled, float rh_target_pct,
                       uint8_t source = DRY_SRC_PRESET,
                       bool continuous = false) {
    if (ch >= 2u) return;
    if (!isfinite(target_c)) {
        Serial.println("[CMD] Rejected non-finite target");
        return;
    }
    if (rh_finish_enabled &&
        (!isfinite(rh_target_pct) || rh_target_pct < RH_FINISH_MIN_PCT ||
         rh_target_pct > RH_FINISH_MAX_PCT)) {
        Serial.println("[CMD] Rejected invalid RH finish target");
        return;
    }
    if (target_c < 0.0f) target_c = 0.0f;
    float max_t = max_target_c();
    if (target_c > max_t) target_c = max_t;
    if (duration_s == 0 || target_c < 1.0f) {
        stop_zone(ch);
        return;
    }

    if (g_standby) {
        apply_standby_mode(false, false);
    }
    g_plan[ch].active       = true;
    g_plan[ch].target_c     = target_c;
    g_plan[ch].fan_on       = fan_on;
    g_plan[ch].remaining_s  = duration_s;
    g_plan[ch].last_push_ms = millis();
    g_plan[ch].start_grace_until_ms = millis() + 2500u;
    g_plan[ch].rh_finish_enabled = rh_finish_enabled;
    g_plan[ch].rh_target_pct = rh_target_pct;
    g_plan[ch].gd32_managed = true;
    g_z[ch].cycle_source = source;
    g_z[ch].continuous = continuous;

    gd32_start_cycle(ch, g_plan[ch].target_c, duration_s, g_plan[ch].fan_on,
                     rh_finish_enabled, rh_target_pct, source, continuous);
    g_pub_dirty = true;
}

static void auto_dry_tick(uint32_t now_ms) {
    if (!gd32_is_online(now_ms)) return;

    for (uint8_t ch = 0; ch < 2u; ch++) {
        AutoDry &a = g_auto[ch];
        if (!a.enabled) {
            a.high_since_ms = 0;
            continue;
        }

        if (g_z[ch].fault == 3 || g_z[ch].fault == 4 ||
            g_z[ch].fault == 5 || g_z[ch].fault == 6 ||
            g_z[ch].fault == 7 || g_z[ch].fault == 8) {
            a.enabled = false;
            a.running = false;
            save_auto_cfg();
            g_pub_dirty = true;
            continue;
        }

        float rh = g_z[ch].rh_pct;
        if (rh < 1.0f) continue;

        if (a.running) {
            if (!g_plan[ch].active) {
                a.running = false;
                a.cooldown_until_ms = now_ms + 1800000u; /* 30 min cooldown */
                g_pub_dirty = true;
            } else {
                float rh_stop = max(10.0f, a.rh_start - 5.0f);
                if (rh <= rh_stop && (now_ms - a.started_ms) >= 300000u) {
                    stop_zone(ch, true);
                }
            }
            continue;
        }

        if (g_plan[ch].active) continue;
        if (a.cooldown_until_ms != 0 && (int32_t)(now_ms - a.cooldown_until_ms) < 0) continue;

        if (rh >= a.rh_start) {
            if (a.high_since_ms == 0) {
                a.high_since_ms = now_ms;
            } else if ((now_ms - a.high_since_ms) >= 10000u) {
                a.high_since_ms = 0;
                a.running       = true;
                a.started_ms    = now_ms;
                start_zone(ch, a.target_c, a.max_mins * 60u, true,
                           false, RH_FINISH_DEFAULT_PCT);
            }
        } else {
            a.high_since_ms = 0;
        }
    }
}

/* ==================== JSON SERIALIZACE ==================== */
static size_t build_status_json(char *buf, size_t len) {
    uint32_t now = millis();
    bool online = gd32_is_online(now);
    char ntc[2][16];
    int rssi = (WiFi.status() == WL_CONNECTED) ? (int)WiFi.RSSI() : 0;

    for (uint8_t i = 0; i < 2u; i++) {
        if (g_z[i].ntc_decic == -32768) snprintf(ntc[i], sizeof(ntc[i]), "null");
        else                            snprintf(ntc[i], sizeof(ntc[i]), "%.1f", g_z[i].ntc_decic * 0.1f);
    }

    return (size_t)snprintf(
        buf, len,
        "{"
        "\"online\":%s,\"link_ok\":%s,\"ap_mode\":%s,\"standby\":%s,\"hi_temp\":%s,\"max_t\":%.0f,\"wifi_rssi\":%d,\"uptime_s\":%lu,\"language\":\"%s\",\"unit\":\"%s\","
        "\"fw_ver\":\"%s\",\"update_avail\":%s,\"latest_ver\":\"%s\","
        "\"zones\":["
        "{\"id\":0,\"name\":\"L\",\"active\":%s,\"temp_c\":%.1f,\"rh_pct\":%.1f,\"target_c\":%.1f,"
        "\"remaining_s\":%lu,\"gd32_ttl_s\":%lu,\"ptc\":%s,\"fan\":%s,\"fault\":%u,\"fault_str\":\"%s\",\"ntc_c\":%s,"
        "\"phase\":\"%s\",\"source\":\"%s\",\"continuous\":%s,\"rh_finish\":%s,\"rh_target\":%.1f,\"rh_valid\":%s,\"rh_stable_s\":%lu,"
        "\"temp_cal_offset_c\":%.1f,\"rh_cal_offset_pct\":%.1f,"
        "\"auto\":%s,\"auto_rh\":%.0f,\"auto_t\":%.0f},"
        "{\"id\":1,\"name\":\"R\",\"active\":%s,\"temp_c\":%.1f,\"rh_pct\":%.1f,\"target_c\":%.1f,"
        "\"remaining_s\":%lu,\"gd32_ttl_s\":%lu,\"ptc\":%s,\"fan\":%s,\"fault\":%u,\"fault_str\":\"%s\",\"ntc_c\":%s,"
        "\"phase\":\"%s\",\"source\":\"%s\",\"continuous\":%s,\"rh_finish\":%s,\"rh_target\":%.1f,\"rh_valid\":%s,\"rh_stable_s\":%lu,"
        "\"temp_cal_offset_c\":%.1f,\"rh_cal_offset_pct\":%.1f,"
        "\"auto\":%s,\"auto_rh\":%.0f,\"auto_t\":%.0f}"
        "]}",
        online ? "true" : "false", g_link_ok ? "true" : "false",
        g_ap_active ? "true" : "false", g_standby ? "true" : "false", g_cfg.hi_temp ? "true" : "false", max_target_c(),
        rssi, (unsigned long)(now / 1000u), g_cfg.language.c_str(),
        g_cfg.fahrenheit ? "F" : "C",
        EXPECTED_MCU_VER, g_update.available ? "true" : "false",
        g_update.latest_ver.c_str(),
        g_plan[0].active ? "true" : "false", g_z[0].temp_c, g_z[0].rh_pct, g_z[0].target_c,
        (unsigned long)g_plan[0].remaining_s, (unsigned long)g_z[0].ttl_s,
        g_z[0].ptc_on ? "true" : "false", g_z[0].fan_on ? "true" : "false",
        (unsigned int)g_z[0].fault, fault_to_str(g_z[0].fault), ntc[0],
        cycle_phase_to_str(g_z[0].cycle_phase), cycle_source_to_str(g_z[0].cycle_source),
        g_z[0].continuous ? "true" : "false",
        g_z[0].rh_finish_enabled ? "true" : "false",
        g_z[0].rh_target_pct, g_z[0].rh_valid ? "true" : "false",
        (unsigned long)g_z[0].rh_stable_s,
        g_sensor_cal[0].temp_offset_c, g_sensor_cal[0].rh_offset_pct,
        g_auto[0].enabled ? "true" : "false", g_auto[0].rh_start, g_auto[0].target_c,
        g_plan[1].active ? "true" : "false", g_z[1].temp_c, g_z[1].rh_pct, g_z[1].target_c,
        (unsigned long)g_plan[1].remaining_s, (unsigned long)g_z[1].ttl_s,
        g_z[1].ptc_on ? "true" : "false", g_z[1].fan_on ? "true" : "false",
        (unsigned int)g_z[1].fault, fault_to_str(g_z[1].fault), ntc[1],
        cycle_phase_to_str(g_z[1].cycle_phase), cycle_source_to_str(g_z[1].cycle_source),
        g_z[1].continuous ? "true" : "false",
        g_z[1].rh_finish_enabled ? "true" : "false",
        g_z[1].rh_target_pct, g_z[1].rh_valid ? "true" : "false",
        (unsigned long)g_z[1].rh_stable_s,
        g_sensor_cal[1].temp_offset_c, g_sensor_cal[1].rh_offset_pct,
        g_auto[1].enabled ? "true" : "false", g_auto[1].rh_start, g_auto[1].target_c);
}

static bool build_presets_json(char *buf, size_t len) {
    int n = snprintf(buf, len, "{\"count\":%u,\"presets\":[",
                     (unsigned int)g_preset_count);
    if (n < 0 || (size_t)n >= len) return false;
    size_t used = (size_t)n;

    for (uint8_t i = 0u; i < g_preset_count; i++) {
        const PresetConfig &preset = g_presets[i];
        n = snprintf(buf + used, len - used,
                     "%s{\"slot\":%u,\"label\":\"%s\",\"target_c\":%.1f,"
                     "\"minutes\":%lu,\"rh_finish\":%s,\"rh_target\":%.1f,\"keep_dry\":%s}",
                     i == 0u ? "" : ",", (unsigned int)i, preset.label,
                     preset.target_c, (unsigned long)(preset.duration_s / 60u),
                     preset.rh_finish_enabled ? "true" : "false",
                     preset.rh_target_pct, preset.keep_dry ? "true" : "false");
        if (n < 0 || (size_t)n >= len - used) return false;
        used += (size_t)n;
    }

    n = snprintf(buf + used, len - used, "]}");
    return n >= 0 && (size_t)n < len - used;
}

/* ==================== UART PARSER & TLAČÍTKA ==================== */
static void handle_gd32_btn(const char *line) {
    unsigned int ch = 0;
    unsigned int rh_finish = 0;
    unsigned int source = DRY_SRC_PRESET;
    unsigned int continuous = 0;
    float temp_c = 0.0f;
    float rh_target = RH_FINISH_DEFAULT_PCT;
    unsigned long dur_s = 0;

    int parsed = sscanf(line, "BTN APPLY %u %f %lu %u %f %u %u",
                        &ch, &temp_c, &dur_s, &rh_finish, &rh_target,
                        &source, &continuous);
    if (parsed == 7 && ch < 2u && source <= DRY_SRC_PRINT) {
        start_zone((uint8_t)ch, temp_c, (uint32_t)dur_s, true,
                   rh_finish != 0u, rh_target, (uint8_t)source,
                   continuous != 0u);
        return;
    }

    if (parsed == 5 && ch < 2u) {
        bool kd = false;
        for (uint8_t i = 0u; i < g_preset_count; i++) {
            const PresetConfig &p = g_presets[i];
            if (fabsf(p.target_c - temp_c) < 0.2f && p.duration_s == (uint32_t)dur_s &&
                p.rh_finish_enabled == (rh_finish != 0u) &&
                (!p.rh_finish_enabled || fabsf(p.rh_target_pct - rh_target) < 0.2f)) {
                kd = p.keep_dry;
                break;
            }
        }
        start_zone((uint8_t)ch, temp_c, (uint32_t)dur_s, true,
                   rh_finish != 0u, rh_target, DRY_SRC_PRESET, kd);
        return;
    }

    if (parsed == 3 && ch < 2u) {
        start_zone((uint8_t)ch, temp_c, (uint32_t)dur_s, true,
                   false, RH_FINISH_DEFAULT_PCT);
        return;
    }

    if (sscanf(line, "BTN STOP %u", &ch) == 1 && ch < 2u) {
        stop_zone((uint8_t)ch);
        return;
    }

    if (strncmp(line, "BTN UNIT ", 9) == 0) {
        bool f = (line[9] == 'F' || line[9] == 'f');
        if (g_cfg.fahrenheit != f) {
            g_cfg.fahrenheit = f;
            save_config(g_cfg);
            g_pub_dirty = true;
        }
        return;
    }

    if (strncmp(line, "BTN LANG ", 9) == 0) {
        String lang = String(line + 9);
        lang.trim();
        if (language_supported(lang) && g_cfg.language != lang) {
            g_cfg.language = lang;
            save_config(g_cfg);
            g_pub_dirty = true;
        }
        return;
    }
}

static void handle_gd32_line(const char *line, uint32_t now_ms) {
    if (strcmp(line, "PONG") == 0) {
        g_last_rx_ms = now_ms;
        return;
    }

    if (strncmp(line, "VER ", 4) == 0) {
        g_last_rx_ms = now_ms;
        g_mcu_ver_checked = true;
        if (strcmp(line + 4, EXPECTED_MCU_VER) != 0) {
            Serial.printf("[MCU-OTA] Mismatch: MCU=%s, ESP=%s -> updating\n", line + 4, EXPECTED_MCU_VER);
            flash_embedded_mcu_fw();
        }
        return;
    }

    if (strncmp(line, "BTN ", 4) == 0) {
        g_last_rx_ms = now_ms;
        if (strcmp(line, "BTN WAKE") == 0) {
            apply_standby_mode(false, false);
            return;
        }
        handle_gd32_btn(line);
        return;
    }

    if (strncmp(line, "STAT ", 5) == 0) {
        float t[2], rh[2], tgt[2];
        float rh_target[2] = { RH_FINISH_DEFAULT_PCT, RH_FINISH_DEFAULT_PCT };
        unsigned long ttl[2], cycle_duration[2], cycle_remaining[2];
        unsigned long rh_stable[2], rh_extension[2];
        unsigned int ptc[2], fan[2], flt[2], lnk = 0;
        unsigned int phase[2] = { 0u, 0u }, rh_finish[2] = { 0u, 0u };
        unsigned int rh_valid[2] = { 0u, 0u };
        int ntc[2];

        int n = sscanf(
            line,
            "STAT L=%f,%f,%f,%lu,%u,%u,%u,%d R=%f,%f,%f,%lu,%u,%u,%u,%d LINK=%u "
            "C0=%u,%lu,%lu,%u,%f,%u,%lu,%lu C1=%u,%lu,%lu,%u,%f,%u,%lu,%lu",
            &t[0], &rh[0], &tgt[0], &ttl[0], &ptc[0], &fan[0], &flt[0], &ntc[0],
            &t[1], &rh[1], &tgt[1], &ttl[1], &ptc[1], &fan[1], &flt[1], &ntc[1],
            &lnk,
            &phase[0], &cycle_duration[0], &cycle_remaining[0],
            &rh_finish[0], &rh_target[0], &rh_valid[0],
            &rh_stable[0], &rh_extension[0],
            &phase[1], &cycle_duration[1], &cycle_remaining[1],
            &rh_finish[1], &rh_target[1], &rh_valid[1],
            &rh_stable[1], &rh_extension[1]);
        bool modern_status = (n == 33);
        if (!modern_status) {
            n = sscanf(
                line,
                "STAT L=%f,%f,%f,%lu,%u,%u,%u,%d R=%f,%f,%f,%lu,%u,%u,%u,%d LINK=%u",
                &t[0], &rh[0], &tgt[0], &ttl[0], &ptc[0], &fan[0], &flt[0], &ntc[0],
                &t[1], &rh[1], &tgt[1], &ttl[1], &ptc[1], &fan[1], &flt[1], &ntc[1],
                &lnk);
        }
        if (n == 17 || modern_status) {
            bool was_online = gd32_is_online(now_ms);
            const char *src_tok = strstr(line, "SRC=");
            unsigned int src_v[2] = { 0u, 0u };
            bool has_src = (src_tok != nullptr &&
                            sscanf(src_tok + 4, "%u,%u", &src_v[0], &src_v[1]) == 2);
            const char *cnt_tok = strstr(line, "CNT=");
            unsigned int cnt_v[2] = { 0u, 0u };
            bool has_cnt = (cnt_tok != nullptr &&
                            sscanf(cnt_tok + 4, "%u,%u", &cnt_v[0], &cnt_v[1]) == 2);
            for (uint8_t i = 0; i < 2u; i++) {
                g_z[i].temp_c    = t[i];
                g_z[i].rh_pct    = rh[i];
                g_z[i].target_c  = tgt[i];
                g_z[i].ttl_s     = (uint32_t)ttl[i];
                g_z[i].ptc_on    = (ptc[i] != 0);
                g_z[i].fan_on    = (fan[i] != 0);
                g_z[i].fault     = (uint8_t)flt[i];
                g_z[i].ntc_decic = ntc[i];

                if (modern_status) {
                    bool was_active = g_plan[i].active;
                    g_z[i].cycle_reporting = true;
                    g_z[i].cycle_phase = (uint8_t)phase[i];
                    g_z[i].cycle_duration_s = (uint32_t)cycle_duration[i];
                    g_z[i].cycle_remaining_s = (uint32_t)cycle_remaining[i];
                    g_z[i].rh_finish_enabled = (rh_finish[i] != 0u);
                    g_z[i].rh_target_pct = rh_target[i];
                    g_z[i].rh_valid = (rh_valid[i] != 0u);
                    g_z[i].rh_stable_s = (uint32_t)rh_stable[i];
                    g_z[i].rh_extension_remaining_s = (uint32_t)rh_extension[i];
                    g_plan[i].gd32_managed = true;
                    bool stale_idle = (phase[i] == 0u) && was_active &&
                                      g_z[i].fault == 0u &&
                                      g_plan[i].start_grace_until_ms != 0u &&
                                      (int32_t)(now_ms - g_plan[i].start_grace_until_ms) < 0;
                    if (!stale_idle) {
                        g_plan[i].active = (phase[i] != 0u);
                        g_plan[i].start_grace_until_ms = 0u;
                        if (phase[i] == 0u) {
                            g_z[i].cycle_source = DRY_SRC_PRESET;
                            g_z[i].continuous = false;
                        } else {
                            if (has_src && src_v[i] <= DRY_SRC_PRINT) {
                                g_z[i].cycle_source = (uint8_t)src_v[i];
                            }
                            if (has_cnt) {
                                g_z[i].continuous = (cnt_v[i] != 0u);
                            }
                        }
                    }
                    if (phase[i] != 0u) {
                        g_plan[i].target_c = tgt[i];
                        g_plan[i].fan_on = (fan[i] != 0u);
                        g_plan[i].rh_finish_enabled = g_z[i].rh_finish_enabled;
                        g_plan[i].rh_target_pct = rh_target[i];
                        if (g_z[i].continuous) {
                            g_plan[i].remaining_s = 0u;
                        } else if (phase[i] == 1u) {
                            g_plan[i].remaining_s = (uint32_t)cycle_duration[i];
                        } else if (phase[i] == 2u || phase[i] == 4u) {
                            g_plan[i].remaining_s = (uint32_t)cycle_remaining[i];
                        } else {
                            g_plan[i].remaining_s = (uint32_t)rh_extension[i];
                        }
                        if (!was_active) g_plan[i].last_push_ms = now_ms;
                    } else if (!stale_idle) {
                        g_plan[i].remaining_s = 0u;
                    }
                } else {
                    g_z[i].cycle_reporting = false;
                    g_z[i].cycle_phase = 0u;
                    g_z[i].rh_valid = false;
                    g_plan[i].gd32_managed = false;
                }

                if (g_plan[i].active &&
                    (g_z[i].fault == 3 || g_z[i].fault == 4 ||
                     g_z[i].fault == 5 || g_z[i].fault == 6 ||
                     g_z[i].fault == 7 || g_z[i].fault == 8)) {
                    g_plan[i].active      = false;
                    g_plan[i].target_c    = 0.0f;
                    g_plan[i].remaining_s = 0;
                    g_pub_dirty = true;
                }
            }
            g_link_ok    = (lnk != 0);
            const char *stb = strstr(line, "STB=");
            if (stb != nullptr) {
                bool mcu_standby = (stb[4] == '1');
                if (g_standby_synced && mcu_standby != g_standby) {
                    apply_standby_mode(mcu_standby, false);
                }
            }
            g_last_rx_ms = now_ms;
            g_has_stat   = true;
            if (modern_status) {
                history_record_if_due(now_ms);
                mqtt_check_transitions(0u);
                mqtt_check_transitions(1u);
            }
            if (!was_online || !g_hitemp_synced) {
                gd32_sync_hitemp();
            }
        }
    }
}

static uint32_t calc_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

static bool uart_wait_reply(const char *expect, uint32_t timeout_ms) {
    uint32_t start = millis();
    String line;
    while ((millis() - start) < timeout_ms) {
        while (DryerSerial.available()) {
            char c = (char)DryerSerial.read();
            if (c == '\r') continue;
            if (c == '\n') {
                if (line.startsWith(expect)) return true;
                if (line.startsWith("ERR")) return false;
                line = "";
            } else {
                line += c;
            }
        }
        yield();
    }
    return false;
}

static bool flash_embedded_mcu_fw() {
    const uint8_t *fw  = mcu_fw_start;
    size_t         len = (size_t)(mcu_fw_end - mcu_fw_start);
    if (len == 0 || len > 120u * 1024u) return false;

    g_mcu_flashing = true;
    Serial.printf("[MCU-OTA] Starting flash (%u bytes)\n", (unsigned)len);

    DryerSerial.print("ENTER_BOOT\n");
    if (!uart_wait_reply("BOOT READY", 3000)) {
        Serial.println("[MCU-OTA] Bootloader not responding");
        g_mcu_flashing = false;
        return false;
    }

    char cmd[64];
    snprintf(cmd, sizeof(cmd), "ERASE %u\n", (unsigned)len);
    DryerSerial.print(cmd);
    if (!uart_wait_reply("OK", 5000)) {
        Serial.println("[MCU-OTA] Erase failed");
        g_mcu_flashing = false;
        return false;
    }

    const size_t CHUNK = 256;
    for (size_t off = 0; off < len; off += CHUNK) {
        size_t n   = ((len - off) > CHUNK) ? CHUNK : (len - off);
        uint32_t c = calc_crc32(fw + off, n);
        snprintf(cmd, sizeof(cmd), "WRITE %u %u %08lx\n", (unsigned)off, (unsigned)n, (unsigned long)c);
        DryerSerial.print(cmd);
        DryerSerial.write(fw + off, n);
        if (!uart_wait_reply("OK", 2000)) {
            Serial.printf("[MCU-OTA] Write failed at %u\n", (unsigned)off);
            g_mcu_flashing = false;
            return false;
        }
    }

    DryerSerial.print("GO\n");
    uart_wait_reply("OK", 2000);
    Serial.println("[MCU-OTA] Done, MCU rebooting");
    g_mcu_flashing        = false;
    g_hitemp_synced       = false;
    g_standby_synced      = false;
    g_sensor_cal_synced   = false;
    g_preset_synced       = false;
    g_preset_sync_idx     = 0u;
    g_lcd_language_synced = false;
    g_lcd_unit_synced     = false;
    g_rhcfg_synced        = false;
    return true;
}

static void poll_gd32_uart(uint32_t now_ms) {
    while (DryerSerial.available() > 0) {
        char c = (char)DryerSerial.read();
        if (c == '\r') continue;
        if (c == '\n') {
            g_rx_line[g_rx_pos] = '\0';
            if (g_rx_pos > 0) handle_gd32_line(g_rx_line, now_ms);
            g_rx_pos = 0;
        } else if (g_rx_pos < (sizeof(g_rx_line) - 1)) {
            g_rx_line[g_rx_pos++] = c;
        } else {
            g_rx_pos = 0;
        }
    }
}

/* ==================== MQTT ==================== */
static void mqtt_on_message(char *topic, byte *payload, unsigned int length) {
    if (length >= 64u) {
        Serial.println("[MQTT] Rejected oversized command payload");
        return;
    }
    char msg[64];
    size_t n = length;
    memcpy(msg, payload, n);
    msg[n] = '\0';

    String base = g_cfg.mqtt_base;
    if (strcmp(topic, (base + "/stop").c_str()) == 0) {
        stop_all();
        return;
    }
    if (strcmp(topic, (base + "/standby/set").c_str()) == 0) {
        bool en = (strcasecmp(msg, "1") == 0 || strcasecmp(msg, "ON") == 0 ||
                   strcasecmp(msg, "TRUE") == 0 || strcasecmp(msg, "STANDBY") == 0);
        apply_standby_mode(en, true);
        return;
    }

    String preset_count_topic = base + "/preset/count/set";
    if (strcmp(topic, preset_count_topic.c_str()) == 0) {
        uint32_t count = 0u;
        if (parse_uint_text(msg, &count) && count <= PRESET_MAX_COUNT &&
            set_preset_count((uint8_t)count)) {
            return;
        }
        Serial.println("[MQTT] Rejected invalid preset count");
        return;
    }

    for (uint8_t index = 0u; index < PRESET_MAX_COUNT; index++) {
        String preset_topic = base + "/preset/" + String(index) + "/set";
        if (strcmp(topic, preset_topic.c_str()) != 0) continue;

        char label[PRESET_LABEL_MAX + 1u] = { 0 };
        float target = 0.0f, rh_target = RH_FINISH_DEFAULT_PCT;
        unsigned int minutes = 0u, rh_finish = 0u;
        int consumed = 0;
        if (sscanf(msg, "%6[^,],%f,%u,%u,%f%n",
                   label, &target, &minutes, &rh_finish, &rh_target, &consumed) == 5 &&
            msg[consumed] == '\0' && minutes >= 30u && minutes <= 1440u &&
            rh_finish <= 1u &&
            set_preset_config(index, label, target, minutes * 60u,
                              rh_finish != 0u, rh_target)) {
            return;
        }
        Serial.println("[MQTT] Rejected invalid preset");
        return;
    }

    for (uint8_t ch = 0u; ch < 2u; ch++) {
        String calibration_topic = base + (ch == 0u ? "/L/cal/set" : "/R/cal/set");
        if (strcmp(topic, calibration_topic.c_str()) == 0) {
            float temp_offset = 0.0f, rh_offset = 0.0f;
            int consumed = 0;
            if (sscanf(msg, "%f,%f%n", &temp_offset, &rh_offset, &consumed) == 2 &&
                msg[consumed] == '\0' &&
                sensor_cal_valid(temp_offset, rh_offset)) {
                if (set_sensor_calibration(ch, temp_offset, rh_offset)) return;
                Serial.println("[MQTT] Could not persist sensor calibration");
                return;
            }
            Serial.println("[MQTT] Rejected invalid sensor calibration");
            return;
        }
    }

    int ch = -1;
    if (strcmp(topic, (base + "/L/set").c_str()) == 0) ch = 0;
    else if (strcmp(topic, (base + "/R/set").c_str()) == 0) ch = 1;
    if (ch < 0) return;

    if (strncasecmp(msg, "STOP", 4) == 0 || strncasecmp(msg, "OFF", 3) == 0) {
        stop_zone((uint8_t)ch);
        return;
    }

    float target = 0.0f;
    unsigned int mins = 240, fan = 1;
    if (sscanf(msg, "%f,%u,%u", &target, &mins, &fan) >= 1) {
        if (!isfinite(target)) {
            Serial.println("[MQTT] Rejected non-finite target");
            return;
        }
        if (mins > 1440u) mins = 1440u;
        start_zone((uint8_t)ch, target, (uint32_t)mins * 60u,
                   fan != 0u, false, RH_FINISH_DEFAULT_PCT, DRY_SRC_MANUAL);
    }
}

static void mqtt_tick(uint32_t now_ms) {
    if (!g_mqtt_configured || WiFi.status() != WL_CONNECTED) return;

    if (!mqtt.connected()) {
        if ((now_ms - g_last_mqtt_ms) < 5000u) return;
        g_last_mqtt_ms = now_ms;

        String avail = g_cfg.mqtt_base + "/availability";
        bool ok = (g_cfg.mqtt_user.length() > 0)
                  ? mqtt.connect(g_cfg.hostname.c_str(), g_cfg.mqtt_user.c_str(),
                                 g_cfg.mqtt_pass.c_str(), avail.c_str(), 0, true, "offline")
                  : mqtt.connect(g_cfg.hostname.c_str(), avail.c_str(), 0, true, "offline");
        if (ok) {
            mqtt.publish(avail.c_str(), "online", true);
            mqtt.subscribe((g_cfg.mqtt_base + "/L/set").c_str());
            mqtt.subscribe((g_cfg.mqtt_base + "/R/set").c_str());
            mqtt.subscribe((g_cfg.mqtt_base + "/L/cal/set").c_str());
            mqtt.subscribe((g_cfg.mqtt_base + "/R/cal/set").c_str());
            mqtt.subscribe((g_cfg.mqtt_base + "/preset/count/set").c_str());
            for (uint8_t i = 0u; i < PRESET_MAX_COUNT; i++) {
                String topic = g_cfg.mqtt_base + "/preset/" + String(i) + "/set";
                mqtt.subscribe(topic.c_str());
            }
            mqtt.subscribe((g_cfg.mqtt_base + "/stop").c_str());
            mqtt.subscribe((g_cfg.mqtt_base + "/standby/set").c_str());
            g_pub_dirty = true;
            g_presets_dirty = true;
        }
        return;
    }

    mqtt.loop();

        if (g_pub_dirty || (now_ms - g_last_pub_ms) >= MQTT_PUB_MS) {
        g_last_pub_ms = now_ms;
        g_pub_dirty   = false;
        char body[1536];
        build_status_json(body, sizeof(body));
        String topic = g_cfg.mqtt_base + "/status";
        mqtt.publish(topic.c_str(), body, true);
    }
    if (g_presets_dirty) {
        char body[1536];
        if (build_presets_json(body, sizeof(body))) {
            String topic = g_cfg.mqtt_base + "/presets";
            if (mqtt.publish(topic.c_str(), body, true)) g_presets_dirty = false;
        } else {
            Serial.println("[MQTT] Preset status JSON exceeded buffer");
            g_presets_dirty = false;
        }
    }
}

/* ==================== HTTP API & WIZARD ==================== */
static String html_escape(const String &s) {
    String o = s;
    o.replace("&", "&amp;");
    o.replace("\"", "&quot;");
    o.replace("<", "&lt;");
    o.replace(">", "&gt;");
    return o;
}

static bool parse_fw_version(const char *s, int *maj, int *min, int *pat) {
    if (!s) return false;
    while (*s) {
        if (*s >= '0' && *s <= '9') {
            int a = 0, b = 0, c = 0;
            int parts = sscanf(s, "%d.%d.%d", &a, &b, &c);
            if (parts >= 2) {
                *maj = a;
                *min = b;
                *pat = (parts >= 3) ? c : 0;
                return true;
            }
            while (*s >= '0' && *s <= '9') s++;
        } else {
            s++;
        }
    }
    return false;
}

static bool is_newer_version(const char *current_v, const char *latest_v) {
    int cm = 0, cn = 0, cp = 0;
    int lm = 0, ln = 0, lp = 0;
    if (!parse_fw_version(current_v, &cm, &cn, &cp) ||
        !parse_fw_version(latest_v, &lm, &ln, &lp)) {
        return false;
    }
    if (lm != cm) return lm > cm;
    if (ln != cn) return ln > cn;
    return lp > cp;
}

static String extract_json_string(const String &json, const char *key, size_t from_pos = 0u) {
    String needle = String("\"") + key + "\"";
    int pos = json.indexOf(needle, (int)from_pos);
    if (pos < 0) return "";
    pos = json.indexOf(':', pos + needle.length());
    if (pos < 0) return "";
    pos++;
    while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) pos++;
    if (pos >= (int)json.length() || json[pos] != '"') return "";
    pos++;
    String out;
    while (pos < (int)json.length() && json[pos] != '"') {
        if (json[pos] == '\\' && (pos + 1) < (int)json.length()) pos++;
        out += json[pos++];
    }
    return out;
}

static String json_escape(const String &s) {
    String o = s;
    o.replace("\\", "\\\\");
    o.replace("\"", "\\\"");
    o.replace("\r", "");
    o.replace("\n", "");
    return o;
}

static bool check_github_update() {
    g_update.last_check_ms = millis();
    g_update.scheduled = true;
    if (WiFi.status() != WL_CONNECTED) {
        g_update.error = "wifi_required";
        return false;
    }
    if (g_mcu_flashing) {
        g_update.error = "busy";
        return false;
    }

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(6000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

    if (!http.begin(client, UPDATE_REPO_API)) {
        g_update.checked = true;
        g_update.error = "http_begin";
        return false;
    }
    http.addHeader("User-Agent", "SpacePI-X4L-OTA-Check");
    http.addHeader("Accept", "application/vnd.github+json");

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        g_update.checked = true;
        g_update.available = false;
        g_update.error = String("http_") + String(code);
        http.end();
        client.stop();
        return false;
    }

    String payload = http.getString();
    http.end();
    client.stop();

    String tag = extract_json_string(payload, "tag_name");
    String html_url = extract_json_string(payload, "html_url");
    String asset_url;
    int asset_pos = payload.indexOf(UPDATE_ASSET_NAME);
    if (asset_pos >= 0) {
        asset_url = extract_json_string(payload, "browser_download_url", (size_t)asset_pos);
    }

    if (tag.length() == 0) {
        g_update.checked = true;
        g_update.available = false;
        g_update.error = "parse_error";
        return false;
    }
    if (!html_url.startsWith("https://")) html_url = UPDATE_RELEASES_URL;
    if (!asset_url.startsWith("https://")) asset_url = "";

    g_update.checked = true;
    g_update.latest_ver = tag;
    g_update.release_url = html_url;
    g_update.asset_url = asset_url;
    g_update.available = is_newer_version(EXPECTED_MCU_VER, tag.c_str());
    g_update.error = "";
    Serial.printf("[UPDATE] Current=%s Latest=%s Available=%s\n",
                  EXPECTED_MCU_VER, tag.c_str(), g_update.available ? "YES" : "NO");
    return true;
}

static void send_update_info_json() {
    String body = "{";
    body += "\"fw_ver\":\"" + json_escape(EXPECTED_MCU_VER) + "\",";
    body += "\"checked\":" + String(g_update.checked ? "true" : "false") + ",";
    body += "\"update_avail\":" + String(g_update.available ? "true" : "false") + ",";
    body += "\"latest_ver\":\"" + json_escape(g_update.latest_ver) + "\",";
    body += "\"release_url\":\"" + json_escape(g_update.release_url.length() ? g_update.release_url : String(UPDATE_RELEASES_URL)) + "\",";
    body += "\"asset_url\":\"" + json_escape(g_update.asset_url) + "\",";
    body += "\"mcu_flashing\":" + String(g_mcu_flashing ? "true" : "false") + ",";
    body += "\"error\":\"" + json_escape(g_update.error) + "\"}";
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
}

static void handle_api_update_check() {
    check_github_update();
    send_update_info_json();
}

static void handle_api_update_install() {
    server.sendHeader("Access-Control-Allow-Origin", "*");
    if (g_plan[0].active || g_plan[1].active || g_mcu_flashing) {
        server.send(409, "application/json", "{\"ok\":false,\"error\":\"dryer_active\"}");
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        server.send(400, "application/json", "{\"ok\":false,\"error\":\"wifi_required\"}");
        return;
    }
    if (!g_update.checked || g_update.asset_url.length() == 0) {
        check_github_update();
    }
    const String prefix = "https://github.com/Veisen/SpacePI_X4L_CFW/releases/download/";
    if (!g_update.asset_url.startsWith(prefix) ||
        !g_update.asset_url.endsWith("/" + String(UPDATE_ASSET_NAME))) {
        server.send(400, "application/json", "{\"ok\":false,\"error\":\"invalid_asset_url\"}");
        return;
    }

    Serial.printf("[UPDATE] Streaming OTA from %s\n", g_update.asset_url.c_str());
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(25000);
    HTTPClient http;
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setTimeout(25000);
    if (!http.begin(client, g_update.asset_url)) {
        server.send(500, "application/json", "{\"ok\":false,\"error\":\"http_begin_failed\"}");
        return;
    }
    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        http.end();
        String err = String("{\"ok\":false,\"error\":\"http_") + code + "\"}";
        server.send(502, "application/json", err);
        return;
    }

    int len = http.getSize();
    if (len > 0 && (len < 100000 || len > 1966080)) {
        http.end();
        server.send(502, "application/json", "{\"ok\":false,\"error\":\"invalid_size\"}");
        return;
    }
    size_t update_size = (len > 0) ? (size_t)len : UPDATE_SIZE_UNKNOWN;
    if (!Update.begin(update_size, U_FLASH)) {
        http.end();
        String err = String("{\"ok\":false,\"error\":\"") + json_escape(Update.errorString()) + "\"}";
        server.send(500, "application/json", err);
        return;
    }

    WiFiClient *stream = http.getStreamPtr();
    size_t written = Update.writeStream(*stream);
    http.end();
    if (len > 0 && (int)written != len) {
        Update.abort();
        server.send(500, "application/json", "{\"ok\":false,\"error\":\"incomplete_download\"}");
        return;
    }
    if (!Update.end(true) || Update.hasError()) {
        String err = String("{\"ok\":false,\"error\":\"") + json_escape(Update.errorString()) + "\"}";
        Update.abort();
        server.send(500, "application/json", err);
        return;
    }

    Serial.printf("[UPDATE] Direct OTA OK (%u bytes), rebooting...\n", (unsigned)written);
    server.send(200, "application/json", "{\"ok\":true}");
    delay(600);
    ESP.restart();
}

static void send_status_json() {
    char body[1536];
    build_status_json(body, sizeof(body));
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
}

static void send_presets_json() {
    char body[2048];
    if (!build_presets_json(body, sizeof(body))) {
        server.send(500, "application/json", "{\"error\":\"preset data too large\"}");
        return;
    }
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
}

static void send_history_json() {
    String body;
    body.reserve(4608);
    body = "{\"interval_s\":";
    body += String(HIST_INTERVAL_MS / 1000u);
    body += ",\"z\":[";
    uint16_t start = (g_hist_count < HIST_CAP) ? 0u : g_hist_head;
    for (uint8_t ch = 0u; ch < 2u; ch++) {
        if (ch > 0u) body += ',';
        body += "{\"t\":[";
        for (uint16_t k = 0u; k < g_hist_count; k++) {
            if (k > 0u) body += ',';
            uint16_t idx = (uint16_t)((start + k) % HIST_CAP);
            body += String(g_hist[ch][idx].temp_dC * 0.1f, 1);
        }
        body += "],\"rh\":[";
        for (uint16_t k = 0u; k < g_hist_count; k++) {
            if (k > 0u) body += ',';
            uint16_t idx = (uint16_t)((start + k) % HIST_CAP);
            body += String(g_hist[ch][idx].rh_pct);
        }
        body += "],\"p\":[";
        for (uint16_t k = 0u; k < g_hist_count; k++) {
            if (k > 0u) body += ',';
            uint16_t idx = (uint16_t)((start + k) % HIST_CAP);
            body += String(g_hist[ch][idx].phase);
        }
        body += "]}";
    }
    body += "]}";
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
}

static void send_rh_cfg_json() {
    char body[128];
    snprintf(body, sizeof(body),
             "{\"pause_s\":%lu,\"hyst_pct\":%.1f,\"resume_s\":%lu}",
             (unsigned long)g_cfg.rh_pause_s, g_cfg.rh_hyst_pct,
             (unsigned long)g_cfg.rh_resume_s);
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
}

static void send_export_json() {
    String body;
    body.reserve(2560);
    body = "{\"schema\":1,\"fw_ver\":\"";
    body += json_escape(EXPECTED_MCU_VER);
    body += "\",\"language\":\"";
    body += json_escape(g_cfg.language);
    body += "\",\"unit\":\"";
    body += g_cfg.fahrenheit ? "F" : "C";
    body += "\",\"hi_temp\":";
    body += g_cfg.hi_temp ? "true" : "false";
    body += ",\"rh_cfg\":{\"pause_s\":";
    body += String(g_cfg.rh_pause_s);
    body += ",\"hyst_pct\":";
    body += String(g_cfg.rh_hyst_pct, 1);
    body += ",\"resume_s\":";
    body += String(g_cfg.rh_resume_s);
    body += "},\"cal\":[";
    for (uint8_t i = 0u; i < 2u; i++) {
        if (i > 0u) body += ',';
        body += "{\"temp_offset_c\":";
        body += String(g_sensor_cal[i].temp_offset_c, 1);
        body += ",\"rh_offset_pct\":";
        body += String(g_sensor_cal[i].rh_offset_pct, 1);
        body += '}';
    }
    body += "],\"auto\":[";
    for (uint8_t i = 0u; i < 2u; i++) {
        if (i > 0u) body += ',';
        body += "{\"enabled\":";
        body += g_auto[i].enabled ? "true" : "false";
        body += ",\"rh_start\":";
        body += String(g_auto[i].rh_start, 1);
        body += ",\"target_c\":";
        body += String(g_auto[i].target_c, 1);
        body += ",\"max_mins\":";
        body += String(g_auto[i].max_mins);
        body += '}';
    }
    body += "],\"preset_count\":";
    body += String(g_preset_count);
    body += ",\"presets\":[";
    for (uint8_t i = 0u; i < g_preset_count; i++) {
        const PresetConfig &p = g_presets[i];
        if (i > 0u) body += ',';
        body += "{\"label\":\"";
        body += json_escape(p.label);
        body += "\",\"target_c\":";
        body += String(p.target_c, 1);
        body += ",\"minutes\":";
        body += String((unsigned long)(p.duration_s / 60u));
        body += ",\"rh_finish\":";
        body += p.rh_finish_enabled ? "true" : "false";
        body += ",\"rh_target\":";
        body += String(p.rh_target_pct, 1);
        body += ",\"keep_dry\":";
        body += p.keep_dry ? "true" : "false";
        body += '}';
    }
    body += "]}";
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.sendHeader("Content-Disposition", "attachment; filename=\"spacepi-x4l-backup.json\"");
    server.send(200, "application/json", body);
}

static bool parse_uint_arg(const char *name, uint32_t *value);
static bool parse_finite_float_arg(const char *name, float *value);

static void handle_api_rh_cfg() {
    if (server.method() == HTTP_GET) {
        send_rh_cfg_json();
        return;
    }
    uint32_t pause_s = g_cfg.rh_pause_s;
    uint32_t resume_s = g_cfg.rh_resume_s;
    float hyst_pct = g_cfg.rh_hyst_pct;
    if (server.hasArg("pause_s") && !parse_uint_arg("pause_s", &pause_s)) {
        server.send(400, "application/json", "{\"error\":\"invalid pause_s\"}");
        return;
    }
    if (server.hasArg("resume_s") && !parse_uint_arg("resume_s", &resume_s)) {
        server.send(400, "application/json", "{\"error\":\"invalid resume_s\"}");
        return;
    }
    if (server.hasArg("hyst_pct") && !parse_finite_float_arg("hyst_pct", &hyst_pct)) {
        server.send(400, "application/json", "{\"error\":\"invalid hyst_pct\"}");
        return;
    }
    if (pause_s < 30u || pause_s > 3600u ||
        !isfinite(hyst_pct) || hyst_pct < 1.0f || hyst_pct > 20.0f ||
        resume_s < 10u || resume_s > 600u) {
        server.send(400, "application/json", "{\"error\":\"rh_cfg out of range\"}");
        return;
    }
    g_cfg.rh_pause_s = pause_s;
    g_cfg.rh_hyst_pct = roundf(hyst_pct * 10.0f) * 0.1f;
    g_cfg.rh_resume_s = resume_s;
    if (prefs.begin("dryer_cfg", false)) {
        prefs.putUInt("rh_ps", g_cfg.rh_pause_s);
        prefs.putFloat("rh_hy", g_cfg.rh_hyst_pct);
        prefs.putUInt("rh_rs", g_cfg.rh_resume_s);
        prefs.end();
    }
    g_rhcfg_synced = false;
    if (gd32_is_online(millis())) gd32_sync_rhcfg();
    send_rh_cfg_json();
}

static void handle_api_language() {
    if (server.method() == HTTP_GET) {
        server.send(200, "application/json",
                    String("{\"lang\":\"") + g_cfg.language + "\"}");
        return;
    }

    String language = server.arg("lang");
    language.toLowerCase();
    if (!language_supported(language)) {
        server.send(400, "application/json", "{\"error\":\"unsupported language\"}");
        return;
    }
    if (!save_language_config(language)) {
        server.send(500, "application/json", "{\"error\":\"could not persist language\"}");
        return;
    }

    g_cfg.language = language;
    g_lcd_language_synced = false;
    if (gd32_is_online(millis())) sync_lcd_language();
    server.send(200, "application/json",
                String("{\"lang\":\"") + g_cfg.language + "\"}");
}

static void handle_api_temperature_unit() {
    if (server.method() == HTTP_GET) {
        server.send(200, "application/json",
                    String("{\"unit\":\"") + (g_cfg.fahrenheit ? "F" : "C") + "\"}");
        return;
    }

    String unit = server.arg("unit");
    unit.toUpperCase();
    if (unit != "C" && unit != "F") {
        server.send(400, "application/json", "{\"error\":\"unit must be C or F\"}");
        return;
    }
    bool fahrenheit = unit == "F";
    if (!save_temperature_unit_config(fahrenheit)) {
        server.send(500, "application/json", "{\"error\":\"could not persist temperature unit\"}");
        return;
    }

    g_cfg.fahrenheit = fahrenheit;
    g_lcd_unit_synced = false;
    if (gd32_is_online(millis())) sync_lcd_temperature_unit();
    server.send(200, "application/json",
                String("{\"unit\":\"") + (g_cfg.fahrenheit ? "F" : "C") + "\"}");
}

static void handle_api_set() {
    if (!server.hasArg("target")) {
        server.send(400, "application/json", "{\"error\":\"missing target\"}");
        return;
    }
    float target = server.arg("target").toFloat();
    if (!isfinite(target)) {
        server.send(400, "application/json", "{\"error\":\"target must be finite\"}");
        return;
    }
    bool rh_finish = server.hasArg("rh_finish") && (server.arg("rh_finish").toInt() != 0);
    float rh_target = server.hasArg("rh_target")
                      ? server.arg("rh_target").toFloat() : RH_FINISH_DEFAULT_PCT;
    if (!isfinite(rh_target) ||
        (rh_finish && (rh_target < RH_FINISH_MIN_PCT || rh_target > RH_FINISH_MAX_PCT))) {
        server.send(400, "application/json", "{\"error\":\"invalid RH finish target\"}");
        return;
    }
    uint32_t duration_s = 4u * 3600u;
    if (server.hasArg("seconds")) {
        uint32_t sec = 0u;
        if (!parse_uint_text(server.arg("seconds").c_str(), &sec) || sec > 86400u) {
            server.send(400, "application/json", "{\"error\":\"seconds must be 0..86400\"}");
            return;
        }
        duration_s = sec;
    } else if (server.hasArg("minutes")) {
        uint32_t mins = 0u;
        if (!parse_uint_text(server.arg("minutes").c_str(), &mins) || mins > 1440u) {
            server.send(400, "application/json", "{\"error\":\"minutes must be 0..1440\"}");
            return;
        }
        duration_s = mins * 60u;
    }
    bool fan = server.hasArg("fan") ? (server.arg("fan").toInt() != 0) : true;
    uint8_t source = DRY_SRC_MANUAL;
    if (server.hasArg("source")) {
        String src = server.arg("source");
        src.trim();
        if (src.length() == 0 || src.equalsIgnoreCase("manual") || src == "1") {
            source = DRY_SRC_MANUAL;
        } else if (src.equalsIgnoreCase("preset") || src == "0") {
            source = DRY_SRC_PRESET;
        } else if (src.equalsIgnoreCase("print") || src == "2") {
            source = DRY_SRC_PRINT;
        } else {
            server.send(400, "application/json", "{\"error\":\"invalid source\"}");
            return;
        }
    }
    if (!server.hasArg("rh_finish") && source == DRY_SRC_MANUAL) {
        rh_finish = true;
    }
    bool continuous = server.hasArg("continuous") && (server.arg("continuous").toInt() != 0);

    if (server.hasArg("zone")) {
        String z = server.arg("zone");
        if (z == "0" || z.equalsIgnoreCase("L"))      start_zone(0, target, duration_s, fan, rh_finish, rh_target, source, continuous);
        else if (z == "1" || z.equalsIgnoreCase("R")) start_zone(1, target, duration_s, fan, rh_finish, rh_target, source, continuous);
        else {
            start_zone(0, target, duration_s, fan, rh_finish, rh_target, source, continuous);
            start_zone(1, target, duration_s, fan, rh_finish, rh_target, source, continuous);
        }
    } else {
        start_zone(0, target, duration_s, fan, rh_finish, rh_target, source, continuous);
        start_zone(1, target, duration_s, fan, rh_finish, rh_target, source, continuous);
    }
    send_status_json();
}

static bool parse_finite_float_arg(const char *name, float *value) {
    if (!server.hasArg(name)) return false;
    String arg = server.arg(name);
    char *end = nullptr;
    float parsed = strtof(arg.c_str(), &end);
    if (end == arg.c_str() || *end != '\0' || !isfinite(parsed)) return false;
    *value = parsed;
    return true;
}

static bool parse_uint_arg(const char *name, uint32_t *value) {
    if (!server.hasArg(name)) return false;
    String arg = server.arg(name);
    return parse_uint_text(arg.c_str(), value);
}

static void handle_api_calibration() {
    if (!server.hasArg("zone")) {
        server.send(400, "application/json", "{\"error\":\"missing zone\"}");
        return;
    }

    String zone = server.arg("zone");
    int ch = (zone == "0" || zone.equalsIgnoreCase("L")) ? 0
             : (zone == "1" || zone.equalsIgnoreCase("R")) ? 1 : -1;
    float temp_offset = 0.0f, rh_offset = 0.0f;
    if (ch < 0 || !parse_finite_float_arg("temp_offset", &temp_offset) ||
        !parse_finite_float_arg("rh_offset", &rh_offset)) {
        server.send(400, "application/json", "{\"error\":\"invalid calibration arguments\"}");
        return;
    }
    if (!sensor_cal_valid(temp_offset, rh_offset)) {
        server.send(400, "application/json", "{\"error\":\"calibration out of range\"}");
        return;
    }
    if (!set_sensor_calibration((uint8_t)ch, temp_offset, rh_offset)) {
        server.send(500, "application/json", "{\"error\":\"could not persist calibration\"}");
        return;
    }
    send_status_json();
}

static void handle_api_preset() {
    uint32_t slot = 0u, minutes = 0u, rh_finish = 0u;
    float target = 0.0f, rh_target = RH_FINISH_DEFAULT_PCT;
    if (!parse_uint_arg("slot", &slot) || slot >= PRESET_MAX_COUNT ||
        !server.hasArg("label") || !parse_finite_float_arg("target", &target) ||
        !parse_uint_arg("minutes", &minutes) ||
        !parse_uint_arg("rh_finish", &rh_finish)) {
        server.send(400, "application/json", "{\"error\":\"invalid preset arguments\"}");
        return;
    }

    if (rh_finish > 1u) {
        server.send(400, "application/json", "{\"error\":\"invalid preset duration or RH flag\"}");
        return;
    }
    if (server.hasArg("rh_target") &&
        !parse_finite_float_arg("rh_target", &rh_target)) {
        server.send(400, "application/json", "{\"error\":\"invalid RH target\"}");
        return;
    }
    String label = server.arg("label");
    label.toUpperCase();
    target = roundf(target * 10.0f) * 0.1f;
    rh_target = roundf(rh_target * 10.0f) * 0.1f;
    if (!preset_label_valid(label.c_str()) || target < 35.0f ||
        target > max_target_c() || minutes < 30u || minutes > 1440u ||
        (rh_finish != 0u &&
         (rh_target < RH_FINISH_MIN_PCT || rh_target > RH_FINISH_MAX_PCT))) {
        server.send(400, "application/json", "{\"error\":\"preset values out of range\"}");
        return;
    }
    uint32_t keep_dry = 0u;
    if (server.hasArg("keep_dry") &&
        (!parse_uint_arg("keep_dry", &keep_dry) || keep_dry > 1u)) {
        server.send(400, "application/json", "{\"error\":\"invalid keep_dry\"}");
        return;
    }
    if (keep_dry != 0u) rh_finish = 1u;
    if (!set_preset_config((uint8_t)slot, label.c_str(), target, minutes * 60u,
                           rh_finish != 0u, rh_target, keep_dry != 0u)) {
        server.send(500, "application/json", "{\"error\":\"could not persist preset\"}");
        return;
    }
    send_presets_json();
}

static void handle_api_preset_count() {
    uint32_t count = 0u;
    if (!parse_uint_arg("count", &count) || count == 0u ||
        count > PRESET_MAX_COUNT) {
        server.send(400, "application/json", "{\"error\":\"preset count must be 1..12\"}");
        return;
    }
    if (!set_preset_count((uint8_t)count)) {
        server.send(500, "application/json", "{\"error\":\"could not persist preset count\"}");
        return;
    }
    send_presets_json();
}

static void handle_api_preset_delete() {
    uint32_t slot = 0u;
    if (!parse_uint_arg("slot", &slot) || slot >= g_preset_count) {
        server.send(400, "application/json", "{\"error\":\"invalid slot\"}");
        return;
    }
    if (g_preset_count <= 1u) {
        server.send(400, "application/json", "{\"error\":\"cannot delete last profile\"}");
        return;
    }
    if (!delete_preset_config((uint8_t)slot)) {
        server.send(500, "application/json", "{\"error\":\"could not delete preset\"}");
        return;
    }
    send_presets_json();
}

static void handle_api_stop() {
    if (server.hasArg("zone")) {
        String z = server.arg("zone");
        if (z == "0" || z.equalsIgnoreCase("L"))      stop_zone(0);
        else if (z == "1" || z.equalsIgnoreCase("R")) stop_zone(1);
        else                                          stop_all();
    } else {
        stop_all();
    }
    send_status_json();
}

static void set_auto_zone(uint8_t ch, bool en, float rh, float target, uint32_t max_m) {
    if (ch >= 2u) return;
    g_auto[ch].enabled           = en;
    g_auto[ch].rh_start          = constrain(rh, 15.0f, 60.0f);
    g_auto[ch].target_c          = constrain(target, 35.0f, max_target_c());
    g_auto[ch].max_mins          = constrain(max_m, 15u, 720u);
    g_auto[ch].high_since_ms     = 0;
    g_auto[ch].cooldown_until_ms = 0;
    if (!en && g_auto[ch].running) {
        stop_zone(ch, false);
    }
    g_pub_dirty = true;
}

static void handle_api_standby() {
    if (server.hasArg("enable")) {
        bool en = (server.arg("enable").toInt() != 0);
        apply_standby_mode(en, true);
    } else if (server.method() == HTTP_POST) {
        apply_standby_mode(!g_standby, true);
    }
    send_status_json();
}

static void handle_api_auto() {
    bool     en     = server.hasArg("enable")  ? (server.arg("enable").toInt() != 0)   : true;
    float    rh     = server.hasArg("rh")      ? server.arg("rh").toFloat()            : 25.0f;
    float    target = server.hasArg("target")  ? server.arg("target").toFloat()        : 60.0f;
    uint32_t max_m  = server.hasArg("minutes") ? (uint32_t)server.arg("minutes").toInt() : 180u;
    if (!isfinite(rh) || !isfinite(target)) {
        server.send(400, "application/json", "{\"error\":\"rh and target must be finite\"}");
        return;
    }

    if (server.hasArg("zone")) {
        String z = server.arg("zone");
        if (z == "0" || z.equalsIgnoreCase("L"))      set_auto_zone(0, en, rh, target, max_m);
        else if (z == "1" || z.equalsIgnoreCase("R")) set_auto_zone(1, en, rh, target, max_m);
        else { set_auto_zone(0, en, rh, target, max_m); set_auto_zone(1, en, rh, target, max_m); }
    } else {
        set_auto_zone(0, en, rh, target, max_m);
        set_auto_zone(1, en, rh, target, max_m);
    }
    save_auto_cfg();
    send_status_json();
}

static void handle_api_scan() {
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_FAILED) {
        WiFi.scanNetworks(true);
        server.send(200, "application/json", "{\"scanning\":true,\"networks\":[]}");
        return;
    }
    if (n == WIFI_SCAN_RUNNING) {
        server.send(200, "application/json", "{\"scanning\":true,\"networks\":[]}");
        return;
    }

    String out = "{\"scanning\":false,\"networks\":[";
    for (int i = 0; i < n; i++) {
        if (i > 0) out += ",";
        String ssid = WiFi.SSID(i);
        ssid.replace("\\", "\\\\");
        ssid.replace("\"", "\\\"");
        out += "{\"ssid\":\"" + ssid + "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
    }
    out += "]}";
    WiFi.scanDelete();
    server.send(200, "application/json", out);
}

static void handle_setup_get() {
    String page = F(
        "<!doctype html><html lang='cs'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title data-i18n='setupTitle'>Wi-Fi & MQTT setup</title>"
        "<style>"
        "*{box-sizing:border-box}"
        "body{font-family:system-ui,-apple-system,sans-serif;background:#0d1117;color:#e6edf3;max-width:540px;margin:0 auto;padding:18px 14px 36px;line-height:1.45}"
        ".top{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:10px;margin-bottom:14px}"
        ".top h1{font-size:1.15em;margin:0;font-weight:700}"
        ".nav{display:flex;gap:10px;font-size:.88em}"
        ".card{background:#161b22;border:1px solid #2a313c;border-radius:14px;padding:16px}"
        ".row2{display:grid;grid-template-columns:1fr 1fr;gap:10px}"
        "label{display:block;font-size:.8em;color:#8b949e;margin-top:10px}"
        "input,select{width:100%;background:#0d1117;color:#e6edf3;border:1px solid #30363d;border-radius:8px;padding:9px 10px;margin-top:4px;font-size:.95em}"
        "input:focus,select:focus{outline:none;border-color:#58a6ff}"
        ".warn{display:flex;align-items:flex-start;gap:8px;background:rgba(218,54,51,.12);border:1px solid rgba(248,81,73,.35);border-radius:10px;padding:10px;margin-top:14px;color:#ff9492;font-size:.84em}"
        ".warn input{width:auto;margin:2px 0 0;accent-color:#f85149}"
        "button{background:#238636;color:#fff;border:0;border-radius:8px;padding:10px 14px;font-weight:600;cursor:pointer;margin-top:12px;width:100%;font-size:.95em}"
        "button:hover{background:#2ea043}button.sec{background:#21262d;border:1px solid #30363d;margin-top:8px}button.sec:hover{background:#30363d}"
        "a{color:#58a6ff;text-decoration:none}a:hover{text-decoration:underline}"
        "</style></head><body>"
        "<div class='top'><h1 data-i18n='setupTitle'>Wi-Fi & MQTT setup</h1>"
        "<div class='nav'><a href='/' data-i18n='dashboard'>Dashboard</a><a href='/update' data-i18n='ota'>Update</a></div></div>"
        "<div class='card'>"
        "<div class='row2'><label><span data-i18n='lang'>Language</span><select data-lang-select>"
        "<option value='cs'>Čeština</option><option value='en'>English</option>"
        "<option value='de'>Deutsch</option><option value='pl'>Polski</option>"
        "<option value='sk'>Slovenčina</option><option value='ru'>Русский</option>"
        "<option value='fr'>Français</option><option value='es'>Español</option>"
        "</select></label>"
        "<label><span data-i18n='temperatureUnit'>Temperature unit</span><select data-unit-select>"
        "<option value='C'>°C</option><option value='F'>°F</option></select></label></div>"
        "<form method='POST' action='/setup'>"
        "<label><span data-i18n='wifiNetwork'>Wi-Fi network</span>"
        "<select id='netSel' onchange='ssid.value=this.value'><option value='' data-i18n='loadingNetworks'>-- scanning --</option></select></label>"
        "<label><span data-i18n='ssid'>SSID</span><input id='ssid' name='ssid' value='");
    page += html_escape(g_cfg.wifi_ssid);
    page += F("'></label>"
        "<label><span data-i18n='wifiPassword'>Wi-Fi password</span><input type='password' name='pass' value='");
    page += html_escape(g_cfg.wifi_pass);
    page += F("'></label>"
        "<div class='row2'><label><span data-i18n='hostname'>Hostname</span><input name='host' value='");
    page += html_escape(g_cfg.hostname);
    page += F("'></label>"
        "<label><span data-i18n='otaPassword'>OTA password</span><input name='ota' value='");
    page += html_escape(g_cfg.ota_pass);
    page += F("'></label></div>"
        "<div class='row2'><label><span data-i18n='mqttBroker'>MQTT broker (blank = disabled)</span><input name='mq_host' value='");
    page += html_escape(g_cfg.mqtt_host);
    page += F("'></label>"
        "<label><span data-i18n='mqttPort'>MQTT port</span><input type='number' name='mq_port' value='");
    page += String(g_cfg.mqtt_port);
    page += F("'></label></div>"
        "<div class='row2'><label><span data-i18n='mqttUser'>MQTT user</span><input name='mq_user' value='");
    page += html_escape(g_cfg.mqtt_user);
    page += F("'></label>"
        "<label><span data-i18n='mqttPassword'>MQTT password</span><input type='password' name='mq_pass' value='");
    page += html_escape(g_cfg.mqtt_pass);
    page += F("'></label></div>"
        "<label><span data-i18n='mqttBase'>MQTT base topic</span><input name='mq_base' value='");
    page += html_escape(g_cfg.mqtt_base);
    page += F("'></label>"
        "<label class='warn'><input type='checkbox' name='hi_temp' value='1' ");
    if (g_cfg.hi_temp) page += F("checked");
    page += F("><span data-i18n='highTempWarning'>High temperature override</span></label>"
        "<button type='submit' data-i18n='saveConnect'>Save and connect</button></form>"
        "<button class='sec' onclick='scan()' data-i18n='scanWifi'>Scan Wi-Fi</button></div>"
        "<script src='/lang.js'></script><script>async function scan(){const r=await(await fetch('/api/scan')).json();"
        "if(r.scanning){setTimeout(scan,1200);return;}"
        "const s=document.getElementById('netSel');s.innerHTML='<option value=\"\">'+tr('chooseNetwork')+'</option>';"
        "r.networks.forEach(n=>{const o=document.createElement('option');o.value=n.ssid;o.textContent=`${n.ssid} (${n.rssi} dBm)`;s.appendChild(o);});}"
        "initLanguage();scan();</script></body></html>");
    server.send(200, "text/html", page);
}

static void handle_setup_post() {
    DeviceConfig c = g_cfg;
    if (server.hasArg("ssid"))    c.wifi_ssid = server.arg("ssid");
    if (server.hasArg("pass"))    c.wifi_pass = server.arg("pass");
    if (server.hasArg("host"))    c.hostname  = server.arg("host");
    if (server.hasArg("ota"))     c.ota_pass  = server.arg("ota");
    if (server.hasArg("mq_host")) c.mqtt_host = server.arg("mq_host");
    if (server.hasArg("mq_port")) c.mqtt_port = (uint16_t)server.arg("mq_port").toInt();
    if (server.hasArg("mq_user")) c.mqtt_user = server.arg("mq_user");
    if (server.hasArg("mq_pass")) c.mqtt_pass = server.arg("mq_pass");
    if (server.hasArg("mq_base")) c.mqtt_base = server.arg("mq_base");
    c.hi_temp = server.hasArg("hi_temp");

    if (c.hostname.length() == 0) c.hostname = DEFAULT_HOSTNAME;
    if (c.mqtt_base.length() == 0) c.mqtt_base = "dryer";
    if (c.mqtt_port == 0) c.mqtt_port = 1883u;

    g_cfg = c;
    save_config(g_cfg);
    gd32_sync_hitemp();
    apply_mqtt_settings();
    begin_sta_connect(millis());

    server.send(200, "text/html",
                "<!doctype html><html lang='cs'><head><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<style>body{font-family:system-ui,sans-serif;background:#0d1117;color:#e6edf3;display:flex;align-items:center;justify-content:center;min-height:100vh;margin:0;padding:16px}"
                ".card{background:#161b22;border:1px solid #2a313c;border-radius:14px;padding:24px;max-width:420px;width:100%;text-align:center}"
                "a{display:inline-block;margin-top:14px;background:#238636;color:#fff;text-decoration:none;padding:9px 16px;border-radius:8px;font-weight:600}</style></head><body>"
                "<div class='card'><p data-i18n='savedConnecting'>Saved; connecting to Wi-Fi…</p>"
                "<a href='/' data-i18n='dashboard'>Dashboard</a></div>"
                "<script src='/lang.js'></script><script>initLanguage();</script></body></html>");
}

static const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html><html lang="cs"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Space Pi X4L</title>
<style>
:root{--bg:#0d1117;--card:#161b22;--sub:#11161d;--bd:#2a313c;--tx:#e6edf3;--mut:#8b949e;--ok:#2ea043;--warn:#f0883e;--info:#58a6ff;--err:#f85149;--btn:#21262d}
*{box-sizing:border-box}
body{font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--tx);max-width:960px;margin:0 auto;padding:14px 12px 32px;line-height:1.4}
.hdr{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:10px;background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:12px 16px;margin-bottom:14px}
.upd-banner{display:none;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:10px;background:rgba(240,136,62,.14);border:1px solid rgba(240,136,62,.45);border-radius:12px;padding:10px 14px;margin-bottom:14px;font-size:.9em}
.upd-banner.show{display:flex}
.upd-banner strong{color:#ffa657}
.upd-banner a{background:var(--warn);color:#0d1117;text-decoration:none;font-weight:700;padding:6px 12px;border-radius:8px;font-size:.86em}
.brand{display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.brand strong{font-size:1.12em;letter-spacing:.2px}
.tools{display:flex;align-items:center;gap:8px;flex-wrap:wrap;font-size:.84em;color:var(--mut)}
.tools select,.tools a,.tools button{background:var(--bg);color:var(--tx);border:1px solid var(--bd);border-radius:8px;padding:0 10px;height:30px;font-size:.95em;font-family:inherit;font-weight:500;line-height:28px;display:inline-flex;align-items:center;text-decoration:none;cursor:pointer}
.tools a{color:var(--info)}
.tools button{color:var(--mut)}
.tools a:hover,.tools button:hover,.tools select:hover{border-color:var(--info);color:var(--tx)}
.tools button.on{color:#79c0ff;border-color:rgba(88,166,255,.5);background:rgba(88,166,255,.14)}
.pill{display:inline-flex;align-items:center;gap:5px;padding:3px 9px;border-radius:999px;font-size:.76em;font-weight:700;border:1px solid var(--bd);background:var(--bg);color:var(--mut);white-space:nowrap}
.pill.ok{color:#56d364;border-color:rgba(46,160,67,.4);background:rgba(46,160,67,.12)}
.pill.heat{color:#ffa657;border-color:rgba(240,136,62,.45);background:rgba(240,136,62,.14)}
.pill.run{color:#79c0ff;border-color:rgba(88,166,255,.4);background:rgba(88,166,255,.12)}
.pill.err{color:#ff7b72;border-color:rgba(248,81,73,.45);background:rgba(248,81,73,.14)}
.pill.hi{background:#da3633;color:#fff;border-color:#da3633;display:none}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(320px,1fr));gap:14px}
.card{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:16px}
.ch-hdr{display:flex;justify-content:space-between;align-items:center;gap:8px;margin-bottom:12px}
.ch-hdr strong{font-size:1.06em}
.hero{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-bottom:10px}
.metric{background:var(--sub);border:1px solid var(--bd);border-radius:12px;padding:12px 14px}
.metric .lbl{font-size:.75em;color:var(--mut);text-transform:uppercase;letter-spacing:.4px}
.metric .val{font-size:2em;font-weight:700;font-variant-numeric:tabular-nums;margin-top:2px}
.metric .unit{font-size:.55em;color:var(--mut);font-weight:500;margin-left:2px}
.chips{display:flex;flex-wrap:wrap;gap:6px;margin-bottom:12px}
.meta{display:flex;justify-content:space-between;align-items:center;gap:8px;font-size:.86em;color:var(--mut);padding:8px 10px;background:var(--sub);border-radius:10px;border:1px solid var(--bd);margin-bottom:12px;font-variant-numeric:tabular-nums}
.meta b{color:var(--tx)}
.quick{display:flex;flex-wrap:wrap;gap:6px;margin-bottom:12px}
.qbtn{background:var(--btn);color:var(--tx);border:1px solid var(--bd);border-radius:9px;padding:6px 10px;font-size:.82em;font-weight:600;cursor:pointer;display:flex;flex-direction:column;align-items:flex-start;line-height:1.25}
.qbtn:hover{border-color:var(--info);background:#28303b}
.qbtn.act{border-color:var(--warn);background:rgba(240,136,62,.15)}
.qbtn span{font-size:.82em;color:var(--mut);font-weight:500}
.ctrl{border-top:1px solid var(--bd);padding-top:12px}
.ctrl-title{font-size:.76em;color:var(--mut);text-transform:uppercase;letter-spacing:.4px;margin-bottom:8px}
.form-row{display:flex;flex-wrap:wrap;align-items:flex-end;gap:8px}
.fld{display:flex;flex-direction:column;gap:3px;font-size:.78em;color:var(--mut);flex:1;min-width:74px}
input[type=number],input[type=text]{background:var(--bg);color:var(--tx);border:1px solid var(--bd);border-radius:8px;padding:8px 9px;font-size:.94em;width:100%}
input:focus{outline:none;border-color:var(--info)}
.chk-row{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-top:9px;font-size:.84em;color:var(--mut)}
.chk-row label{display:flex;align-items:center;gap:6px;cursor:pointer}
input[type=checkbox]{width:16px;height:16px;accent-color:var(--ok);margin:0}
button{background:var(--ok);color:#fff;border:0;border-radius:8px;padding:8px 14px;font-weight:600;cursor:pointer;font-size:.9em}
button:hover{filter:brightness(1.1)}
button:disabled{opacity:.42;cursor:not-allowed}
button.sec{background:var(--btn);color:var(--tx);border:1px solid var(--bd)}
button.sec:hover{background:#2d343e}
button.stop{background:#da3633;width:100%;margin-top:10px;padding:10px}
button.stop.idle{background:var(--btn);color:var(--mut);border:1px solid var(--bd)}
button.danger{background:rgba(248,81,73,.14);color:#ff7b72;border:1px solid rgba(248,81,73,.35);padding:5px 9px;font-size:.8em}
button.sm{padding:5px 9px;font-size:.8em}
details{margin-top:10px;border:1px solid var(--bd);border-radius:10px;background:var(--sub);padding:8px 10px}
summary{cursor:pointer;font-size:.84em;color:var(--mut);font-weight:600;user-select:none}
details[open] summary{margin-bottom:8px;color:var(--tx)}
.adv-grp{padding:8px 0;border-top:1px solid var(--bd)}
.adv-grp:first-of-type{border-top:0;padding-top:2px}
.prof-card{margin-top:14px}
.prof-hdr{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:10px;margin-bottom:12px}
.prof-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(170px,1fr));gap:10px}
.pitem{background:var(--sub);border:1px solid var(--bd);border-radius:11px;padding:11px 12px;display:flex;flex-direction:column;gap:6px}
.pitem-top{display:flex;justify-content:space-between;align-items:center;gap:6px}
.pitem-name{font-size:1.05em;font-weight:700;letter-spacing:.3px}
.pitem-meta{font-size:.84em;color:var(--mut);font-variant-numeric:tabular-nums}
.pitem-acts{display:flex;gap:6px;margin-top:2px}
.pitem-acts button{flex:1}
.footer{margin-top:14px}
.modal-bg{position:fixed;inset:0;background:rgba(0,0,0,.68);display:none;align-items:center;justify-content:center;padding:16px;z-index:50}
.modal-bg.open{display:flex}
.modal{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:18px;width:100%;max-width:400px;box-shadow:0 16px 48px rgba(0,0,0,.5)}
.modal h3{margin:0 0 12px;font-size:1.08em}
.modal .fld{margin-bottom:10px}
.hint{font-size:.75em;color:var(--mut);margin-top:2px}
.dur-chips{display:flex;flex-wrap:wrap;gap:5px;margin-top:5px}
.dur-chips button{padding:3px 8px;font-size:.76em;background:var(--btn);border:1px solid var(--bd);color:var(--mut)}
.dur-chips button:hover{color:var(--tx);border-color:var(--info)}
.merr{display:none;background:rgba(248,81,73,.14);border:1px solid rgba(248,81,73,.4);color:#ff9492;border-radius:8px;padding:7px 10px;font-size:.84em;margin-bottom:10px}
.macts{display:flex;gap:8px;margin-top:14px}.macts button{flex:1}
@media(max-width:460px){.metric .val{font-size:1.65em}.grid{grid-template-columns:1fr}}
</style></head><body>
<div class="hdr">
  <div class="brand">
    <strong data-i18n="appTitle">Filament Dryer</strong>
    <span id="fwVer" class="pill">--</span>
    <span id="hiBadge" class="pill hi" data-i18n="highTemp">HIGH TEMP</span>
    <span id="lnk" class="pill">...</span>
    <span class="pill"><span data-i18n="wifi">Wi-Fi</span> <span id="rssi">--</span></span>
  </div>
  <div class="tools">
    <select data-lang-select aria-label="Language">
      <option value="cs">Čeština</option><option value="en">English</option>
      <option value="de">Deutsch</option><option value="pl">Polski</option>
      <option value="sk">Slovenčina</option><option value="ru">Русский</option>
      <option value="fr">Français</option><option value="es">Español</option>
    </select>
    <select data-unit-select aria-label="Unit"><option value="C">°C</option><option value="F">°F</option></select>
    <a href="/setup" data-i18n="setup">Settings</a>
    <a href="/update" data-i18n="ota">Update</a>
    <button id="stbBtn" type="button" onclick="toggleStandby()" data-i18n="standby">Standby</button>
  </div>
</div>

<div id="stbBanner" class="upd-banner" style="background:rgba(88,166,255,.12);border-color:rgba(88,166,255,.4)">
  <div data-i18n="standbyBanner">Standby active — LCD is off.</div>
  <button class="sm" onclick="setStandby(0)" data-i18n="wakeUp">Wake up</button>
</div>

<div id="updBanner" class="upd-banner">
  <div><strong data-i18n="updateAvailable">New firmware available</strong>: <span id="updText">--</span></div>
  <a href="/update" data-i18n="openUpdate">Open update</a>
</div>

<div class="grid" id="zones"></div>

<div class="card prof-card">
  <div class="prof-hdr">
    <div class="brand">
      <strong data-i18n="profiles">Filament profiles</strong>
      <span class="pill" id="profCount">0 / 12</span>
    </div>
    <button id="addProfBtn" onclick="openProfileModal(-1)" data-i18n="addProfile">+ Add type</button>
  </div>
  <div class="prof-grid" id="profGrid"></div>
</div>

<details class="card prof-card" style="padding:12px 16px" ontoggle="if(this.open)loadRhCfg()">
  <summary data-i18n="rhHoldSettings" style="font-size:.92em">RH hold settings (anti-overdry)</summary>
  <div class="form-row" style="margin-top:8px">
    <label class="fld"><span data-i18n="pauseMin">Pause after (min)</span><input id="cfgPauseMin" type="number" min="0.5" max="60" step="0.5" value="5"></label>
    <label class="fld"><span data-i18n="hystRh">Hysteresis (+% RH)</span><input id="cfgHystRh" type="number" min="1" max="20" step="0.5" value="5"></label>
    <label class="fld"><span data-i18n="resumeSec">Resume after (s)</span><input id="cfgResumeSec" type="number" min="10" max="600" step="5" value="30"></label>
    <button type="button" class="sec sm" onclick="saveRhCfg()" data-i18n="save">Save</button>
    <span id="rhCfgMsg" class="pill ok" style="display:none"></span>
  </div>
</details>

<details class="card prof-card" style="padding:12px 16px">
  <summary data-i18n="backupRestore" style="font-size:.92em">Backup &amp; restore settings (JSON)</summary>
  <div class="form-row" style="margin-top:8px">
    <button type="button" class="sec sm" onclick="location.href='/api/export'" data-i18n="exportJson">Export JSON</button>
    <input id="impFile" type="file" accept=".json,application/json" style="display:none" onchange="importCfgFile(this)">
    <button type="button" class="sec sm" onclick="$('impFile').click()" data-i18n="importJson">Import JSON</button>
    <span id="impMsg" class="pill ok" style="display:none"></span>
  </div>
</details>

<div class="footer">
  <button class="stop" onclick="fetch('/api/stop',{method:'POST'}).then(upd)" data-i18n="stopAll">STOP ALL</button>
</div>

<div class="modal-bg" id="profModal" onclick="if(event.target===this)closeProfileModal()">
  <div class="modal">
    <h3 id="mTitle">Profile</h3>
    <div class="merr" id="mErr"></div>
    <div class="fld">
      <span data-i18n="presetName">Name</span>
      <input id="mLabel" type="text" maxlength="6" placeholder="NYLON" oninput="this.value=this.value.toUpperCase().replace(/[^A-Z0-9]/g,'')">
      <span class="hint" data-i18n="nameHint">A–Z, 0–9 (max 6 chars)</span>
    </div>
    <div class="form-row">
      <div class="fld">
        <span><span data-i18n="customTemp">Target</span> (<span data-temperature-unit>°C</span>)</span>
        <input id="mTarget" type="number" step="0.5" value="60">
      </div>
      <div class="fld">
        <span><span data-i18n="durationLabel">Duration</span> (<span data-i18n="minutes">min</span>)</span>
        <input id="mMinutes" type="number" min="30" max="1440" step="30" value="240">
      </div>
    </div>
    <div class="dur-chips">
      <button type="button" onclick="$('mMinutes').value=120">2h</button>
      <button type="button" onclick="$('mMinutes').value=240">4h</button>
      <button type="button" onclick="$('mMinutes').value=360">6h</button>
      <button type="button" onclick="$('mMinutes').value=480">8h</button>
      <button type="button" onclick="$('mMinutes').value=720">12h</button>
    </div>
    <div class="chk-row" style="margin-top:12px">
      <label><input id="mRhOn" type="checkbox" onchange="$('mRhTarget').disabled=!this.checked"> <span data-i18n="rhFinishCheck">Finish at RH ≤</span></label>
      <div style="display:flex;align-items:center;gap:4px">
        <input id="mRhTarget" type="number" min="5" max="60" step="1" value="20" style="width:68px" disabled> <span>%</span>
      </div>
    </div>
    <div class="chk-row">
      <label><input id="mKeepDry" type="checkbox" onchange="if(this.checked){$('mRhOn').checked=true;$('mRhTarget').disabled=false;}"> <span data-i18n="keepDry">Keep dry (∞ / HOLD)</span></label>
    </div>
    <div class="macts">
      <button type="button" class="sec" onclick="closeProfileModal()" data-i18n="cancel">Cancel</button>
      <button type="button" onclick="saveModalProfile()" data-i18n="save">Save</button>
    </div>
  </div>
</div>

<script src="/lang.js"></script>
<script>
const $=id=>document.getElementById(id);
let presetData=[], maxTempC=70, editingSlot=-1, lastZones=[{},{}];
$('zones').innerHTML=[0,1].map(i=>`
<div class="card">
  <div class="ch-hdr">
    <strong data-i18n="${i?'right':'left'}">${i?'Right chamber (R)':'Left chamber (L)'}</strong>
    <span id="statusPill${i}" class="pill">READY</span>
  </div>
  <div class="hero">
    <div class="metric">
      <div class="lbl" data-i18n="temperatureLabel">Temperature</div>
      <div class="val"><span id="t${i}">--</span><span class="unit" data-temperature-unit>°C</span></div>
    </div>
    <div class="metric">
      <div class="lbl" data-i18n="humidity">Humidity</div>
      <div class="val"><span id="rh${i}">--</span><span class="unit">%</span></div>
    </div>
  </div>
  <div class="chips">
    <span class="pill">NTC: <b id="ntc${i}">--</b> <span data-temperature-unit>°C</span></span>
    <span id="ptcPill${i}" class="pill"><span>PTC: <b id="ptc${i}">OFF</b></span></span>
    <span id="fanPill${i}" class="pill"><span><span data-i18n="fan">FAN</span>: <b id="fan${i}">OFF</b></span></span>
    <span id="srcPill${i}" class="pill" style="display:none"></span>
    <span id="rhProgPill${i}" class="pill" style="display:none"></span>
  </div>
  <div class="meta">
    <span><span data-i18n="target">Target</span>: <b id="tgt${i}">0</b> <span data-temperature-unit>°C</span></span>
    <span><span data-i18n="remaining">Remaining</span>: <b id="rem${i}">--</b></span>
  </div>
  <div class="quick" id="presetButtons${i}"></div>
  <div class="ctrl">
    <div class="ctrl-title" data-i18n="manualControl">Manual control</div>
    <div class="form-row">
      <label class="fld"><span data-temperature-unit>°C</span><input data-temperature-input id="inT${i}" type="number" min="30" max="70" value="60"></label>
      <label class="fld"><span data-i18n="minutes">min</span><input id="inM${i}" type="number" min="10" max="1440" value="240"></label>
      <button onclick="go(${i},$('inT${i}').value,$('inM${i}').value)" data-i18n="start">Start</button>
    </div>
    <div class="chk-row">
      <label><input id="rhFinish${i}" type="checkbox" checked> <span data-i18n="rhFinishCheck">Finish at RH ≤</span></label>
      <div style="display:flex;align-items:center;gap:4px"><input id="rhTarget${i}" type="number" min="5" max="60" value="20" style="width:62px"><span>%</span></div>
    </div>
    <div class="chk-row">
      <label><input id="cont${i}" type="checkbox"> <span data-i18n="continuousLabel">Continuous (until STOP)</span></label>
    </div>
    <button id="stopBtn${i}" class="stop idle" onclick="fetch('/api/stop?zone=${i}',{method:'POST'}).then(upd)"><span data-i18n="stop">STOP</span> ${i?'R':'L'}</button>
  </div>
  <details ontoggle="if(this.open)loadHistory()">
    <summary data-i18n="historyGraph">History (12 h)</summary>
    <div id="histBox${i}" style="margin-top:4px">
      <svg id="histSvg${i}" viewBox="0 0 360 110" style="width:100%;height:110px;display:block;background:#0d1117;border:1px solid var(--bd);border-radius:8px"></svg>
      <div id="histMeta${i}" style="display:flex;justify-content:space-between;font-size:.74em;color:var(--mut);margin-top:4px"></div>
    </div>
  </details>
  <details>
    <summary data-i18n="advancedSettings">Auto-Dry & calibration</summary>
    <div class="adv-grp">
      <div class="chk-row" style="margin-top:0">
        <label><input id="auEn${i}" type="checkbox"> <span data-i18n="auto">Auto ≥</span></label>
        <div style="display:flex;align-items:center;gap:4px">
          <input id="auRh${i}" type="number" min="15" max="60" value="25" style="width:58px"><span>%</span>
          <input data-temperature-input id="auT${i}" type="number" min="35" max="70" value="60" style="width:62px"><span data-temperature-unit>°C</span>
          <button class="sec sm" onclick="setAuto(${i})" data-i18n="save">Save</button>
        </div>
      </div>
    </div>
    <div class="adv-grp">
      <div class="form-row">
        <label class="fld"><span data-i18n="calibrationT">Temp cal</span> (<span data-temperature-unit>°C</span>)<input data-temperature-input data-temperature-delta="true" id="tCal${i}" type="number" min="-5" max="5" step="0.1" value="0"></label>
        <label class="fld">RH (%)<input id="rhCal${i}" type="number" min="-15" max="15" step="0.1" value="0"></label>
        <button class="sec sm" onclick="saveCal(${i})" data-i18n="calibrate">Calibrate</button>
      </div>
    </div>
  </details>
</div>`).join('');

initLanguage();
window.onLanguageChanged=()=>upd();
window.onTemperatureUnitChanged=(prev,next)=>{
  document.querySelectorAll('[data-temperature-input]').forEach(inp=>{
    if(inp.value==='')return;
    const v=Number(inp.value);
    if(!Number.isFinite(v))return;
    const isD=inp.dataset.temperatureDelta==='true';
    const c=isD?(prev==='F'?v/1.8:v):(prev==='F'?(v-32)/1.8:v);
    inp.value=(isD?(next==='F'?c*1.8:c):(next==='F'?c*1.8+32:c)).toFixed(1);
  });
  if($('profModal').classList.contains('open')){
    const mv=Number($('mTarget').value);
    if(Number.isFinite(mv)){
      const c=prev==='F'?(mv-32)/1.8:mv;
      $('mTarget').value=(next==='F'?c*1.8+32:c).toFixed(1);
    }
  }
  upd();
};
document.addEventListener('keydown',e=>{if(e.key==='Escape')closeProfileModal();});

function fmt(s){
  if(!s)return '--';
  const h=Math.floor(s/3600),m=Math.floor((s%3600)/60),sc=s%60;
  return h?`${h}h ${String(m).padStart(2,'0')}m`:`${m}:${String(sc).padStart(2,'0')}`;
}
function fmtDur(mins){
  const h=Math.floor(mins/60),m=mins%60;
  return h?(m?`${h}h ${m}m`:`${h}h`):`${m}m`;
}
function go(z,t,m){
  const rhOn=$('rhFinish'+z).checked?1:0, rh=$('rhTarget'+z).value, cont=$('cont'+z).checked?1:0;
  fetch(`/api/set?zone=${z}&target=${temperatureToC(Number(t))}&minutes=${m}&fan=1&rh_finish=${rhOn}&rh_target=${rh}&source=manual&continuous=${cont}`,{method:'POST'}).then(upd);
}
function goPreset(z,idx){
  const p=presetData[idx];
  if(!p)return;
  fetch(`/api/set?zone=${z}&target=${p.target_c}&seconds=${p.minutes*60}&fan=1&rh_finish=${p.rh_finish?1:0}&rh_target=${p.rh_target}&source=preset&continuous=${p.keep_dry?1:0}`,{method:'POST'}).then(upd);
}
function openProfileModal(slot){
  editingSlot=slot;
  $('mErr').style.display='none';
  $('mTitle').textContent=slot<0?tr('newProfile'):tr('editProfile');
  $('mTarget').min=temperatureFromC(35).toFixed(1);
  $('mTarget').max=temperatureFromC(maxTempC).toFixed(1);
  if(slot<0){
    $('mLabel').value='';
    $('mTarget').value=temperatureFromC(60).toFixed(1);
    $('mMinutes').value=240;
    $('mRhOn').checked=false;
    $('mRhTarget').value=20;
    $('mRhTarget').disabled=true;
    $('mKeepDry').checked=false;
  }else{
    const p=presetData[slot];
    if(!p)return;
    $('mLabel').value=p.label;
    $('mTarget').value=temperatureFromC(p.target_c).toFixed(1);
    $('mMinutes').value=p.minutes;
    $('mRhOn').checked=!!p.rh_finish;
    $('mRhTarget').value=p.rh_target.toFixed(0);
    $('mRhTarget').disabled=!p.rh_finish;
    $('mKeepDry').checked=!!p.keep_dry;
  }
  $('profModal').classList.add('open');
  setTimeout(()=>$('mLabel').focus(),50);
}
function closeProfileModal(){$('profModal').classList.remove('open');}
function showModalErr(msg){$('mErr').textContent=msg;$('mErr').style.display='block';}
async function saveModalProfile(){
  const label=$('mLabel').value.toUpperCase().replace(/[^A-Z0-9]/g,'');
  const targetC=Math.round(temperatureToC(Number($('mTarget').value))*10)/10;
  const minutes=parseInt($('mMinutes').value,10);
  const rhOn=$('mRhOn').checked?1:0;
  const rh=Math.round(Number($('mRhTarget').value)*10)/10;
  const kd=$('mKeepDry').checked?1:0;
  if(!label||label.length>6){showModalErr(tr('nameHint'));return;}
  if(!Number.isFinite(targetC)||targetC<35||targetC>maxTempC){
    showModalErr(`${temperatureFromC(35).toFixed(0)}–${temperatureFromC(maxTempC).toFixed(0)} ${temperatureUnitSymbol()}`);return;
  }
  if(!Number.isFinite(minutes)||minutes<30||minutes>1440){showModalErr('30–1440 min');return;}
  if(rhOn&&(!Number.isFinite(rh)||rh<5||rh>60)){showModalErr('RH 5–60 %');return;}
  const slot=editingSlot<0?presetData.length:editingSlot;
  if(slot>=12){showModalErr('Max 12');return;}
  try{
    const r=await fetch(`/api/preset?slot=${slot}&label=${encodeURIComponent(label)}&target=${targetC}&minutes=${minutes}&rh_finish=${rhOn}&rh_target=${rh}&keep_dry=${kd}`,{method:'POST'});
    if(!r.ok){showModalErr(tr('presetSaveFailed'));return;}
    closeProfileModal();
    upd();
  }catch(e){showModalErr(tr('presetSaveFailed'));}
}
async function deleteProfile(slot){
  const p=presetData[slot];
  if(!p||presetData.length<=1)return;
  if(!confirm(`${tr('deleteConfirm')} (${p.label})`))return;
  const r=await fetch(`/api/preset_delete?slot=${slot}`,{method:'POST'});
  if(!r.ok){alert(tr('presetDeleteFailed'));return;}
  upd();
}
function renderPresets(p){
  presetData=p.presets||[];
  $('profCount').textContent=`${presetData.length} / 12`;
  $('addProfBtn').disabled=presetData.length>=12;
  const u=temperatureUnitSymbol();
  [0,1].forEach(z=>{
    const cur=lastZones[z]||{};
    $('presetButtons'+z).innerHTML=presetData.map((it,i)=>{
      const match=cur.active&&(!cur.source||cur.source==='PRESET')&&Math.abs(cur.target_c-it.target_c)<0.3;
      const rhTxt=it.rh_finish?` · ≤${it.rh_target.toFixed(0)}%${it.keep_dry?' ∞':''}`:'';
      return `<button class="qbtn${match?' act':''}" onclick="goPreset(${z},${i})">${it.label}<span>${temperatureFromC(it.target_c).toFixed(0)}${u} · ${fmtDur(it.minutes)}${rhTxt}</span></button>`;
    }).join('');
  });
  $('profGrid').innerHTML=presetData.map((it,i)=>`
    <div class="pitem">
      <div class="pitem-top">
        <span class="pitem-name">${it.label}</span>
        ${it.rh_finish?`<span class="pill run">${tr('rhFinishShort')} ${it.rh_target.toFixed(0)}%${it.keep_dry?' ∞':''}</span>`:''}
      </div>
      <div class="pitem-meta">${temperatureFromC(it.target_c).toFixed(1)} ${u} · ${fmtDur(it.minutes)}</div>
      <div class="pitem-acts">
        <button class="sec sm" onclick="openProfileModal(${i})">${tr('edit')}</button>
        <button class="danger" ${presetData.length<=1?`disabled title="${tr('lastOneHint')}"`:''} onclick="deleteProfile(${i})">${tr('del')}</button>
      </div>
    </div>`).join('');
}
function saveCal(z){
  const t=temperatureDeltaToC(Number($('tCal'+z).value)), rh=$('rhCal'+z).value;
  fetch(`/api/cal?zone=${z}&temp_offset=${t}&rh_offset=${rh}`,{method:'POST'}).then(async r=>{
    if(!r.ok){alert(tr('calibrationFailed'));return;}
    upd();
  });
}
function setAuto(z){
  const en=$('auEn'+z).checked?1:0, rh=$('auRh'+z).value, t=temperatureToC(Number($('auT'+z).value));
  fetch(`/api/auto?zone=${z}&enable=${en}&rh=${rh}&target=${t}`,{method:'POST'}).then(upd);
}
let isStandby=false;
function setStandby(en){
  fetch(`/api/standby?enable=${en?1:0}`,{method:'POST'}).then(upd);
}
function toggleStandby(){setStandby(isStandby?0:1);}
async function upd(){
  try{
    const [d,p]=await Promise.all([
      fetch('/api/status').then(r=>r.json()),
      fetch('/api/presets').then(r=>r.json())
    ]);
    setLocaleFromDevice(d.language);
    setTemperatureUnitFromDevice(d.unit);
    maxTempC=d.max_t||70;
    lastZones=d.zones||[{},{}];
    renderPresets(p);
    $('lnk').textContent=d.online?tr('gd32Online'):tr('gd32Offline');
    $('lnk').className='pill '+(d.online?'ok':'err');
    $('rssi').textContent=d.ap_mode?'AP':(d.wifi_rssi+' dBm');
    if(d.fw_ver) $('fwVer').textContent=d.fw_ver;
    $('updBanner').className='upd-banner'+(d.update_avail?' show':'');
    if(d.update_avail) $('updText').textContent=`${d.fw_ver||''} → ${d.latest_ver||''}`;
    isStandby=!!d.standby;
    $('stbBanner').className='upd-banner'+(isStandby?' show':'');
    $('stbBtn').textContent=tr(isStandby?'wakeUp':'standby');
    $('stbBtn').className=isStandby?'on':'';
    $('hiBadge').style.display=d.hi_temp?'inline-flex':'none';
    d.zones.forEach((z,i)=>{
      $('inT'+i).min=temperatureFromC(30).toFixed(0);
      $('inT'+i).max=temperatureFromC(maxTempC).toFixed(0);
      $('auT'+i).min=temperatureFromC(35).toFixed(0);
      $('auT'+i).max=temperatureFromC(maxTempC).toFixed(0);
      const isF=temperatureUnitSymbol()==='°F';
      $('tCal'+i).min=isF?-9:-5;$('tCal'+i).max=isF?9:5;$('tCal'+i).step=isF?0.2:0.1;
      $('t'+i).textContent=temperatureFromC(z.temp_c).toFixed(1);
      $('rh'+i).textContent=z.rh_pct.toFixed(0);
      $('tgt'+i).textContent=z.active?temperatureFromC(z.target_c).toFixed(0):'--';
      $('rem'+i).textContent=z.active?(z.continuous?'∞':fmt(z.remaining_s)):'--';
      const pill=$('statusPill'+i);
      if(z.fault){
        pill.textContent=z.fault<=8?tr(`fault${z.fault}`):tr('faultUnknown');
        pill.className='pill err';
      }else{
        const pk=({PREHEAT:'preheat',DRYING:'drying',RH_FINISH:'rhFinish',HOLD:'hold',IDLE:'ready'})[z.phase]||'ready';
        pill.textContent=tr(pk);
        pill.className='pill '+(z.phase==='PREHEAT'?'heat':(z.phase==='DRYING'||z.phase==='RH_FINISH'?'run':'ok'));
      }
      const srcP=$('srcPill'+i);
      if(z.active&&z.source==='MANUAL'){
        srcP.style.display='inline-flex';
        srcP.className='pill run';
        srcP.textContent=tr('sourceManual');
      }else if(z.active&&z.source==='PRINT'){
        srcP.style.display='inline-flex';
        srcP.className='pill heat';
        srcP.textContent=tr('sourcePrint');
      }else{
        srcP.style.display='none';
      }
      const rhP=$('rhProgPill'+i);
      if(z.rh_finish){
        rhP.style.display='inline-flex';
        rhP.className='pill '+(z.rh_valid?'run':'err');
        rhP.textContent=z.rh_valid?`RH ${z.rh_pct.toFixed(0)} → ≤${z.rh_target.toFixed(0)}%`:tr('sensorUnavailable');
      }else{
        rhP.style.display='none';
      }
      $('ntc'+i).textContent=typeof z.ntc_c==='number'?temperatureFromC(z.ntc_c).toFixed(1):'--';
      $('ptc'+i).textContent=z.ptc?tr('on'):tr('off');
      $('ptcPill'+i).className='pill'+(z.ptc?' heat':'');
      $('fan'+i).textContent=z.fan?tr('on'):tr('off');
      $('fanPill'+i).className='pill'+(z.fan?' ok':'');
      $('stopBtn'+i).className='stop'+(z.active||z.fault?'':' idle');
      if(document.activeElement!==$('auEn'+i)) $('auEn'+i).checked=!!z.auto;
      if(document.activeElement!==$('auRh'+i)) $('auRh'+i).value=z.auto_rh;
      if(document.activeElement!==$('auT'+i)) $('auT'+i).value=temperatureFromC(z.auto_t).toFixed(1);
      if(z.active&&document.activeElement!==$('rhFinish'+i)) $('rhFinish'+i).checked=!!z.rh_finish;
      if(z.active&&document.activeElement!==$('rhTarget'+i)) $('rhTarget'+i).value=z.rh_target;
      if(z.active&&document.activeElement!==$('cont'+i)) $('cont'+i).checked=!!z.continuous;
      if(document.activeElement!==$('tCal'+i)) $('tCal'+i).value=temperatureDeltaFromC(z.temp_cal_offset_c).toFixed(1);
      if(document.activeElement!==$('rhCal'+i)) $('rhCal'+i).value=z.rh_cal_offset_pct.toFixed(1);
    });
  }catch(e){$('lnk').textContent=tr('httpError');$('lnk').className='pill err';}
}
async function loadRhCfg(){
  try{
    const c=await fetch('/api/rh_cfg').then(r=>r.json());
    $('cfgPauseMin').value=(c.pause_s/60).toFixed(1).replace(/\.0$/,'');
    $('cfgHystRh').value=c.hyst_pct;
    $('cfgResumeSec').value=c.resume_s;
  }catch(e){}
}
async function saveRhCfg(){
  const ps=Math.round(Number($('cfgPauseMin').value)*60);
  const hy=Number($('cfgHystRh').value);
  const rs=Math.round(Number($('cfgResumeSec').value));
  const m=$('rhCfgMsg');
  try{
    const r=await fetch(`/api/rh_cfg?pause_s=${ps}&hyst_pct=${hy}&resume_s=${rs}`,{method:'POST'});
    m.style.display='inline-flex';
    m.className='pill '+(r.ok?'ok':'err');
    m.textContent=r.ok?tr('savedOk'):'ERR';
    setTimeout(()=>{m.style.display='none';},2500);
  }catch(e){}
}
let lastHistData=null;
function renderHist(i,h){
  const svg=$('histSvg'+i), meta=$('histMeta'+i);
  if(!svg||!h||!h.z||!h.z[i])return;
  const s=h.z[i], ts=s.t||[], rhs=s.rh||[], ps=s.p||[], n=ts.length;
  if(n<2){svg.innerHTML='<text x="180" y="58" text-anchor="middle" fill="#8b949e" font-size="11">--</text>';meta.textContent='';return;}
  const u=temperatureUnitSymbol();
  const td=ts.map(v=>temperatureFromC(v));
  const tMin=Math.floor(Math.min(...td)-2), tMax=Math.ceil(Math.max(...td)+2);
  const tSpan=Math.max(1,tMax-tMin);
  const W=360, H=110, pad=6;
  const X=k=>pad+(k/(n-1))*(W-2*pad);
  const YT=v=>H-pad-((v-tMin)/tSpan)*(H-2*pad);
  const YR=v=>H-pad-(Math.max(0,Math.min(100,v))/100)*(H-2*pad);
  let holdRects='';
  const stepW=(W-2*pad)/(n-1);
  for(let k=0;k<n;k++){
    if(ps[k]===4){holdRects+=`<rect x="${(X(k)-stepW/2).toFixed(1)}" y="0" width="${(stepW+0.5).toFixed(1)}" height="${H}" fill="rgba(63,185,80,0.14)"/>`;}
  }
  const tPts=td.map((v,k)=>`${X(k).toFixed(1)},${YT(v).toFixed(1)}`).join(' ');
  const rPts=rhs.map((v,k)=>`${X(k).toFixed(1)},${YR(v).toFixed(1)}`).join(' ');
  svg.innerHTML=`${holdRects}<polyline fill="none" stroke="#f0883e" stroke-width="2" points="${tPts}"/><polyline fill="none" stroke="#58a6ff" stroke-width="2" points="${rPts}"/>`;
  meta.innerHTML=`<span style="color:#f0883e">● ${Math.min(...td).toFixed(1)}–${Math.max(...td).toFixed(1)} ${u}</span><span style="color:#58a6ff">● ${Math.min(...rhs)}–${Math.max(...rhs)}% RH</span>`;
}
async function loadHistory(){
  try{
    lastHistData=await fetch('/api/history').then(r=>r.json());
    renderHist(0,lastHistData);
    renderHist(1,lastHistData);
  }catch(e){}
}
async function importCfgFile(inp){
  const f=inp.files&&inp.files[0];
  inp.value='';
  if(!f)return;
  const msg=$('impMsg');
  const show=(ok,txt)=>{msg.style.display='inline-flex';msg.className='pill '+(ok?'ok':'err');msg.textContent=txt;};
  try{
    const d=JSON.parse(await f.text());
    if(!d||typeof d!=='object'||!Array.isArray(d.presets)||d.presets.length<1||d.presets.length>12){
      show(false,tr('importInvalid'));return;
    }
    let fails=0, skipped=0;
    const post=async u=>{const r=await fetch(u,{method:'POST'});if(!r.ok)fails++;return r.ok;};
    if(typeof d.language==='string') await post(`/api/language?lang=${encodeURIComponent(d.language)}`);
    if(d.unit==='C'||d.unit==='F') await post(`/api/unit?unit=${encodeURIComponent(d.unit)}`);
    if(d.rh_cfg&&typeof d.rh_cfg==='object'){
      await post(`/api/rh_cfg?pause_s=${encodeURIComponent(d.rh_cfg.pause_s)}&hyst_pct=${encodeURIComponent(d.rh_cfg.hyst_pct)}&resume_s=${encodeURIComponent(d.rh_cfg.resume_s)}`);
    }
    if(Array.isArray(d.cal)){
      for(let i=0;i<Math.min(2,d.cal.length);i++){
        const c=d.cal[i]||{};
        await post(`/api/cal?zone=${i}&temp_offset=${encodeURIComponent(c.temp_offset_c||0)}&rh_offset=${encodeURIComponent(c.rh_offset_pct||0)}`);
      }
    }
    if(Array.isArray(d.auto)){
      for(let i=0;i<Math.min(2,d.auto.length);i++){
        const a=d.auto[i]||{};
        await post(`/api/auto?zone=${i}&enable=${a.enabled?1:0}&rh=${encodeURIComponent(a.rh_start||25)}&target=${encodeURIComponent(a.target_c||60)}&minutes=${encodeURIComponent(a.max_mins||180)}`);
      }
    }
    let applied=0;
    for(let i=0;i<d.presets.length;i++){
      const p=d.presets[i]||{};
      if(Number(p.target_c)>maxTempC){skipped++;continue;}
      const ok=await post(`/api/preset?slot=${applied}&label=${encodeURIComponent(p.label||'')}&target=${encodeURIComponent(p.target_c)}&minutes=${encodeURIComponent(p.minutes)}&rh_finish=${p.rh_finish?1:0}&rh_target=${encodeURIComponent(p.rh_target||20)}&keep_dry=${p.keep_dry?1:0}`);
      if(ok) applied++;
    }
    if(applied>0) await post(`/api/preset_count?count=${applied}`);
    if(fails){show(false,`${tr('importFailed')} (${fails})`);}
    else if(skipped){show(true,`${tr('importOk')} (${applied}, ${skipped} ${tr('importSkipped')})`);}
    else{show(true,`${tr('importOk')} (${applied})`);}
    await upd();
    await loadRhCfg();
  }catch(e){show(false,tr('importInvalid'));}
}
upd();
loadRhCfg();
setInterval(upd,2000);
setInterval(loadHistory,30000);
</script></body></html>
)HTML";

/* ==================== SETUP & LOOP ==================== */
void setup() {
    Serial.begin(115200);
    pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
    DryerSerial.begin(UART_BAUD, SERIAL_8N1, PIN_UART_RX, PIN_UART_TX);

    load_config();
    load_auto_cfg();
    load_sensor_cal_cfg();
    load_preset_cfg();
    mqtt.setCallback(mqtt_on_message);
    apply_mqtt_settings();

    server.on("/update", HTTP_GET, []() {
        server.send(200, "text/html",
            "<!doctype html><html lang='cs'><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title data-i18n='firmwareUpdate'>Firmware update</title>"
            "<style>*{box-sizing:border-box}body{font-family:system-ui,-apple-system,sans-serif;background:#0d1117;color:#e6edf3;max-width:520px;margin:0 auto;padding:18px 14px}"
            ".top{display:flex;justify-content:space-between;align-items:center;gap:10px;margin-bottom:14px}"
            ".top h1{font-size:1.15em;margin:0}.nav{display:flex;gap:10px;font-size:.88em}"
            ".card{background:#161b22;border:1px solid #2a313c;border-radius:14px;padding:16px;margin-bottom:12px}"
            ".row2{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-bottom:12px}"
            ".kv{display:flex;justify-content:space-between;align-items:center;padding:6px 0;font-size:.9em;border-bottom:1px solid #2a313c}"
            ".kv:last-of-type{border-bottom:0}.mut{color:#8b949e}"
            ".pill{display:inline-block;padding:3px 9px;border-radius:999px;font-size:.78em;font-weight:700;background:#0d1117;border:1px solid #30363d;color:#8b949e}"
            ".pill.ok{color:#56d364;border-color:rgba(46,160,67,.4);background:rgba(46,160,67,.12)}"
            ".pill.warn{color:#ffa657;border-color:rgba(240,136,62,.45);background:rgba(240,136,62,.14)}"
            ".pill.err{color:#ff7b72;border-color:rgba(248,81,73,.45);background:rgba(248,81,73,.14)}"
            "label{display:block;font-size:.8em;color:#8b949e}select,input[type=file]{width:100%;background:#0d1117;color:#e6edf3;border:1px solid #30363d;border-radius:8px;padding:8px 10px;margin-top:4px}"
            "button,.btn{display:block;text-align:center;background:#238636;color:#fff;border:0;border-radius:8px;padding:10px 14px;font-weight:600;cursor:pointer;width:100%;margin-top:10px;font-size:.93em;text-decoration:none}"
            "button:disabled{opacity:.5;cursor:not-allowed}"
            ".btn.sec,button.sec{background:#21262d;border:1px solid #30363d;color:#e6edf3}"
            ".btn.warn{background:#f0883e;color:#0d1117}"
            ".prog-box{display:none;margin-top:14px;padding:12px;border-radius:10px;background:#0d1117;border:1px solid #30363d}"
            ".prog-box.show{display:block}"
            ".bar{height:12px;background:#21262d;border-radius:999px;overflow:hidden;margin:8px 0}"
            ".bar>div{height:100%;width:0%;background:linear-gradient(90deg,#2ea043,#58a6ff);transition:width .2s}"
            ".bar.ok>div{background:#2ea043}.bar.err>div{background:#da3633}"
            ".pmeta{display:flex;justify-content:space-between;font-size:.82em;color:#8b949e;font-variant-numeric:tabular-nums}"
            ".pmsg{font-size:.9em;font-weight:600;margin-bottom:4px}"
            ".pmsg.ok{color:#56d364}.pmsg.err{color:#ff7b72}.pmsg.warn{color:#ffa657}"
            "a{color:#58a6ff;text-decoration:none}h2{font-size:.98em;margin:0 0 10px}</style></head><body>"
            "<div class='top'><h1 data-i18n='firmwareUpdate'>Firmware update</h1>"
            "<div class='nav'><a href='/' data-i18n='dashboard'>Dashboard</a><a href='/setup' data-i18n='setup'>Settings</a></div></div>"
            "<div class='card'><div class='row2'>"
            "<label><span data-i18n='lang'>Language</span><select data-lang-select>"
            "<option value='cs'>Čeština</option><option value='en'>English</option>"
            "<option value='de'>Deutsch</option><option value='pl'>Polski</option>"
            "<option value='sk'>Slovenčina</option><option value='ru'>Русский</option>"
            "<option value='fr'>Français</option><option value='es'>Español</option></select></label>"
            "<label><span data-i18n='temperatureUnit'>Temperature unit</span>"
            "<select data-unit-select><option value='C'>°C</option><option value='F'>°F</option></select></label></div>"
            "<div class='kv'><span class='mut' data-i18n='currentVersion'>Current version</span><b id='curVer'>--</b></div>"
            "<div class='kv'><span class='mut' data-i18n='latestVersion'>Latest version</span><b id='latVer'>--</b></div>"
            "<div style='margin-top:10px'><span id='updState' class='pill'>--</span></div>"
            "<div id='dlLinks' style='display:none'>"
            "<button id='instBtn' type='button' onclick='installUpd()' data-i18n='installUpdate' style='margin-bottom:8px'>Download &amp; install</button>"
            "<a id='dlAsset' class='btn warn' target='_blank' rel='noopener' data-i18n='downloadOta'>Download OTA (.bin)</a>"
            "<a id='dlRel' class='btn sec' target='_blank' rel='noopener' data-i18n='openRelease'>Open release</a></div>"
            "<button id='chkBtn' class='sec' type='button' onclick='checkUpd()' data-i18n='checkUpdates'>Check for updates</button></div>"
            "<div class='card'><h2 data-i18n='manualUploadTitle'>Upload firmware (.bin)</h2>"
            "<form id='fwForm' method='POST' action='/update' enctype='multipart/form-data' onsubmit='return startOta(event)'>"
            "<input id='fwFile' type='file' name='fw' accept='.bin' required>"
            "<button id='upBtn' type='submit' data-i18n='upload'>Upload</button></form>"
            "<div id='progBox' class='prog-box'>"
            "<div id='pMsg' class='pmsg'>--</div>"
            "<div id='pBarWrap' class='bar'><div id='pBar'></div></div>"
            "<div class='pmeta'><span id='pPct'>0%</span><span id='pBytes'></span></div>"
            "<a id='backBtn' class='btn sec' href='/' style='display:none;margin-top:12px' data-i18n='backToDashboard'>Back to dashboard</a>"
            "</div></div>"
            "<script src='/lang.js'></script><script>"
            "function $(id){return document.getElementById(id);}"
            "function renderUpd(u){"
            "$('curVer').textContent=u.fw_ver||'--';"
            "$('latVer').textContent=u.latest_ver||'--';"
            "const st=$('updState'),dl=$('dlLinks'),a=$('dlAsset'),r=$('dlRel');"
            "if(u.error==='wifi_required'){st.textContent=tr('wifiRequired');st.className='pill err';dl.style.display='none';}"
            "else if(u.error){st.textContent=tr('updateCheckFailed')+' ('+u.error+')';st.className='pill err';dl.style.display='none';}"
            "else if(!u.checked){st.textContent=tr('notCheckedYet');st.className='pill';dl.style.display='none';}"
            "else if(u.update_avail){st.textContent=tr('updateAvailable');st.className='pill warn';dl.style.display='block';"
            "$('instBtn').style.display=u.asset_url?'block':'none';"
            "a.style.display=u.asset_url?'block':'none';if(u.asset_url)a.href=u.asset_url;"
            "r.href=u.release_url||'#';}"
            "else{st.textContent=tr('upToDate');st.className='pill ok';dl.style.display='none';}}"
            "async function loadUpd(){try{const u=await(await fetch('/api/update_info')).json();renderUpd(u);}catch(e){}}"
            "async function checkUpd(){const b=$('chkBtn');b.disabled=true;b.textContent=tr('checkingUpdates');"
            "try{const u=await(await fetch('/api/update_check',{method:'POST'})).json();renderUpd(u);}catch(e){}"
            "b.disabled=false;b.textContent=tr('checkUpdates');}"
            "async function installUpd(){"
            "$('instBtn').disabled=true;$('chkBtn').disabled=true;$('upBtn').disabled=true;$('fwFile').disabled=true;$('backBtn').style.display='none';"
            "setProg(tr('downloadingFw'),'',50,'');"
            "try{const r=await fetch('/api/update_install',{method:'POST'});let res=null;try{res=await r.json();}catch(e){}"
            "if(r.ok&&res&&res.ok){setProg(tr('verifyingReboot'),'warn',100,'');setTimeout(()=>pollBackOnline(0),3000);return;}"
            "const err=(res&&res.error)||('HTTP '+r.status);"
            "setProg(err==='dryer_active'?tr('stopBeforeUpdate'):(tr('updateFailed')+': '+err),'err',0,'');"
            "}catch(e){setProg(tr('updateFailed'),'err',0,'');}"
            "$('instBtn').disabled=false;$('chkBtn').disabled=false;$('upBtn').disabled=false;$('fwFile').disabled=false;}"
            "function setProg(msg,cls,pct,detail){"
            "$('progBox').className='prog-box show';"
            "$('pMsg').textContent=msg;$('pMsg').className='pmsg'+(cls?' '+cls:'');"
            "$('pBarWrap').className='bar'+(cls==='ok'?' ok':(cls==='err'?' err':''));"
            "$('pBar').style.width=pct+'%';$('pPct').textContent=Math.round(pct)+'%';$('pBytes').textContent=detail||'';}"
            "function pollBackOnline(tries){"
            "setProg(tr('waitingReconnect'),'warn',100,tries>0?tries+'s':'');"
            "fetch('/api/status',{cache:'no-store'}).then(r=>{if(!r.ok)throw 0;return r.json();}).then(d=>{"
            "setProg(tr('updateComplete')+(d.fw_ver?' ('+d.fw_ver+')':'')+' '+tr('redirecting'),'ok',100,'');"
            "$('backBtn').style.display='block';"
            "setTimeout(()=>{location.href='/';},2000);"
            "}).catch(()=>{if(tries>90){setProg(tr('updateFailed'),'err',100,'');$('upBtn').disabled=false;$('fwFile').disabled=false;$('backBtn').style.display='block';return;}"
            "setTimeout(()=>pollBackOnline(tries+2),2000);});}"
            "function startOta(ev){"
            "ev.preventDefault();const f=$('fwFile').files[0];"
            "if(!f){setProg(tr('selectFileFirst'),'err',0,'');return false;}"
            "if(f.size<1024){setProg(tr('invalidFwFile'),'err',0,'');return false;}"
            "$('upBtn').disabled=true;$('fwFile').disabled=true;$('chkBtn').disabled=true;$('backBtn').style.display='none';"
            "const fd=new FormData();fd.append('fw',f,f.name);"
            "const xhr=new XMLHttpRequest();xhr.open('POST','/update?ajax=1',true);"
            "setProg(tr('uploadingFw'),'',0,'0.0 / '+(f.size/1048576).toFixed(2)+' MB');"
            "xhr.upload.onprogress=e=>{if(e.lengthComputable){const p=(e.loaded/e.total)*100;"
            "const det=(e.loaded/1048576).toFixed(2)+' / '+(e.total/1048576).toFixed(2)+' MB';"
            "setProg(p>=100?tr('verifyingReboot'):tr('uploadingFw'),p>=100?'warn':'',p,det);}};"
            "xhr.onload=()=>{let res=null;try{res=JSON.parse(xhr.responseText);}catch(e){}"
            "if(xhr.status===200&&res&&res.ok){setProg(tr('verifyingReboot'),'warn',100,'');setTimeout(()=>pollBackOnline(0),3000);}"
            "else{const err=(res&&res.error)||xhr.statusText||('HTTP '+xhr.status);"
            "setProg(tr('updateFailed')+': '+err,'err',0,'');$('upBtn').disabled=false;$('fwFile').disabled=false;$('chkBtn').disabled=false;}};"
            "xhr.onerror=()=>{setProg(tr('updateFailed'),'err',0,'');$('upBtn').disabled=false;$('fwFile').disabled=false;$('chkBtn').disabled=false;};"
            "xhr.send(fd);return false;}"
            "window.onLanguageChanged=loadUpd;"
            "initLanguage().then(loadUpd);</script></body></html>");
    });

    server.on("/update", HTTP_POST,
        []() {
            bool ok = g_ota_ok && g_ota_bytes > 0u && !Update.hasError();
            if (server.hasArg("ajax")) {
                String json = ok ? "{\"ok\":true}"
                                 : (String("{\"ok\":false,\"error\":\"") +
                                    json_escape(g_ota_err.length() ? g_ota_err : String(Update.errorString())) +
                                    "\"}");
                server.send(ok ? 200 : 500, "application/json", json);
            } else {
                server.send(ok ? 200 : 500, "text/html",
                    String("<!doctype html><html lang='cs'><head><meta charset='utf-8'>"
                           "<meta name='viewport' content='width=device-width,initial-scale=1'>") +
                    (ok ? "<meta http-equiv='refresh' content='8;url=/'>" : "") +
                    "<style>body{font-family:system-ui,sans-serif;background:#0d1117;color:#e6edf3;display:flex;align-items:center;justify-content:center;min-height:100vh;margin:0;padding:16px}"
                    ".card{background:#161b22;border:1px solid #2a313c;border-radius:14px;padding:24px;max-width:420px;width:100%;text-align:center}"
                    "a{display:inline-block;margin-top:14px;background:#238636;color:#fff;text-decoration:none;padding:9px 16px;border-radius:8px;font-weight:600}</style></head><body>"
                    "<div class='card'><p>" +
                    (ok ? String("OK — restarting ESP32…") : (String("Update failed: ") + html_escape(g_ota_err.length() ? g_ota_err : String(Update.errorString())))) +
                    "</p><a href='/'>Dashboard</a></div></body></html>");
            }
            if (ok) {
                delay(800);
                ESP.restart();
            }
        },
        []() {
            HTTPUpload &up = server.upload();
            if (up.status == UPLOAD_FILE_START) {
                stop_all();
                g_ota_ok = false;
                g_ota_bytes = 0u;
                g_ota_err = "";
                if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
                    g_ota_err = Update.errorString();
                    Serial.printf("[OTA] Update.begin failed: %s\n", g_ota_err.c_str());
                }
            } else if (up.status == UPLOAD_FILE_WRITE) {
                if (g_ota_err.length() == 0) {
                    size_t w = Update.write(up.buf, up.currentSize);
                    if (w != up.currentSize) {
                        g_ota_err = Update.errorString();
                        Serial.printf("[OTA] Update.write failed: %s\n", g_ota_err.c_str());
                    } else {
                        g_ota_bytes += w;
                    }
                }
            } else if (up.status == UPLOAD_FILE_END) {
                if (g_ota_err.length() == 0 && g_ota_bytes > 0u) {
                    if (Update.end(true)) {
                        g_ota_ok = true;
                    } else {
                        g_ota_err = Update.errorString();
                        Serial.printf("[OTA] Update.end failed: %s\n", g_ota_err.c_str());
                    }
                } else {
                    Update.abort();
                    if (g_ota_err.length() == 0) g_ota_err = "empty_file";
                }
            } else if (up.status == UPLOAD_FILE_ABORTED) {
                Update.abort();
                g_ota_ok = false;
                g_ota_err = "upload_aborted";
                Serial.println("[OTA] Upload aborted");
            }
        });

    server.on("/", HTTP_GET, []() {
        if (g_ap_active && WiFi.status() != WL_CONNECTED) handle_setup_get();
        else server.send_P(200, "text/html", INDEX_HTML);
    });
    server.on("/setup", HTTP_GET, handle_setup_get);
    server.on("/setup", HTTP_POST, handle_setup_post);
    server.on("/lang.js", HTTP_GET, []() {
        server.send_P(200, "application/javascript", LANGUAGE_SCRIPT);
    });
    server.on("/api/scan", HTTP_GET, handle_api_scan);
    server.on("/api/update_info", HTTP_GET, send_update_info_json);
    server.on("/api/update_check", HTTP_POST, handle_api_update_check);
    server.on("/api/update_install", HTTP_POST, handle_api_update_install);
    server.on("/api/language", HTTP_ANY, handle_api_language);
    server.on("/api/unit", HTTP_ANY, handle_api_temperature_unit);
    server.on("/api/status", HTTP_GET, send_status_json);
    server.on("/api/presets", HTTP_GET, send_presets_json);
    server.on("/api/history", HTTP_GET, send_history_json);
    server.on("/api/rh_cfg", HTTP_ANY, handle_api_rh_cfg);
    server.on("/api/export", HTTP_GET, send_export_json);
    server.on("/api/set", HTTP_ANY, handle_api_set);
    server.on("/api/cal", HTTP_ANY, handle_api_calibration);
    server.on("/api/preset", HTTP_ANY, handle_api_preset);
    server.on("/api/preset_count", HTTP_ANY, handle_api_preset_count);
    server.on("/api/preset_delete", HTTP_ANY, handle_api_preset_delete);
    server.on("/api/stop", HTTP_ANY, handle_api_stop);
    server.on("/api/standby", HTTP_ANY, handle_api_standby);
    server.on("/api/auto", HTTP_ANY, handle_api_auto);
    server.onNotFound([]() {
        if (g_ap_active && WiFi.status() != WL_CONNECTED) handle_setup_get();
        else server.send(404, "text/plain", "Not found");
    });
    uint32_t now = millis();
    g_last_ping_ms = g_last_stat_ms = g_last_1s_ms = g_last_ver_ms = now;
    begin_sta_connect(now);
    server.begin();
}

void loop() {
    uint32_t now = millis();

    poll_boot_button(now);
    poll_gd32_uart(now);

    if (!g_mcu_flashing) {
        if (!gd32_is_online(now)) {
            g_hitemp_synced = false;
            g_standby_synced = false;
            g_sensor_cal_synced = false;
            g_preset_synced = false;
            g_preset_sync_idx = 0u;
            g_lcd_language_synced = false;
            g_lcd_unit_synced = false;
            g_rhcfg_synced = false;
        } else if ((now - g_last_sync_ms) >= 50u) {
            if (!g_hitemp_synced) {
                gd32_sync_hitemp();
                g_last_sync_ms = now;
            } else if (!g_standby_synced) {
                gd32_send(g_standby ? "STANDBY 1" : "STANDBY 0");
                g_standby_synced = true;
                g_last_sync_ms = now;
            } else if (!g_sensor_cal_synced) {
                sync_sensor_calibration();
                g_last_sync_ms = now;
            } else if (!g_preset_synced) {
                sync_next_preset_step();
                g_last_sync_ms = now;
            } else if (!g_lcd_language_synced) {
                sync_lcd_language();
                g_last_sync_ms = now;
            } else if (!g_lcd_unit_synced) {
                sync_lcd_temperature_unit();
                g_last_sync_ms = now;
            } else if (!g_rhcfg_synced) {
                gd32_sync_rhcfg();
                g_last_sync_ms = now;
            }
        }

        uint32_t ping_iv = g_standby ? 3000u : PING_INTERVAL_MS;
        uint32_t stat_iv = g_standby ? 3000u : STAT_INTERVAL_MS;
        if ((now - g_last_ping_ms) >= ping_iv) {
            g_last_ping_ms = now;
            gd32_send("PING");
        }

        if ((now - g_last_stat_ms) >= stat_iv) {
            g_last_stat_ms = now;
            gd32_send("STAT");
        }

        if (!g_mcu_ver_checked && g_has_stat && (now - g_last_ver_ms) >= 3000u) {
            g_last_ver_ms = now;
            gd32_send("VER");
        }
    }

    if ((now - g_last_1s_ms) >= 1000u) {
        g_last_1s_ms += 1000u;
        for (uint8_t ch = 0; ch < 2u; ch++) {
            if (!g_plan[ch].active) continue;

            if (g_plan[ch].gd32_managed) {
                if ((now - g_plan[ch].last_push_ms) >= (TTL_REFRESH_STEP_S * 1000u)) {
                    g_plan[ch].last_push_ms = now;
                    gd32_push_zone(ch, g_plan[ch].target_c, GD32_LEASE_TTL_S,
                                   g_plan[ch].fan_on);
                }
                continue;
            }

            if (g_plan[ch].remaining_s > 0) g_plan[ch].remaining_s--;
            if (g_plan[ch].remaining_s == 0) {
                stop_zone(ch, g_auto[ch].running);
            } else if ((now - g_plan[ch].last_push_ms) >= (TTL_REFRESH_STEP_S * 1000u)) {
                g_plan[ch].last_push_ms = now;
                uint32_t lease = (g_plan[ch].remaining_s > GD32_LEASE_TTL_S)
                                 ? GD32_LEASE_TTL_S : g_plan[ch].remaining_s;
                gd32_push_zone(ch, g_plan[ch].target_c, lease, g_plan[ch].fan_on);
            }
        }
    }

    auto_dry_tick(now);

    if (g_ap_active) {
        dnsServer.processNextRequest();
    }
    server.handleClient();

    if (WiFi.status() == WL_CONNECTED) {
        g_sta_connecting = false;
        stop_setup_ap_if_connected();
        if (!g_net_started) {
            MDNS.begin(g_cfg.hostname.c_str());
            ArduinoOTA.setHostname(g_cfg.hostname.c_str());
            if (g_cfg.ota_pass.length() > 0) ArduinoOTA.setPassword(g_cfg.ota_pass.c_str());
            ArduinoOTA.begin();
            g_net_started = true;
            Serial.printf("[WIFI] IP: %s\n", WiFi.localIP().toString().c_str());
        }
        ArduinoOTA.handle();
        mqtt_tick(now);
        if (!g_mcu_flashing && !g_plan[0].active && !g_plan[1].active) {
            if (!g_update.scheduled) {
                g_update.scheduled = true;
                g_update.last_check_ms = now - UPDATE_CHECK_INTERVAL_MS + UPDATE_CHECK_INITIAL_MS;
            } else if ((now - g_update.last_check_ms) >= UPDATE_CHECK_INTERVAL_MS) {
                check_github_update();
            }
        }
    } else if (g_cfg.wifi_ssid.length() > 0) {
        if (g_sta_connecting && (now - g_sta_start_ms) >= WIFI_CONNECT_MS) {
            g_sta_connecting = false;
            start_setup_ap(); /* AP běží vedle STA, takže jde dál konfigurovat */
        }
        if ((now - g_last_wifi_ms) >= 10000u) {
            g_last_wifi_ms = now;
            WiFi.reconnect();
        }
    }
}
