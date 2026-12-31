#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <Update.h>
#include <math.h>
#include "localization.h"

extern const uint8_t mcu_fw_start[] asm("_binary_mcu_fw_bin_start");
extern const uint8_t mcu_fw_end[]   asm("_binary_mcu_fw_bin_end");

static const char *EXPECTED_MCU_VER  = "X4L-1.4.4";
static bool        g_mcu_ver_checked = false;
static bool        g_mcu_flashing    = false;
static bool        g_hitemp_synced   = false;
static bool        g_lcd_language_synced = false;
static bool        g_lcd_unit_synced = false;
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
};

static ZoneStat g_z[2];
static RunPlan  g_plan[2];
static AutoDry  g_auto[2];
static SensorCalibration g_sensor_cal[2];
static PresetConfig g_presets[PRESET_MAX_COUNT];
static uint8_t  g_preset_count = PRESET_DEFAULT_COUNT;
static bool     g_sensor_cal_synced = false;
static bool     g_preset_synced = false;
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
    prefs.end();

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
                              float rh_target_pct) {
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
        default: return "IDLE";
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

static void sync_presets_to_gd32() {
    char cmd[80];
    for (uint8_t i = 0u; i < g_preset_count; i++) {
        const PresetConfig &preset = g_presets[i];
        snprintf(cmd, sizeof(cmd), "PSET %u %s %.1f %lu %u %.1f",
                 (unsigned int)i, preset.label, preset.target_c,
                 (unsigned long)preset.duration_s,
                 preset.rh_finish_enabled ? 1u : 0u, preset.rh_target_pct);
        gd32_send(cmd);
    }
    snprintf(cmd, sizeof(cmd), "PCNT %u", (unsigned int)g_preset_count);
    gd32_send(cmd);
    g_preset_synced = true;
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

static void gd32_push_zone(uint8_t ch, float target_c, uint32_t ttl_s, bool fan_on) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "SETZ %u %.1f %lu %u",
             (unsigned int)ch, target_c, (unsigned long)ttl_s, fan_on ? 1u : 0u);
    gd32_send(cmd);
}

static void gd32_start_cycle(uint8_t ch, float target_c, uint32_t duration_s,
                             bool fan_on, bool rh_finish_enabled, float rh_target_pct) {
    char cmd[96];
    snprintf(cmd, sizeof(cmd), "RUNZ %u %.1f %lu %u %u %.1f",
             (unsigned int)ch, target_c, (unsigned long)duration_s,
             fan_on ? 1u : 0u, rh_finish_enabled ? 1u : 0u, rh_target_pct);
    gd32_send(cmd);
}

static void stop_zone(uint8_t ch, bool keep_auto = false) {
    if (ch >= 2u) return;
    g_plan[ch].active      = false;
    g_plan[ch].target_c    = 0.0f;
    g_plan[ch].remaining_s = 0;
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
                       bool rh_finish_enabled, float rh_target_pct) {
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

    g_plan[ch].active       = true;
    g_plan[ch].target_c     = target_c;
    g_plan[ch].fan_on       = fan_on;
    g_plan[ch].remaining_s  = duration_s;
    g_plan[ch].last_push_ms = millis();
    g_plan[ch].rh_finish_enabled = rh_finish_enabled;
    g_plan[ch].rh_target_pct = rh_target_pct;
    g_plan[ch].gd32_managed = true;

    gd32_start_cycle(ch, g_plan[ch].target_c, duration_s, g_plan[ch].fan_on,
                     rh_finish_enabled, rh_target_pct);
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
        "\"online\":%s,\"link_ok\":%s,\"ap_mode\":%s,\"hi_temp\":%s,\"max_t\":%.0f,\"wifi_rssi\":%d,\"uptime_s\":%lu,\"language\":\"%s\",\"unit\":\"%s\","
        "\"zones\":["
        "{\"id\":0,\"name\":\"L\",\"active\":%s,\"temp_c\":%.1f,\"rh_pct\":%.1f,\"target_c\":%.1f,"
        "\"remaining_s\":%lu,\"gd32_ttl_s\":%lu,\"ptc\":%s,\"fan\":%s,\"fault\":%u,\"fault_str\":\"%s\",\"ntc_c\":%s,"
        "\"phase\":\"%s\",\"rh_finish\":%s,\"rh_target\":%.1f,\"rh_valid\":%s,\"rh_stable_s\":%lu,"
        "\"temp_cal_offset_c\":%.1f,\"rh_cal_offset_pct\":%.1f,"
        "\"auto\":%s,\"auto_rh\":%.0f,\"auto_t\":%.0f},"
        "{\"id\":1,\"name\":\"R\",\"active\":%s,\"temp_c\":%.1f,\"rh_pct\":%.1f,\"target_c\":%.1f,"
        "\"remaining_s\":%lu,\"gd32_ttl_s\":%lu,\"ptc\":%s,\"fan\":%s,\"fault\":%u,\"fault_str\":\"%s\",\"ntc_c\":%s,"
        "\"phase\":\"%s\",\"rh_finish\":%s,\"rh_target\":%.1f,\"rh_valid\":%s,\"rh_stable_s\":%lu,"
        "\"temp_cal_offset_c\":%.1f,\"rh_cal_offset_pct\":%.1f,"
        "\"auto\":%s,\"auto_rh\":%.0f,\"auto_t\":%.0f}"
        "]}",
        online ? "true" : "false", g_link_ok ? "true" : "false",
        g_ap_active ? "true" : "false", g_cfg.hi_temp ? "true" : "false", max_target_c(),
        rssi, (unsigned long)(now / 1000u), g_cfg.language.c_str(),
        g_cfg.fahrenheit ? "F" : "C",
        g_plan[0].active ? "true" : "false", g_z[0].temp_c, g_z[0].rh_pct, g_z[0].target_c,
        (unsigned long)g_plan[0].remaining_s, (unsigned long)g_z[0].ttl_s,
        g_z[0].ptc_on ? "true" : "false", g_z[0].fan_on ? "true" : "false",
        (unsigned int)g_z[0].fault, fault_to_str(g_z[0].fault), ntc[0],
        cycle_phase_to_str(g_z[0].cycle_phase), g_z[0].rh_finish_enabled ? "true" : "false",
        g_z[0].rh_target_pct, g_z[0].rh_valid ? "true" : "false",
        (unsigned long)g_z[0].rh_stable_s,
        g_sensor_cal[0].temp_offset_c, g_sensor_cal[0].rh_offset_pct,
        g_auto[0].enabled ? "true" : "false", g_auto[0].rh_start, g_auto[0].target_c,
        g_plan[1].active ? "true" : "false", g_z[1].temp_c, g_z[1].rh_pct, g_z[1].target_c,
        (unsigned long)g_plan[1].remaining_s, (unsigned long)g_z[1].ttl_s,
        g_z[1].ptc_on ? "true" : "false", g_z[1].fan_on ? "true" : "false",
        (unsigned int)g_z[1].fault, fault_to_str(g_z[1].fault), ntc[1],
        cycle_phase_to_str(g_z[1].cycle_phase), g_z[1].rh_finish_enabled ? "true" : "false",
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
                     "\"minutes\":%lu,\"rh_finish\":%s,\"rh_target\":%.1f}",
                     i == 0u ? "" : ",", (unsigned int)i, preset.label,
                     preset.target_c, (unsigned long)(preset.duration_s / 60u),
                     preset.rh_finish_enabled ? "true" : "false",
                     preset.rh_target_pct);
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
    float temp_c = 0.0f;
    float rh_target = RH_FINISH_DEFAULT_PCT;
    unsigned long dur_s = 0;

    int parsed = sscanf(line, "BTN APPLY %u %f %lu %u %f",
                        &ch, &temp_c, &dur_s, &rh_finish, &rh_target);
    if (parsed == 5 && ch < 2u) {
        start_zone((uint8_t)ch, temp_c, (uint32_t)dur_s, true,
                   rh_finish != 0u, rh_target);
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
                    g_plan[i].active = (phase[i] != 0u);
                    if (g_plan[i].active) {
                        g_plan[i].target_c = tgt[i];
                        g_plan[i].fan_on = (fan[i] != 0u);
                        g_plan[i].rh_finish_enabled = g_z[i].rh_finish_enabled;
                        g_plan[i].rh_target_pct = rh_target[i];
                        if (phase[i] == 1u) {
                            g_plan[i].remaining_s = (uint32_t)cycle_duration[i];
                        } else if (phase[i] == 2u) {
                            g_plan[i].remaining_s = (uint32_t)cycle_remaining[i];
                        } else {
                            g_plan[i].remaining_s = (uint32_t)rh_extension[i];
                        }
                        if (!was_active) g_plan[i].last_push_ms = now_ms;
                    } else {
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
            g_last_rx_ms = now_ms;
            g_has_stat   = true;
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
    g_mcu_flashing    = false;
    g_hitemp_synced   = false;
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
        start_zone((uint8_t)ch, target, (uint32_t)mins * 60u,
                   fan != 0u, false, RH_FINISH_DEFAULT_PCT);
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
            g_pub_dirty = true;
            g_presets_dirty = true;
        }
        return;
    }

    mqtt.loop();

    if (g_pub_dirty || (now_ms - g_last_pub_ms) >= MQTT_PUB_MS) {
        g_last_pub_ms = now_ms;
        g_pub_dirty   = false;
        char body[1280];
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

static void send_status_json() {
    char body[1280];
    build_status_json(body, sizeof(body));
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
}

static void send_presets_json() {
    char body[1536];
    if (!build_presets_json(body, sizeof(body))) {
        server.send(500, "application/json", "{\"error\":\"preset data too large\"}");
        return;
    }
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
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
    if (server.hasArg("seconds"))      duration_s = (uint32_t)server.arg("seconds").toInt();
    else if (server.hasArg("minutes")) duration_s = (uint32_t)server.arg("minutes").toInt() * 60u;
    bool fan = server.hasArg("fan") ? (server.arg("fan").toInt() != 0) : true;

    if (server.hasArg("zone")) {
        String z = server.arg("zone");
        if (z == "0" || z.equalsIgnoreCase("L"))      start_zone(0, target, duration_s, fan, rh_finish, rh_target);
        else if (z == "1" || z.equalsIgnoreCase("R")) start_zone(1, target, duration_s, fan, rh_finish, rh_target);
        else {
            start_zone(0, target, duration_s, fan, rh_finish, rh_target);
            start_zone(1, target, duration_s, fan, rh_finish, rh_target);
        }
    } else {
        start_zone(0, target, duration_s, fan, rh_finish, rh_target);
        start_zone(1, target, duration_s, fan, rh_finish, rh_target);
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
    if (!preset_label_valid(label.c_str()) || target < 35.0f ||
        target > max_target_c() || minutes < 30u || minutes > 1440u ||
        (rh_finish != 0u &&
         (rh_target < RH_FINISH_MIN_PCT || rh_target > RH_FINISH_MAX_PCT))) {
        server.send(400, "application/json", "{\"error\":\"preset values out of range\"}");
        return;
    }
    if (!set_preset_config((uint8_t)slot, label.c_str(), target, minutes * 60u,
                           rh_finish != 0u, rh_target)) {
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
        "<style>body{font-family:system-ui,sans-serif;background:#121417;color:#e6e9ef;max-width:460px;margin:18px auto;padding:0 12px}"
        ".card{background:#1b1f24;border:1px solid #2b313a;border-radius:10px;padding:14px}"
        "label{display:block;font-size:.85em;color:#8b949e;margin-top:8px}"
        "input,select{width:100%;box-sizing:border-box;background:#0d1117;color:#fff;border:1px solid #30363d;border-radius:6px;padding:8px;margin-top:3px}"
        "button{background:#238636;color:#fff;border:0;border-radius:6px;padding:10px 14px;font-weight:600;cursor:pointer;margin-top:12px;width:100%}"
        "button.sec{background:#30363d;margin-top:6px}a{color:#58a6ff}</style></head><body>"
        "<div class='card'><div><strong data-i18n='setupTitle'>Wi-Fi & MQTT setup</strong>"
        "<span style='float:right'><a href='/' data-i18n='dashboard'>Dashboard</a> | "
        "<a href='/update' data-i18n='ota'>Update</a></span></div>"
        "<label><span data-i18n='lang'>Language</span><select data-lang-select>"
        "<option value='cs'>Čeština</option><option value='en'>English</option>"
        "<option value='de'>Deutsch</option><option value='pl'>Polski</option>"
        "<option value='sk'>Slovenčina</option><option value='ru'>Русский</option>"
        "<option value='fr'>Français</option><option value='es'>Español</option>"
        "</select></label>"
        "<label><span data-i18n='temperatureUnit'>Temperature unit</span><select data-unit-select>"
        "<option value='C'>°C</option><option value='F'>°F</option></select></label>"
        "<form method='POST' action='/setup'>"
        "<label><span data-i18n='wifiNetwork'>Wi-Fi network</span>"
        "<select id='netSel' onchange='ssid.value=this.value'><option value='' data-i18n='loadingNetworks'>-- scanning --</option></select></label>"
        "<label><span data-i18n='ssid'>SSID</span><input id='ssid' name='ssid' value='");
    page += html_escape(g_cfg.wifi_ssid);
    page += F("'></label>"
        "<label><span data-i18n='wifiPassword'>Wi-Fi password</span><input type='password' name='pass' value='");
    page += html_escape(g_cfg.wifi_pass);
    page += F("'></label>"
        "<label><span data-i18n='hostname'>Hostname</span><input name='host' value='");
    page += html_escape(g_cfg.hostname);
    page += F("'></label>"
        "<label><span data-i18n='otaPassword'>OTA password</span><input name='ota' value='");
    page += html_escape(g_cfg.ota_pass);
    page += F("'></label>"
        "<label><span data-i18n='mqttBroker'>MQTT broker (blank = disabled)</span><input name='mq_host' value='");
    page += html_escape(g_cfg.mqtt_host);
    page += F("'></label>"
        "<label><span data-i18n='mqttPort'>MQTT port</span><input type='number' name='mq_port' value='");
    page += String(g_cfg.mqtt_port);
    page += F("'></label>"
        "<label><span data-i18n='mqttUser'>MQTT user</span><input name='mq_user' value='");
    page += html_escape(g_cfg.mqtt_user);
    page += F("'></label>"
        "<label><span data-i18n='mqttPassword'>MQTT password</span><input type='password' name='mq_pass' value='");
    page += html_escape(g_cfg.mqtt_pass);
    page += F("'></label>"
        "<label><span data-i18n='mqttBase'>MQTT base topic</span><input name='mq_base' value='");
    page += html_escape(g_cfg.mqtt_base);
    page += F("'></label>"
        "<label style='color:#f85149;margin-top:12px'>"
        "<input type='checkbox' name='hi_temp' value='1' style='width:auto' ");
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
                "<!doctype html><html lang='cs'><meta charset='utf-8'><body>"
                "<p data-i18n='savedConnecting'>Saved; connecting to Wi-Fi…</p>"
                "<a href='/' data-i18n='dashboard'>Dashboard</a>"
                "<select data-lang-select><option value='cs'>Čeština</option><option value='en'>English</option>"
                "<option value='de'>Deutsch</option><option value='pl'>Polski</option>"
                "<option value='sk'>Slovenčina</option><option value='ru'>Русский</option>"
                "<option value='fr'>Français</option><option value='es'>Español</option></select>"
                "<script src='/lang.js'></script><script>initLanguage();</script></body></html>");
}

static const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html><html lang="cs"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Filament Dryer</title>
<style>
body{font-family:system-ui,sans-serif;background:#121417;color:#e6e9ef;max-width:720px;margin:16px auto;padding:0 12px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(300px,1fr));gap:12px}
.card{background:#1b1f24;border:1px solid #2b313a;border-radius:10px;padding:14px}
.row{display:flex;justify-content:space-between;align-items:center;gap:8px;margin:6px 0}
.big{font-size:1.9em;font-weight:700}.mut{color:#8b949e;font-size:.88em}
.ok{color:#3fb950}.err{color:#f85149}
.badge{background:#da3633;color:#fff;font-size:.75em;font-weight:700;padding:2px 6px;border-radius:4px;margin-left:6px;display:none}
button{background:#238636;color:#fff;border:0;border-radius:6px;padding:8px 10px;font-weight:600;cursor:pointer}
button.sec{background:#30363d}button.stop{background:#da3633;width:100%;margin-top:8px}
input{background:#0d1117;color:#fff;border:1px solid #30363d;border-radius:6px;padding:6px;width:68px}
a{color:#58a6ff;text-decoration:none}
</style></head><body>
<div class="row"><strong data-i18n="appTitle">Filament Dryer</strong><span id="hiBadge" class="badge" data-i18n="highTemp">HIGH TEMP</span><span id="lnk" class="mut">...</span><span class="mut"><span data-i18n="wifi">Wi-Fi</span>: <b id="rssi">--</b> dBm | <a href="/setup" data-i18n="setup">Settings</a> | <select data-lang-select aria-label="Language"><option value="cs">Čeština</option><option value="en">English</option><option value="de">Deutsch</option><option value="pl">Polski</option><option value="sk">Slovenčina</option><option value="ru">Русский</option><option value="fr">Français</option><option value="es">Español</option></select> <label><span data-i18n="temperatureUnit">Temperature unit</span> <select data-unit-select><option value="C">°C</option><option value="F">°F</option></select></label></span></div>
<div class="grid" id="zones"></div>
<div class="card" style="margin-top:12px">
  <div class="row"><strong data-i18n="profiles">Programmable profiles</strong>
    <label class="mut"><span data-i18n="count">Count</span> <select id="presetCount">
      <option>1</option><option>2</option><option>3</option><option selected>4</option>
      <option>5</option><option>6</option><option>7</option><option>8</option>
      <option>9</option><option>10</option><option>11</option><option>12</option>
    </select></label>
    <button class="sec" onclick="savePresetCount()" data-i18n="saveCount">Save count</button>
  </div>
  <div id="presetSettings"></div>
</div>
<button class="stop" onclick="fetch('/api/stop',{method:'POST'}).then(upd)" data-i18n="stopAll">STOP ALL</button>
<script src="/lang.js"></script>
<script>
const $=id=>document.getElementById(id);
let presetData=[], presetCount=4;
$('zones').innerHTML=[0,1].map(i=>`
<div class="card">
  <div class="row"><strong data-i18n="${i?'right':'left'}">${i?'Right chamber (R)':'Left chamber (L)'}</strong><span id="flt${i}" class="mut">NO FAULT</span></div>
  <div class="row"><div class="big"><span id="t${i}">--</span> <span data-temperature-unit>°C</span></div><div class="big"><span id="rh${i}">--</span> %</div></div>
  <div class="row mut"><span><span data-i18n="target">Target</span>: <b id="tgt${i}">0</b> <span data-temperature-unit>°C</span></span><span><span data-i18n="remaining">Remaining</span>: <b id="rem${i}">0:00</b></span></div>
  <div class="row mut"><span><span data-i18n="phase">Phase</span>: <b id="phase${i}">READY</b></span><span id="rhProgress${i}"></span></div>
  <div class="row mut"><span>NTC: <b id="ntc${i}">--</b> <span data-temperature-unit>°C</span></span><span>PTC: <b id="ptc${i}">0</b> | <span data-i18n="fan">FAN</span>: <b id="fan${i}">0</b></span></div>
  <div class="row" id="presetButtons${i}"></div>
  <div class="row">
    <label class="mut"><span data-temperature-unit>°C</span> <input data-temperature-input id="inT${i}" type="number" min="30" max="70" value="60"></label>
    <label class="mut"><span data-i18n="minutes">min</span> <input id="inM${i}" type="number" min="10" max="1440" value="240"></label>
    <button onclick="go(${i},$('inT${i}').value,$('inM${i}').value)" data-i18n="start">Start</button>
  </div>
  <div class="row mut">
    <label><input id="rhFinish${i}" type="checkbox" style="width:auto"> <span data-i18n="rhFinishCheck">Finish at RH ≤</span></label>
    <input id="rhTarget${i}" type="number" min="5" max="60" value="20" style="width:50px"> %
  </div>
  <div class="row mut">
    <label><span data-i18n="calibrationT">Temperature calibration</span> <input data-temperature-input data-temperature-delta="true" id="tCal${i}" type="number" min="-5" max="5" step="0.1" value="0" style="width:54px"> <span data-temperature-unit>°C</span></label>
    <label>RH <input id="rhCal${i}" type="number" min="-15" max="15" step="0.1" value="0" style="width:54px"> %</label>
    <button class="sec" onclick="saveCal(${i})" data-i18n="calibrate">Calibrate</button>
  </div>
  <div class="row mut">
    <label><input id="auEn${i}" type="checkbox" style="width:auto"> <span data-i18n="auto">Auto ≥</span></label>
    <input id="auRh${i}" type="number" min="15" max="60" value="25" style="width:50px"> %
    <input data-temperature-input id="auT${i}" type="number" min="35" max="70" value="60" style="width:50px"> <span data-temperature-unit>°C</span>
    <button class="sec" onclick="setAuto(${i})" data-i18n="save">Save</button>
  </div>
  <button class="stop" onclick="fetch('/api/stop?zone=${i}',{method:'POST'}).then(upd)"><span data-i18n="stop">STOP</span> ${i?'R':'L'}</button>
</div>`).join('');
initLanguage();
window.onLanguageChanged=()=>upd();
window.onTemperatureUnitChanged=(previous,next)=>{
  document.querySelectorAll('[data-temperature-input]').forEach(input=>{
    if(input.value==='') return;
    const value=Number(input.value);
    if(!Number.isFinite(value)) return;
    const isDelta=input.dataset.temperatureDelta==='true';
    const celsius=isDelta?(previous==='F'?value/1.8:value):(previous==='F'?(value-32)/1.8:value);
    input.value=isDelta?(next==='F'?celsius*1.8:celsius):(next==='F'?celsius*1.8+32:celsius);
  });
  upd();
};
function go(z,t,m){
  const rhOn=$('rhFinish'+z).checked?1:0, rh=$('rhTarget'+z).value;
  fetch(`/api/set?zone=${z}&target=${temperatureToC(Number(t))}&minutes=${m}&fan=1&rh_finish=${rhOn}&rh_target=${rh}`,{method:'POST'}).then(upd);
}
function goPreset(z,index){
  const p=presetData[index];
  if(!p)return;
  fetch(`/api/set?zone=${z}&target=${p.target_c}&seconds=${p.minutes*60}&fan=1&rh_finish=${p.rh_finish?1:0}&rh_target=${p.rh_target}`,{method:'POST'}).then(upd);
}
function savePreset(index){
  const label=$('pLabel'+index).value, target=temperatureToC(Number($('pTarget'+index).value));
  const minutes=$('pMinutes'+index).value, rhOn=$('pRhOn'+index).checked?1:0;
  const rh=$('pRhTarget'+index).value;
  fetch(`/api/preset?slot=${index}&label=${encodeURIComponent(label)}&target=${target}&minutes=${minutes}&rh_finish=${rhOn}&rh_target=${rh}`,{method:'POST'}).then(async r=>{
    if(!r.ok){alert(tr('presetSaveFailed'));return;}
    upd();
  });
}
function savePresetCount(){
  fetch(`/api/preset_count?count=${$('presetCount').value}`,{method:'POST'}).then(async r=>{
    if(!r.ok){alert(tr('countSaveFailed'));return;}
    upd();
  });
}
function renderPresets(p,maxT){
  presetData=p.presets; presetCount=p.count;
  if(document.activeElement!==$('presetCount')) $('presetCount').value=p.count;
  [0,1].forEach(z=>{
    $('presetButtons'+z).innerHTML=presetData.map((item,index)=>
      `<button class="sec" onclick="goPreset(${z},${index})">${item.label} ${temperatureFromC(item.target_c).toFixed(0)}${temperatureUnitSymbol()}</button>`
    ).join('');
  });
  const panel=$('presetSettings');
  if(panel.dataset.count!==String(p.count)){
    panel.dataset.count=String(p.count);
    panel.innerHTML=presetData.map((item,index)=>`
      <div class="row mut">
        <b>${index+1}.</b>
        <label><span data-i18n="presetName">Name</span> <input id="pLabel${index}" maxlength="6" style="width:58px"></label>
        <label><span data-temperature-unit>°C</span> <input data-temperature-input id="pTarget${index}" type="number" min="35" max="${$('inT0').max}" step="0.1" style="width:58px"></label>
        <label><span data-i18n="minutes">min</span> <input id="pMinutes${index}" type="number" min="30" max="1440" style="width:66px"></label>
        <label><input id="pRhOn${index}" type="checkbox" style="width:auto"> RH</label>
        <input id="pRhTarget${index}" type="number" min="5" max="60" style="width:54px"> %
        <button class="sec" onclick="savePreset(${index})" data-i18n="save">Save</button>
      </div>`).join('');
    translateElements();
  }
  presetData.forEach((item,index)=>{
    $('pTarget'+index).min=temperatureFromC(35);
    $('pTarget'+index).max=temperatureFromC(maxT);
    $('pTarget'+index).step=0.1;
    if(document.activeElement!==$('pLabel'+index)) $('pLabel'+index).value=item.label;
    if(document.activeElement!==$('pTarget'+index)) $('pTarget'+index).value=temperatureFromC(item.target_c).toFixed(1);
    if(document.activeElement!==$('pMinutes'+index)) $('pMinutes'+index).value=item.minutes;
    if(document.activeElement!==$('pRhOn'+index)) $('pRhOn'+index).checked=item.rh_finish;
    if(document.activeElement!==$('pRhTarget'+index)) $('pRhTarget'+index).value=item.rh_target.toFixed(1);
  });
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
function fmt(s){const h=Math.floor(s/3600),m=Math.floor((s%3600)/60),sc=s%60;return h?`${h}h ${String(m).padStart(2,'0')}m`:`${m}:${String(sc).padStart(2,'0')}`;}
async function upd(){
  try{
    const d=await(await fetch('/api/status')).json();
    setLocaleFromDevice(d.language);
    setTemperatureUnitFromDevice(d.unit);
    const p=await(await fetch('/api/presets')).json();
    const maxT=d.max_t||70;
    renderPresets(p,maxT);
    $('lnk').textContent=d.online?tr('gd32Online'):tr('gd32Offline');
    $('lnk').className=d.online?'ok':'err';
    $('rssi').textContent=d.ap_mode?'AP':d.wifi_rssi;
    $('hiBadge').style.display=d.hi_temp?'inline-block':'none';
    d.zones.forEach((z,i)=>{
      $('inT'+i).min=temperatureFromC(30);$('inT'+i).max=temperatureFromC(maxT);
      $('auT'+i).min=temperatureFromC(35);$('auT'+i).max=temperatureFromC(maxT);
      $('tCal'+i).min=temperatureUnitSymbol()==='°F'?-9:-5;
      $('tCal'+i).max=temperatureUnitSymbol()==='°F'?9:5;
      $('tCal'+i).step=temperatureUnitSymbol()==='°F'?0.2:0.1;
      $('t'+i).textContent=temperatureFromC(z.temp_c).toFixed(1);$('rh'+i).textContent=z.rh_pct.toFixed(0);
      $('tgt'+i).textContent=temperatureFromC(z.target_c).toFixed(0);$('rem'+i).textContent=fmt(z.remaining_s);
      $('phase'+i).textContent=tr(({PREHEAT:'preheat',DRYING:'drying',RH_FINISH:'rhFinish',IDLE:'ready'})[z.phase]||'ready');
      $('rhProgress'+i).textContent=z.rh_finish?(z.rh_valid?`${z.rh_pct.toFixed(0)} / ${z.rh_target.toFixed(0)} %`:tr('sensorUnavailable')):'';
      $('ntc'+i).textContent=typeof z.ntc_c==='number'?temperatureFromC(z.ntc_c).toFixed(1):'--';$('ptc'+i).textContent=z.ptc?tr('on'):tr('off');
      $('fan'+i).textContent=z.fan?tr('on'):tr('off');
      $('flt'+i).textContent=z.fault<=8?tr(`fault${z.fault}`):tr('faultUnknown');$('flt'+i).className=z.fault?'err':'mut';
      if(document.activeElement!==$('auEn'+i)) $('auEn'+i).checked=!!z.auto;
      if(document.activeElement!==$('auRh'+i)) $('auRh'+i).value=z.auto_rh;
      if(document.activeElement!==$('auT'+i))  $('auT'+i).value=temperatureFromC(z.auto_t).toFixed(1);
      if(document.activeElement!==$('rhFinish'+i)) $('rhFinish'+i).checked=!!z.rh_finish;
      if(document.activeElement!==$('rhTarget'+i)) $('rhTarget'+i).value=z.rh_target;
      if(document.activeElement!==$('tCal'+i)) $('tCal'+i).value=temperatureDeltaFromC(z.temp_cal_offset_c).toFixed(1);
      if(document.activeElement!==$('rhCal'+i)) $('rhCal'+i).value=z.rh_cal_offset_pct.toFixed(1);
    });
  }catch(e){$('lnk').textContent=tr('httpError');$('lnk').className='err';}
}
setInterval(upd,2000);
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
            "<!doctype html><html lang='cs'><meta charset='utf-8'><body style='background:#121417;color:#fff;font-family:sans-serif'>"
            "<h3 data-i18n='firmwareUpdate'>Firmware update</h3>"
            "<select data-lang-select><option value='cs'>Čeština</option><option value='en'>English</option>"
            "<option value='de'>Deutsch</option><option value='pl'>Polski</option>"
            "<option value='sk'>Slovenčina</option><option value='ru'>Русский</option>"
            "<option value='fr'>Français</option><option value='es'>Español</option></select>"
            "<label data-i18n='temperatureUnit'>Temperature unit</label>"
            "<select data-unit-select><option value='C'>°C</option><option value='F'>°F</option></select>"
            "<form method='POST' action='/update' enctype='multipart/form-data'>"
            "<input type='file' name='fw' accept='.bin'><button type='submit' data-i18n='upload'>Upload</button></form>"
            "<script src='/lang.js'></script><script>initLanguage();</script></body></html>");
    });

    server.on("/update", HTTP_POST,
        []() {
            bool ok = !Update.hasError();
            server.send(200, "text/html",
                String("<!doctype html><html lang='cs'><meta charset='utf-8'><body><p data-i18n='") +
                (ok ? "updateRestarting" : "updateFailed") +
                "'>Update status</p><script src='/lang.js'></script><script>initLanguage();</script></body></html>");
            delay(1000);
            if (ok) ESP.restart();
        },
        []() {
            HTTPUpload &up = server.upload();
            if (up.status == UPLOAD_FILE_START) {
                stop_all();
                Update.begin(UPDATE_SIZE_UNKNOWN);
            } else if (up.status == UPLOAD_FILE_WRITE) {
                Update.write(up.buf, up.currentSize);
            } else if (up.status == UPLOAD_FILE_END) {
                Update.end(true);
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
    server.on("/api/language", HTTP_ANY, handle_api_language);
    server.on("/api/unit", HTTP_ANY, handle_api_temperature_unit);
    server.on("/api/status", HTTP_GET, send_status_json);
    server.on("/api/presets", HTTP_GET, send_presets_json);
    server.on("/api/set", HTTP_ANY, handle_api_set);
    server.on("/api/cal", HTTP_ANY, handle_api_calibration);
    server.on("/api/preset", HTTP_ANY, handle_api_preset);
    server.on("/api/preset_count", HTTP_ANY, handle_api_preset_count);
    server.on("/api/stop", HTTP_ANY, handle_api_stop);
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
            g_sensor_cal_synced = false;
            g_preset_synced = false;
            g_lcd_language_synced = false;
            g_lcd_unit_synced = false;
        } else if (!g_sensor_cal_synced) {
            sync_sensor_calibration();
        }
        if (gd32_is_online(now) && !g_preset_synced) {
            sync_presets_to_gd32();
        }
        if (gd32_is_online(now) && !g_lcd_language_synced) {
            sync_lcd_language();
        }
        if (gd32_is_online(now) && !g_lcd_unit_synced) {
            sync_lcd_temperature_unit();
        }

        if ((now - g_last_ping_ms) >= PING_INTERVAL_MS) {
            g_last_ping_ms = now;
            gd32_send("PING");
        }

        if ((now - g_last_stat_ms) >= STAT_INTERVAL_MS) {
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
