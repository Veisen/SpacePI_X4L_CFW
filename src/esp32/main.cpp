#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <Update.h>

extern const uint8_t mcu_fw_start[] asm("_binary_mcu_fw_bin_start");
extern const uint8_t mcu_fw_end[]   asm("_binary_mcu_fw_bin_end");

static const char *EXPECTED_MCU_VER  = "X4L-1.0.0";
static bool        g_mcu_ver_checked = false;
static bool        g_mcu_flashing    = false;
static bool        g_hitemp_synced   = false;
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
    bool     ptc_on    = false;
    bool     fan_on    = false;
    uint8_t  fault     = 0;
    int      ntc_decic = -32768;
};

struct RunPlan {
    bool     active       = false;
    float    target_c     = 0.0f;
    bool     fan_on       = true;
    uint32_t remaining_s  = 0;
    uint32_t last_push_ms = 0;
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

static ZoneStat g_z[2];
static RunPlan  g_plan[2];
static AutoDry  g_auto[2];
static bool     g_link_ok    = false;
static bool     g_has_stat   = false;
static uint32_t g_last_rx_ms = 0;

static uint32_t g_last_ping_ms = 0;
static uint32_t g_last_stat_ms = 0;
static uint32_t g_last_1s_ms   = 0;
static uint32_t g_last_mqtt_ms = 0;
static uint32_t g_last_pub_ms  = 0;
static bool     g_pub_dirty    = false;

static char   g_rx_line[180];
static size_t g_rx_pos = 0;

static float max_target_c() {
    return g_cfg.hi_temp ? 90.0f : 70.0f;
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
    g_cfg.hi_temp   = prefs.getBool("hi_temp", false);
    prefs.end();

    if (g_cfg.hostname.length() == 0) g_cfg.hostname = DEFAULT_HOSTNAME;
    if (g_cfg.mqtt_base.length() == 0) g_cfg.mqtt_base = "dryer";
    if (g_cfg.mqtt_port == 0) g_cfg.mqtt_port = 1883u;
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
    prefs.putBool("hi_temp", c.hi_temp);
    prefs.end();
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
    mqtt.setBufferSize(960);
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
        default: return "UNKNOWN";
    }
}

static bool gd32_is_online(uint32_t now_ms) {
    return g_has_stat && ((now_ms - g_last_rx_ms) < GD32_OFFLINE_MS);
}

static void gd32_send(const char *cmd) {
    DryerSerial.print(cmd);
    DryerSerial.print('\n');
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

static void stop_zone(uint8_t ch, bool keep_auto = false) {
    if (ch >= 2u) return;
    g_plan[ch].active      = false;
    g_plan[ch].target_c    = 0.0f;
    g_plan[ch].remaining_s = 0;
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

static void start_zone(uint8_t ch, float target_c, uint32_t duration_s, bool fan_on) {
    if (ch >= 2u) return;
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

    uint32_t lease = (duration_s > GD32_LEASE_TTL_S) ? GD32_LEASE_TTL_S : duration_s;
    gd32_push_zone(ch, g_plan[ch].target_c, lease, g_plan[ch].fan_on);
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

        if (g_z[ch].fault == 3 || g_z[ch].fault == 4) {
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
                start_zone(ch, a.target_c, a.max_mins * 60u, true);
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
        "\"online\":%s,\"link_ok\":%s,\"ap_mode\":%s,\"hi_temp\":%s,\"max_t\":%.0f,\"wifi_rssi\":%d,\"uptime_s\":%lu,"
        "\"zones\":["
        "{\"id\":0,\"name\":\"L\",\"active\":%s,\"temp_c\":%.1f,\"rh_pct\":%.1f,\"target_c\":%.1f,"
        "\"remaining_s\":%lu,\"gd32_ttl_s\":%lu,\"ptc\":%s,\"fan\":%s,\"fault\":%u,\"fault_str\":\"%s\",\"ntc_c\":%s,"
        "\"auto\":%s,\"auto_rh\":%.0f,\"auto_t\":%.0f},"
        "{\"id\":1,\"name\":\"R\",\"active\":%s,\"temp_c\":%.1f,\"rh_pct\":%.1f,\"target_c\":%.1f,"
        "\"remaining_s\":%lu,\"gd32_ttl_s\":%lu,\"ptc\":%s,\"fan\":%s,\"fault\":%u,\"fault_str\":\"%s\",\"ntc_c\":%s,"
        "\"auto\":%s,\"auto_rh\":%.0f,\"auto_t\":%.0f}"
        "]}",
        online ? "true" : "false", g_link_ok ? "true" : "false",
        g_ap_active ? "true" : "false", g_cfg.hi_temp ? "true" : "false", max_target_c(),
        rssi, (unsigned long)(now / 1000u),
        g_plan[0].active ? "true" : "false", g_z[0].temp_c, g_z[0].rh_pct, g_z[0].target_c,
        (unsigned long)g_plan[0].remaining_s, (unsigned long)g_z[0].ttl_s,
        g_z[0].ptc_on ? "true" : "false", g_z[0].fan_on ? "true" : "false",
        (unsigned int)g_z[0].fault, fault_to_str(g_z[0].fault), ntc[0],
        g_auto[0].enabled ? "true" : "false", g_auto[0].rh_start, g_auto[0].target_c,
        g_plan[1].active ? "true" : "false", g_z[1].temp_c, g_z[1].rh_pct, g_z[1].target_c,
        (unsigned long)g_plan[1].remaining_s, (unsigned long)g_z[1].ttl_s,
        g_z[1].ptc_on ? "true" : "false", g_z[1].fan_on ? "true" : "false",
        (unsigned int)g_z[1].fault, fault_to_str(g_z[1].fault), ntc[1],
        g_auto[1].enabled ? "true" : "false", g_auto[1].rh_start, g_auto[1].target_c);
}

/* ==================== UART PARSER & TLAČÍTKA ==================== */
static void handle_gd32_btn(const char *line) {
    unsigned int ch = 0;
    float temp_c = 0.0f;
    unsigned long dur_s = 0;

    if (sscanf(line, "BTN APPLY %u %f %lu", &ch, &temp_c, &dur_s) == 3 && ch < 2u) {
        start_zone((uint8_t)ch, temp_c, (uint32_t)dur_s, true);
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
        unsigned long ttl[2];
        unsigned int ptc[2], fan[2], flt[2], lnk = 0;
        int ntc[2];

        int n = sscanf(
            line,
            "STAT L=%f,%f,%f,%lu,%u,%u,%u,%d R=%f,%f,%f,%lu,%u,%u,%u,%d LINK=%u",
            &t[0], &rh[0], &tgt[0], &ttl[0], &ptc[0], &fan[0], &flt[0], &ntc[0],
            &t[1], &rh[1], &tgt[1], &ttl[1], &ptc[1], &fan[1], &flt[1], &ntc[1],
            &lnk);
        if (n == 17) {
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

                if (g_plan[i].active && (g_z[i].fault == 3 || g_z[i].fault == 4)) {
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
    char msg[64];
    size_t n = (length < sizeof(msg) - 1) ? length : (sizeof(msg) - 1);
    memcpy(msg, payload, n);
    msg[n] = '\0';

    String base = g_cfg.mqtt_base;
    if (strcmp(topic, (base + "/stop").c_str()) == 0) {
        stop_all();
        return;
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
        start_zone((uint8_t)ch, target, (uint32_t)mins * 60u, fan != 0u);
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
            mqtt.subscribe((g_cfg.mqtt_base + "/stop").c_str());
            g_pub_dirty = true;
        }
        return;
    }

    mqtt.loop();

    if (g_pub_dirty || (now_ms - g_last_pub_ms) >= MQTT_PUB_MS) {
        g_last_pub_ms = now_ms;
        g_pub_dirty   = false;
        char body[920];
        build_status_json(body, sizeof(body));
        String topic = g_cfg.mqtt_base + "/status";
        mqtt.publish(topic.c_str(), body, true);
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
    char body[920];
    build_status_json(body, sizeof(body));
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", body);
}

static void handle_api_set() {
    if (!server.hasArg("target")) {
        server.send(400, "application/json", "{\"error\":\"missing target\"}");
        return;
    }
    float target = server.arg("target").toFloat();
    uint32_t duration_s = 4u * 3600u;
    if (server.hasArg("seconds"))      duration_s = (uint32_t)server.arg("seconds").toInt();
    else if (server.hasArg("minutes")) duration_s = (uint32_t)server.arg("minutes").toInt() * 60u;
    bool fan = server.hasArg("fan") ? (server.arg("fan").toInt() != 0) : true;

    if (server.hasArg("zone")) {
        String z = server.arg("zone");
        if (z == "0" || z.equalsIgnoreCase("L"))      start_zone(0, target, duration_s, fan);
        else if (z == "1" || z.equalsIgnoreCase("R")) start_zone(1, target, duration_s, fan);
        else { start_zone(0, target, duration_s, fan); start_zone(1, target, duration_s, fan); }
    } else {
        start_zone(0, target, duration_s, fan);
        start_zone(1, target, duration_s, fan);
    }
    send_status_json();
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
        "<title>Wi-Fi & MQTT Wizard</title>"
        "<style>body{font-family:system-ui,sans-serif;background:#121417;color:#e6e9ef;max-width:460px;margin:18px auto;padding:0 12px}"
        ".card{background:#1b1f24;border:1px solid #2b313a;border-radius:10px;padding:14px}"
        "label{display:block;font-size:.85em;color:#8b949e;margin-top:8px}"
        "input,select{width:100%;box-sizing:border-box;background:#0d1117;color:#fff;border:1px solid #30363d;border-radius:6px;padding:8px;margin-top:3px}"
        "button{background:#238636;color:#fff;border:0;border-radius:6px;padding:10px 14px;font-weight:600;cursor:pointer;margin-top:12px;width:100%}"
        "button.sec{background:#30363d;margin-top:6px}a{color:#58a6ff}</style></head><body>"
        "<div class='card'><strong>Setup Wizard</strong> <span style='float:right'><a href='/'>Dashboard</a> | <a href='/update'>OTA</a></span>"
        "<form method='POST' action='/setup'>"
        "<label>Wi-Fi síť <select id='netSel' onchange='ssid.value=this.value'><option value=''>-- načítám --</option></select></label>"
        "<label>SSID <input id='ssid' name='ssid' value='");
    page += html_escape(g_cfg.wifi_ssid);
    page += F("'></label>"
        "<label>Heslo Wi-Fi <input type='password' name='pass' value='");
    page += html_escape(g_cfg.wifi_pass);
    page += F("'></label>"
        "<label>Hostname <input name='host' value='");
    page += html_escape(g_cfg.hostname);
    page += F("'></label>"
        "<label>OTA heslo <input name='ota' value='");
    page += html_escape(g_cfg.ota_pass);
    page += F("'></label>"
        "<label>MQTT broker (prázdné = vypnuto) <input name='mq_host' value='");
    page += html_escape(g_cfg.mqtt_host);
    page += F("'></label>"
        "<label>MQTT port <input type='number' name='mq_port' value='");
    page += String(g_cfg.mqtt_port);
    page += F("'></label>"
        "<label>MQTT uživatel <input name='mq_user' value='");
    page += html_escape(g_cfg.mqtt_user);
    page += F("'></label>"
        "<label>MQTT heslo <input type='password' name='mq_pass' value='");
    page += html_escape(g_cfg.mqtt_pass);
    page += F("'></label>"
        "<label>MQTT base topic <input name='mq_base' value='");
    page += html_escape(g_cfg.mqtt_base);
    page += F("'></label>"
        "<label style='color:#f85149;margin-top:12px'>"
        "<input type='checkbox' name='hi_temp' value='1' style='width:auto' ");
    if (g_cfg.hi_temp) page += F("checked");
    page += F("> High-Temp Override (až 90 °C, havarijní strop 105 °C – na vlastní riziko!)</label>"
        "<button type='submit'>Uložit a připojit</button></form>"
        "<button class='sec' onclick='scan()'>Skenovat Wi-Fi</button></div>"
        "<script>async function scan(){const r=await(await fetch('/api/scan')).json();"
        "if(r.scanning){setTimeout(scan,1200);return;}"
        "const s=document.getElementById('netSel');s.innerHTML='<option value=\"\">-- vyber --</option>';"
        "r.networks.forEach(n=>{const o=document.createElement('option');o.value=n.ssid;o.textContent=`${n.ssid} (${n.rssi} dBm)`;s.appendChild(o);});}"
        "scan();</script></body></html>");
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
                "<!doctype html><meta charset='utf-8'><body>Uloženo, připojuji k Wi-Fi... "
                "<a href='/'>Dashboard</a></body>");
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
<div class="row"><strong>Filament Dryer<span id="hiBadge" class="badge">90°C</span></strong><span id="lnk" class="mut">...</span><span class="mut">Wi-Fi: <b id="rssi">--</b> dBm | <a href="/setup">Setup</a></span></div>
<div class="grid" id="zones"></div>
<button class="stop" onclick="fetch('/api/stop',{method:'POST'}).then(upd)">STOP VŠE</button>
<script>
const $=id=>document.getElementById(id);
$('zones').innerHTML=[0,1].map(i=>`
<div class="card">
  <div class="row"><strong>${i?'Pravá komora (R)':'Levá komora (L)'}</strong><span id="flt${i}" class="mut">NONE</span></div>
  <div class="row"><div class="big"><span id="t${i}">--</span> °C</div><div class="big"><span id="rh${i}">--</span> %</div></div>
  <div class="row mut"><span>Cíl: <b id="tgt${i}">0</b> °C</span><span>Zbývá: <b id="rem${i}">0:00</b></span></div>
  <div class="row mut"><span>NTC: <b id="ntc${i}">--</b> °C</span><span>PTC: <b id="ptc${i}">0</b> | FAN: <b id="fan${i}">0</b></span></div>
  <div class="row">
    <button class="sec" onclick="go(${i},50,240)">PLA 50°</button>
    <button class="sec" onclick="go(${i},60,360)">PETG 60°</button>
    <button class="sec" onclick="go(${i},70,480)">PC 70°</button>
  </div>
  <div class="row">
    <label class="mut">°C <input id="inT${i}" type="number" min="30" max="70" value="60"></label>
    <label class="mut">min <input id="inM${i}" type="number" min="10" max="1440" value="240"></label>
    <button onclick="go(${i},$('inT${i}').value,$('inM${i}').value)">Start</button>
  </div>
  <div class="row mut">
    <label><input id="auEn${i}" type="checkbox" style="width:auto"> Auto ≥</label>
    <input id="auRh${i}" type="number" min="15" max="60" value="25" style="width:50px"> %
    <input id="auT${i}" type="number" min="35" max="70" value="60" style="width:50px"> °C
    <button class="sec" onclick="setAuto(${i})">Uložit</button>
  </div>
  <button class="stop" onclick="fetch('/api/stop?zone=${i}',{method:'POST'}).then(upd)">STOP ${i?'R':'L'}</button>
</div>`).join('');
function go(z,t,m){fetch(`/api/set?zone=${z}&target=${t}&minutes=${m}&fan=1`,{method:'POST'}).then(upd);}
function setAuto(z){
  const en=$('auEn'+z).checked?1:0, rh=$('auRh'+z).value, t=$('auT'+z).value;
  fetch(`/api/auto?zone=${z}&enable=${en}&rh=${rh}&target=${t}`,{method:'POST'}).then(upd);
}
function fmt(s){const h=Math.floor(s/3600),m=Math.floor((s%3600)/60),sc=s%60;return h?`${h}h ${String(m).padStart(2,'0')}m`:`${m}:${String(sc).padStart(2,'0')}`;}
async function upd(){
  try{
    const d=await(await fetch('/api/status')).json();
    $('lnk').textContent=d.online?'GD32 ONLINE':'GD32 OFFLINE';
    $('lnk').className=d.online?'ok':'err';
    $('rssi').textContent=d.ap_mode?'AP':d.wifi_rssi;
    $('hiBadge').style.display=d.hi_temp?'inline-block':'none';
    const maxT=d.max_t||70;
    d.zones.forEach((z,i)=>{
      $('inT'+i).max=maxT;$('auT'+i).max=maxT;
      $('t'+i).textContent=z.temp_c.toFixed(1);$('rh'+i).textContent=z.rh_pct.toFixed(0);
      $('tgt'+i).textContent=z.target_c.toFixed(0);$('rem'+i).textContent=fmt(z.remaining_s);
      $('ntc'+i).textContent=z.ntc_c??'--';$('ptc'+i).textContent=z.ptc?'ON':'OFF';
      $('fan'+i).textContent=z.fan?'ON':'OFF';
      $('flt'+i).textContent=z.fault_str;$('flt'+i).className=z.fault?'err':'mut';
      if(document.activeElement!==$('auEn'+i)) $('auEn'+i).checked=!!z.auto;
      if(document.activeElement!==$('auRh'+i)) $('auRh'+i).value=z.auto_rh;
      if(document.activeElement!==$('auT'+i))  $('auT'+i).value=z.auto_t;
    });
  }catch(e){$('lnk').textContent='HTTP ERR';$('lnk').className='err';}
}
upd();setInterval(upd,2000);
</script></body></html>
)HTML";

/* ==================== SETUP & LOOP ==================== */
void setup() {
    Serial.begin(115200);
    pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
    DryerSerial.begin(UART_BAUD, SERIAL_8N1, PIN_UART_RX, PIN_UART_TX);

    load_config();
    load_auto_cfg();
    mqtt.setCallback(mqtt_on_message);
    apply_mqtt_settings();

    server.on("/update", HTTP_GET, []() {
        server.send(200, "text/html",
            "<!doctype html><meta charset='utf-8'><body style='background:#121417;color:#fff;font-family:sans-serif'>"
            "<h3>Firmware Update (ESP32 + GD32)</h3>"
            "<form method='POST' action='/update' enctype='multipart/form-data'>"
            "<input type='file' name='fw' accept='.bin'><button type='submit'>Nahrát</button></form></body>");
    });

    server.on("/update", HTTP_POST,
        []() {
            bool ok = !Update.hasError();
            server.send(200, "text/plain", ok ? "OK, restartuji..." : "CHYBA UPDATE");
            delay(500);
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
    server.on("/api/scan", HTTP_GET, handle_api_scan);
    server.on("/api/status", HTTP_GET, send_status_json);
    server.on("/api/set", HTTP_ANY, handle_api_set);
    server.on("/api/stop", HTTP_ANY, handle_api_stop);
    server.on("/api/auto", HTTP_ANY, handle_api_auto);
    server.onNotFound([]() {
        if (g_ap_active && WiFi.status() != WL_CONNECTED) handle_setup_get();
        else server.send(404, "text/plain", "Not found");
    });
    server.begin();

    uint32_t now = millis();
    g_last_ping_ms = g_last_stat_ms = g_last_1s_ms = g_last_ver_ms = now;
    begin_sta_connect(now);
}

void loop() {
    uint32_t now = millis();

    poll_boot_button(now);
    poll_gd32_uart(now);

    if (!g_mcu_flashing) {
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
