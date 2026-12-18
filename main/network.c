#include "network.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "miniz.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>

static EventGroupHandle_t net_events;
static SemaphoreHandle_t scan_lock;
static esp_netif_t *sta_netif;
static wifi_config_t saved_station;
static bool wifi_running;
static bool clock_synced;
static int64_t last_clock_sync_us;
static void (*restart_callback)(void);
static struct nearby cached_setup_scan;
static bool initial_scan_ready;

static char flight_etag[BOARD_COUNT][64];
static char flight_day[BOARD_COUNT][11];
static char weather_etag[WEATHER_SERIES_COUNT][64];

enum { HAS_IP = 1, DISCONNECTED = 2, STA_STARTED = 4 };
enum { WEATHER_MAX_BYTES = 32768, READ_BUF_BYTES = 4096 };
static const char *TAG = "HKG";

static void *psram_alloc(size_t n, bool zero) {
    void *p = zero ? heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                   : heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : (zero ? calloc(1, n) : malloc(n));
}

static void events(void *ctx, esp_event_base_t base, int32_t id, void *payload) {
    (void)ctx;
    (void)payload;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        xEventGroupSetBits(net_events, STA_STARTED);
        if (wifi_running) esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupClearBits(net_events, DISCONNECTED);
        xEventGroupSetBits(net_events, HAS_IP);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(net_events, HAS_IP);
        xEventGroupSetBits(net_events, DISCONNECTED);
    }
}

void network_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = 0;
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_country_code("HK", true));
    net_events = xEventGroupCreate();
    configASSERT(net_events);
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, events, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, events, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, events, NULL));
}

bool network_load(wifi_config_t *cfg) {
    nvs_handle_t nvs;
    if (nvs_open("hkg-board", NVS_READONLY, &nvs) != ESP_OK) return false;
    size_t len = sizeof(cfg->sta);
    esp_err_t err = nvs_get_blob(nvs, "station", &cfg->sta, &len);
    nvs_close(nvs);
    return err == ESP_OK && len == sizeof(cfg->sta) && cfg->sta.ssid[0];
}

static bool valid_auto_interval(int m) {
    return m == 3 || m == 5 || m == 10 || m == 15;
}

static bool valid_auto_resume(int m) {
    return m == 5 || m == 10 || m == 15;
}

void network_load_settings(struct app_settings *out) {
    out->auto_enabled = true;
    out->auto_interval_min = 5;
    out->auto_resume_min = 10;
    nvs_handle_t nvs;
    if (nvs_open("hkg-board", NVS_READONLY, &nvs) != ESP_OK) return;
    uint8_t val = 0;
    if (nvs_get_u8(nvs, "auto_switch", &val) == ESP_OK) out->auto_enabled = (val != 0);
    if (nvs_get_u8(nvs, "auto_int_m", &val) == ESP_OK && valid_auto_interval(val))
        out->auto_interval_min = val;
    if (nvs_get_u8(nvs, "auto_res_m", &val) == ESP_OK && valid_auto_resume(val))
        out->auto_resume_min = val;
    nvs_close(nvs);
}

void network_save_settings(const struct app_settings *cfg) {
    nvs_handle_t nvs;
    if (nvs_open("hkg-board", NVS_READWRITE, &nvs) != ESP_OK) return;
    nvs_set_u8(nvs, "auto_switch", cfg->auto_enabled ? 1 : 0);
    nvs_set_u8(nvs, "auto_int_m", (uint8_t)(valid_auto_interval(cfg->auto_interval_min) ? cfg->auto_interval_min : 5));
    nvs_set_u8(nvs, "auto_res_m", (uint8_t)(valid_auto_resume(cfg->auto_resume_min) ? cfg->auto_resume_min : 10));
    nvs_commit(nvs);
    nvs_close(nvs);
}

bool network_take_setup_request(void) {
    nvs_handle_t nvs;
    if (nvs_open("hkg-board", NVS_READWRITE, &nvs) != ESP_OK) return false;
    uint8_t flag = 0;
    bool requested = (nvs_get_u8(nvs, "setup_once", &flag) == ESP_OK && flag != 0);
    if (requested) {
        nvs_erase_key(nvs, "setup_once");
        nvs_commit(nvs);
    }
    nvs_close(nvs);
    return requested;
}

void network_request_setup_on_boot(void) {
    nvs_handle_t nvs;
    if (nvs_open("hkg-board", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_u8(nvs, "setup_once", 1) == ESP_OK) nvs_commit(nvs);
    nvs_close(nvs);
}

void network_status(char ssid[33], char ip[16], bool *connected) {
    memcpy(ssid, saved_station.sta.ssid, 32);
    ssid[32] = 0;
    ip[0] = 0;
    bool up = wifi_running && net_events && (xEventGroupGetBits(net_events) & HAS_IP);
    if (up && sta_netif) {
        esp_netif_ip_info_t info;
        if (esp_netif_get_ip_info(sta_netif, &info) == ESP_OK && info.ip.addr != 0)
            snprintf(ip, 16, IPSTR, IP2STR(&info.ip));
    }
    if (connected) *connected = up;
}

void network_station(const wifi_config_t *cfg) {
    sta_netif = esp_netif_create_default_wifi_sta();
    saved_station = *cfg;
    saved_station.sta.listen_interval = 10;
    saved_station.sta.pmf_cfg.capable = true;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &saved_station));
    wifi_running = true;
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_MAX_MODEM));
    esp_sntp_config_t ntp = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        3, ESP_SNTP_SERVER_LIST("stdtime.gov.hk", "hk.pool.ntp.org", "pool.ntp.org"));
    ntp.start = false;
    ESP_ERROR_CHECK(esp_netif_sntp_init(&ntp));
}

void network_wifi_suspend(void) {
    if (!wifi_running) return;
    wifi_running = false;
    esp_wifi_disconnect();
    esp_wifi_stop();
    xEventGroupClearBits(net_events, HAS_IP | DISCONNECTED | STA_STARTED);
}

/* --- Wi-Fi setup portal & captive DNS --- */

extern const char setup_html[] asm("_binary_setup_html_start");
static esp_err_t setup_home(httpd_req_t *r) {
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    return httpd_resp_send(r, setup_html, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t setup_redirect(httpd_req_t *r, httpd_err_code_t err) {
    (void)err;
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/");
    return httpd_resp_send(r, NULL, 0);
}

static void captive_dns_task(void *unused) {
    (void)unused;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) vTaskDelete(NULL);
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(53),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sock);
        vTaskDelete(NULL);
    }
    uint8_t buf[512];
    for (;;) {
        struct sockaddr_in client;
        socklen_t clen = sizeof(client);
        int len = recvfrom(sock, buf, sizeof(buf) - 16, 0, (struct sockaddr *)&client, &clen);
        if (len < 12) continue;
        if (buf[2] & 0x80) continue; // Ignore responses.
        uint16_t qdcount = (uint16_t)((buf[4] << 8) | buf[5]);
        if (qdcount < 1) continue;
        int pos = 12;
        while (pos < len && buf[pos]) {
            if ((buf[pos] & 0xC0) == 0xC0) { pos += 2; goto qname_done; }
            pos += 1 + buf[pos];
        }
        if (pos >= len) continue;
        ++pos; // Skip terminating 0-length label.
    qname_done:
        if (pos + 4 > len) continue;
        int qend = pos + 4;
        if (qend + 16 > (int)sizeof(buf)) continue;
        buf[2] = (uint8_t)(0x80 | (buf[2] & 0x01)); // QR=1, preserve RD
        buf[3] = 0x80; // RA=1, RCODE=0
        buf[4] = 0; buf[5] = 1; // QDCOUNT=1
        buf[6] = 0; buf[7] = 1; // ANCOUNT=1
        buf[8] = 0; buf[9] = 0; // NSCOUNT=0
        buf[10] = 0; buf[11] = 0; // ARCOUNT=0
        static const uint8_t answer[16] = {
            0xC0, 0x0C,       // Name pointer to offset 12
            0x00, 0x01,       // TYPE = A
            0x00, 0x01,       // CLASS = IN
            0x00, 0x00, 0x00, 0x3C, // TTL = 60s
            0x00, 0x04,       // RDLENGTH = 4
            192, 168, 4, 1    // 192.168.4.1
        };
        memcpy(buf + qend, answer, sizeof(answer));
        sendto(sock, buf, qend + (int)sizeof(answer), 0, (struct sockaddr *)&client, clen);
    }
}

static const char *network_security(wifi_auth_mode_t auth) {
    switch (auth) {
    case WIFI_AUTH_OPEN: return "open";
    case WIFI_AUTH_WPA_PSK:
    case WIFI_AUTH_WPA2_PSK:
    case WIFI_AUTH_WPA_WPA2_PSK:
    case WIFI_AUTH_WPA3_PSK:
    case WIFI_AUTH_WPA2_WPA3_PSK:
    case WIFI_AUTH_WPA3_EXT_PSK:
    case WIFI_AUTH_WPA3_EXT_PSK_MIXED_MODE: return "personal";
    case WIFI_AUTH_WPA_ENTERPRISE:
    case WIFI_AUTH_WPA2_ENTERPRISE:
    case WIFI_AUTH_WPA3_ENTERPRISE:
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE:
    case WIFI_AUTH_WPA3_ENT_192: return "enterprise";
    case WIFI_AUTH_WEP: return "wep";
    case WIFI_AUTH_OWE: return "owe";
    default: return "other";
    }
}

static bool clone_nearby(const struct nearby *src, struct nearby *dst) {
    struct nearby copy = {0};
    if (src->count) {
        copy.items = psram_alloc((size_t)src->count * sizeof(*copy.items), false);
        if (!copy.items) return false;
        memcpy(copy.items, src->items, (size_t)src->count * sizeof(*copy.items));
        copy.count = src->count;
    }
    free(dst->items);
    *dst = copy;
    return true;
}

// Set up a new snapshot only after a successful scan. Each caller owns its copy.
bool network_scan(struct nearby *out) {
    uint16_t count = 0;
    wifi_ap_record_t *records = NULL;
    xSemaphoreTake(scan_lock, portMAX_DELAY);
    esp_err_t err = esp_wifi_scan_start(NULL, true);
    if (err == ESP_OK) err = esp_wifi_scan_get_ap_num(&count);
    if (err == ESP_OK && count) {
        records = psram_alloc((size_t)count * sizeof(*records), false);
        err = records ? esp_wifi_scan_get_ap_records(&count, records) : ESP_ERR_NO_MEM;
    }
    if (err != ESP_OK || !count) esp_wifi_clear_ap_list();
    xSemaphoreGive(scan_lock);
    if (err != ESP_OK) { free(records); return false; }

    struct nearby next = {0};
    if (count) {
        next.items = psram_alloc((size_t)count * sizeof(*next.items), false);
        if (!next.items) { free(records); return false; }
    }
    // ESP-IDF returns strongest first. Keep distinct security types for shared names.
    for (int i = 0; i < count; ++i) {
        const wifi_ap_record_t *ap = &records[i];
        if (!ap->ssid[0]) continue;
        const char *security = network_security(ap->authmode);
        int j = 0;
        while (j < next.count && (strncmp((const char *)next.items[j].ssid, (const char *)ap->ssid, 32)
                                  || strcmp(next.items[j].security, security))) ++j;
        if (j < next.count) continue;
        struct access_point *item = &next.items[next.count++];
        memcpy(item->ssid, ap->ssid, 32);
        item->ssid[32] = 0;
        item->security = security;
        item->rssi = ap->rssi;
    }
    free(records);
    free(out->items);
    *out = next;
    return true;
}

static esp_err_t setup_scan(httpd_req_t *r) {
    struct nearby list = {0};
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    bool ok = false;
    xSemaphoreTake(scan_lock, portMAX_DELAY);
    if (initial_scan_ready) {
        initial_scan_ready = false;
        ok = clone_nearby(&cached_setup_scan, &list);
        free(cached_setup_scan.items);
        cached_setup_scan.items = NULL;
        cached_setup_scan.count = 0;
    }
    xSemaphoreGive(scan_lock);
    if (!ok) ok = network_scan(&list);
    if (!ok)
        return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Wi-Fi scan unavailable.");
    httpd_resp_set_type(r, "application/json");
    esp_err_t err = httpd_resp_send_chunk(r, "[", 1);
    for (int i = 0; err == ESP_OK && i < list.count; ++i) {
        const struct access_point *ap = &list.items[i];
        static const char digits[] = "0123456789abcdef";
        char hex[65], entry[128];
        size_t len = strlen((const char *)ap->ssid);
        for (size_t j = 0; j < len; ++j) {
            hex[2 * j] = digits[ap->ssid[j] >> 4];
            hex[2 * j + 1] = digits[ap->ssid[j] & 15];
        }
        hex[2 * len] = 0;
        snprintf(entry, sizeof(entry), "%s{\"ssid\":\"%s\",\"security\":\"%s\",\"rssi\":%d}",
                 i ? "," : "", hex, ap->security, ap->rssi);
        err = httpd_resp_sendstr_chunk(r, entry);
    }
    free(list.items);
    if (err == ESP_OK) err = httpd_resp_send_chunk(r, "]", 1);
    if (err == ESP_OK) err = httpd_resp_send_chunk(r, NULL, 0);
    return err;
}

static int hex_value(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    ch = (char)tolower((unsigned char)ch);
    return ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
}

static bool decode_form(const char *src, uint8_t *dst, size_t cap, size_t *used) {
    size_t n = 0;
    for (; *src; ++src) {
        unsigned char c = (unsigned char)*src;
        if (c == '%') {
            if (!src[1] || !src[2]) return false;
            int a = hex_value(src[1]), b = hex_value(src[2]);
            if (a < 0 || b < 0) return false;
            c = (unsigned char)((a << 4) | b);
            src += 2;
        } else if (c == '+') c = ' ';
        if (!c || n >= cap) return false;
        dst[n++] = c;
    }
    *used = n;
    return true;
}

static bool decode_ssid(const char *field, uint8_t *ssid) {
    size_t length = 0;
    if (!strncmp(field, "ssid=", 5))
        return decode_form(field + 5, ssid, 32, &length) && length > 0;
    if (strncmp(field, "ssid_hex=", 9)) return false;
    const char *hex = field + 9;
    size_t digits = strlen(hex);
    if (!digits || digits > 64 || digits % 2) return false;
    for (size_t i = 0; i < digits; i += 2) {
        int high = hex_value(hex[i]), low = hex_value(hex[i + 1]);
        if (high < 0 || low < 0 || !(high || low)) return false;
        ssid[i / 2] = (uint8_t)((high << 4) | low);
    }
    return true;
}

static esp_err_t setup_save(httpd_req_t *r) {
    char body[384];
    if (!r->content_len || r->content_len >= sizeof(body)) goto invalid;
    size_t done = 0;
    while (done < r->content_len) {
        int n = httpd_req_recv(r, body + done, r->content_len - done);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) return ESP_FAIL;
        done += (size_t)n;
    }
    body[done] = 0;
    char *pass = strstr(body, "&pass=");
    if (!pass) goto invalid;
    *pass = 0;
    wifi_config_t cfg = {0};
    size_t pass_len;
    if (!decode_ssid(body, cfg.sta.ssid) ||
        !decode_form(pass + 6, cfg.sta.password, 63, &pass_len) || (pass_len && pass_len < 8)) goto invalid;
    cfg.sta.threshold.authmode = pass_len ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    cfg.sta.pmf_cfg.capable = true;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("hkg-board", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, "station", &cfg.sta, sizeof(cfg.sta));
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    if (err != ESP_OK) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "Storage unavailable.");
    httpd_resp_sendstr(r, "Wi-Fi saved. The board is restarting.");
    vTaskDelay(pdMS_TO_TICKS(500));
    if (restart_callback) restart_callback();
    else esp_restart();
    return ESP_OK;
invalid:
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Check network name and password length.");
}

void network_setup(char ssid[33], char password[17], void (*on_restart)(void)) {
    restart_callback = on_restart;
    scan_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(scan_lock ? ESP_OK : ESP_ERR_NO_MEM);
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    // Perform one pre-AP scan in STA mode so the phone's immediate /networks fetch
    // does not force the radio off SoftAP channel 1 right after connecting.
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    xEventGroupWaitBits(net_events, STA_STARTED, pdFALSE, pdFALSE, pdMS_TO_TICKS(2000));
    initial_scan_ready = network_scan(&cached_setup_scan);

    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));
    snprintf(ssid, 33, "HKG-Board-%02X%02X", mac[4], mac[5]);
    snprintf(password, 17, "%08lX%08lX", (unsigned long)esp_random(), (unsigned long)esp_random());
    wifi_config_t ap = {0};
    memcpy(ap.ap.ssid, ssid, strlen(ssid));
    memcpy(ap.ap.password, password, strlen(password));
    ap.ap.ssid_len = (uint8_t)strlen(ssid);
    ap.ap.channel = 1;
    ap.ap.max_connection = 2;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));

    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    httpd_uri_t home = {.uri = "/", .method = HTTP_GET, .handler = setup_home};
    httpd_uri_t scan = {.uri = "/networks", .method = HTTP_GET, .handler = setup_scan};
    httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = setup_save};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &home));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &scan));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &save));
    ESP_ERROR_CHECK(httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, setup_redirect));
    xTaskCreate(captive_dns_task, "dns", 2560, NULL, 2, NULL);
}

/* --- Station connection & SNTP --- */

static const char *connect_station(void) {
    if (!wifi_running) {
        wifi_running = true;
        xEventGroupClearBits(net_events, HAS_IP | DISCONNECTED | STA_STARTED);
        if (esp_wifi_start() != ESP_OK) {
            wifi_running = false;
            return "WI-FI OFFLINE";
        }
        esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    }
    if (!(xEventGroupGetBits(net_events) & HAS_IP)) {
        EventBits_t started = xEventGroupWaitBits(net_events, STA_STARTED, pdFALSE, pdFALSE, pdMS_TO_TICKS(3000));
        if (!(started & STA_STARTED)) return "WI-FI OFFLINE";
        bool connected = false;
        for (int attempt = 0; attempt < 2 && !connected; ++attempt) {
            EventBits_t cur = xEventGroupGetBits(net_events);
            if (cur & HAS_IP) { connected = true; break; }
            if (attempt > 0 || (cur & DISCONNECTED)) {
                xEventGroupClearBits(net_events, DISCONNECTED);
                esp_err_t cerr = esp_wifi_connect();
                if (cerr != ESP_OK && cerr != ESP_ERR_WIFI_CONN) break;
            }
            EventBits_t bits = xEventGroupWaitBits(net_events, HAS_IP | DISCONNECTED,
                                                   pdFALSE, pdFALSE, pdMS_TO_TICKS(10000));
            if (bits & HAS_IP) { connected = true; break; }
            if (attempt == 0) vTaskDelay(pdMS_TO_TICKS(500));
        }
        if (!connected) {
            esp_wifi_disconnect();
            xEventGroupSetBits(net_events, DISCONNECTED);
            return "WI-FI OFFLINE";
        }
    }
    if (!clock_synced) {
        // esp_netif_sntp_start() both starts SNTP and restarts it immediately on retries.
        if (esp_netif_sntp_start() != ESP_OK) return "CLOCK SYNC FAILED";
        if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) != ESP_OK) return "CLOCK SYNC FAILED";
        clock_synced = true;
        last_clock_sync_us = esp_timer_get_time();
    } else if (esp_timer_get_time() - last_clock_sync_us >= 30LL * 60 * 1000000) {
        // Re-trigger SNTP periodically so internal RC light-sleep drift never accumulates.
        esp_netif_sntp_start();
        last_clock_sync_us = esp_timer_get_time();
    }
    return NULL;
}

/* --- RFC 7231 HTTP Date parser (UTC) to keep wall clock locked during light sleep --- */

static time_t parse_http_date(const char *s) {
    // Format: "Fri, 18 Dec 2026 10:50:04 GMT"
    static const char *const mons[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    if (!s) return 0;
    const char *p = strchr(s, ',');
    p = p ? p + 1 : s;
    while (*p == ' ') ++p;
    int day = 0, year = 0, hour = 0, min = 0, sec = 0;
    char mon_s[4] = {0}, tz_s[4] = {0};
    if (sscanf(p, "%2d %3s %4d %2d:%2d:%2d %3s", &day, mon_s, &year, &hour, &min, &sec, tz_s) != 7)
        return 0;
    if (strcmp(tz_s, "GMT") != 0 || year < 2024 || year > 2099 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 60)
        return 0;
    int month = 0;
    for (int i = 0; i < 12; ++i)
        if (!strcasecmp(mon_s, mons[i])) { month = i + 1; break; }
    if (!month) return 0;
    // Howard Hinnant's exact civil-to-days algorithm (UTC, independent of local TZ).
    int64_t y = year - (month <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + doe - 719468;
    return (time_t)(days * 86400 + hour * 3600 + min * 60 + (sec == 60 ? 59 : sec));
}

static void sync_clock_from_http(time_t server_utc) {
    if (server_utc < 1700000000) return;
    time_t cur = time(NULL);
    int64_t diff = (int64_t)server_utc - (int64_t)cur;
    if (!clock_synced || diff >= 10 || diff <= -10) {
        struct timeval tv = {.tv_sec = server_utc, .tv_usec = 500000};
        settimeofday(&tv, NULL);
        clock_synced = true;
        last_clock_sync_us = esp_timer_get_time();
    }
}

/* --- Contiguous PSRAM RFC 1952 gzip decompressor using ESP32-S3 ROM miniz --- */

typedef bool (*stream_sink_fn)(void *ctx, const char *data, size_t len);

struct gzip_work {
    tinfl_decompressor decomp;
    uint8_t dict[TINFL_LZ_DICT_SIZE];
};

static bool gzip_decompress_buf(const uint8_t *raw, size_t raw_len, stream_sink_fn sink, void *sink_ctx) {
    if (!raw || raw_len < 18 || raw[0] != 0x1F || raw[1] != 0x8B || raw[2] != 8) {
        ESP_LOGW(TAG, "gzip bad header len=%zu", raw_len);
        return false;
    }
    uint8_t flags = raw[3];
    size_t pos = 10;
    if (flags & 0x04) { // FEXTRA
        if (pos + 2 > raw_len) return false;
        size_t xlen = (size_t)raw[pos] | ((size_t)raw[pos + 1] << 8);
        pos += 2 + xlen;
    }
    if (flags & 0x08) { // FNAME
        while (pos < raw_len && raw[pos] != 0) ++pos;
        if (pos >= raw_len) return false;
        ++pos;
    }
    if (flags & 0x10) { // FCOMMENT
        while (pos < raw_len && raw[pos] != 0) ++pos;
        if (pos >= raw_len) return false;
        ++pos;
    }
    if (flags & 0x02) pos += 2; // FHCRC
    if (pos + 8 > raw_len) return false;

    // Pass only the exact deflate payload (raw[pos .. deflate_end]) with flags=0
    // (no TINFL_FLAG_HAS_MORE_INPUT) so ROM miniz v9.1.15 never rewinds across chunk
    // boundaries or consumes bytes from the 8-byte RFC 1952 trailer.
    size_t deflate_end = raw_len - 8;
    struct gzip_work *wk = psram_alloc(sizeof(*wk), true);
    if (!wk) return false;
    tinfl_init(&wk->decomp);

    size_t dict_pos = 0;
    uint32_t crc = 0, total_out = 0;
    tinfl_status status = TINFL_STATUS_HAS_MORE_OUTPUT;
    while (status == TINFL_STATUS_HAS_MORE_OUTPUT) {
        size_t in_bytes = deflate_end - pos;
        size_t out_bytes = TINFL_LZ_DICT_SIZE - dict_pos;
        status = tinfl_decompress(&wk->decomp, raw + pos, &in_bytes,
                                  wk->dict, wk->dict + dict_pos, &out_bytes, 0);
        if (out_bytes) {
            crc = esp_rom_crc32_le(crc, wk->dict + dict_pos, (uint32_t)out_bytes);
            total_out += (uint32_t)out_bytes;
            if (!sink(sink_ctx, (const char *)(wk->dict + dict_pos), out_bytes)) {
                free(wk);
                return false;
            }
            dict_pos = (dict_pos + out_bytes) & (TINFL_LZ_DICT_SIZE - 1);
        }
        if (status == TINFL_STATUS_DONE) break;
        if (status != TINFL_STATUS_HAS_MORE_OUTPUT || in_bytes > deflate_end - pos ||
            (in_bytes == 0 && out_bytes == 0)) {
            ESP_LOGW(TAG, "gzip tinfl err=%d pos=%zu/%zu out=%lu",
                     (int)status, pos, deflate_end, (unsigned long)total_out);
            free(wk);
            return false;
        }
        pos += in_bytes;
    }
    free(wk);

    const uint8_t *tr = raw + deflate_end;
    uint32_t exp_crc = (uint32_t)tr[0] | ((uint32_t)tr[1] << 8) |
                       ((uint32_t)tr[2] << 16) | ((uint32_t)tr[3] << 24);
    uint32_t exp_size = (uint32_t)tr[4] | ((uint32_t)tr[5] << 8) |
                        ((uint32_t)tr[6] << 16) | ((uint32_t)tr[7] << 24);
    if (crc != exp_crc || total_out != exp_size) {
        ESP_LOGW(TAG, "gzip trailer crc=%08lx/%08lx sz=%lu/%lu",
                 (unsigned long)crc, (unsigned long)exp_crc,
                 (unsigned long)total_out, (unsigned long)exp_size);
        return false;
    }
    return true;
}

/* --- Unified HTTPS transfer with ETag, gzip, HTTP Date clock sync, redirects & keep-alive --- */

struct http_resp_meta {
    bool is_gzip;
    char etag[64];
    time_t server_utc;
};

static esp_err_t http_event_cb(esp_http_client_event_t *evt) {
    if (evt->event_id == HTTP_EVENT_ON_HEADER && evt->user_data &&
        evt->header_key && evt->header_value) {
        struct http_resp_meta *m = evt->user_data;
        if (!strcasecmp(evt->header_key, "Content-Encoding")) {
            if (strstr(evt->header_value, "gzip") || strstr(evt->header_value, "GZIP"))
                m->is_gzip = true;
        } else if (!strcasecmp(evt->header_key, "ETag")) {
            snprintf(m->etag, sizeof(m->etag), "%s", evt->header_value);
        } else if (!strcasecmp(evt->header_key, "Date")) {
            m->server_utc = parse_http_date(evt->header_value);
        }
    }
    return ESP_OK;
}

enum transfer_status { XFER_OK, XFER_NOT_MODIFIED, XFER_ERROR, XFER_TOO_LARGE, XFER_MEM_LOW, XFER_SINK_ERR };

static enum transfer_status http_stream(esp_http_client_handle_t h, struct http_resp_meta *meta,
                                        const char *if_none_match, size_t max_raw,
                                        stream_sink_fn sink, void *sink_ctx, bool allow_reconnect) {
    if (if_none_match && *if_none_match) esp_http_client_set_header(h, "If-None-Match", if_none_match);
    else esp_http_client_delete_header(h, "If-None-Match");

    int64_t length = -1;
    int status = 0;
    for (int redirects = 0; redirects < 4; ++redirects) {
        bool opened = false;
        for (int attempt = 0; attempt < (allow_reconnect ? 2 : 1); ++attempt) {
            memset(meta, 0, sizeof(*meta));
            if (esp_http_client_open(h, 0) == ESP_OK) {
                length = esp_http_client_fetch_headers(h);
                status = esp_http_client_get_status_code(h);
                if (length >= 0 && status > 0) { opened = true; break; }
            }
            esp_http_client_close(h);
        }
        if (!opened) return XFER_ERROR;
        if (meta->server_utc) sync_clock_from_http(meta->server_utc);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            if (esp_http_client_set_redirection(h) != ESP_OK) {
                esp_http_client_close(h);
                return XFER_ERROR;
            }
            esp_http_client_close(h);
            continue;
        }
        break;
    }

    if (status == 304) {
        // RFC 9110: 304 has no body. Avoid esp_http_client_flush_response(), which can
        // block until timeout because fetch_headers marks bodiless responses as chunked.
        if (!esp_http_client_is_complete_data_received(h)) esp_http_client_close(h);
        return XFER_NOT_MODIFIED;
    }
    if (status != 200 || length < 0) {
        ESP_LOGW(TAG, "Feed HTTP %d", status);
        esp_http_client_close(h);
        return XFER_ERROR;
    }
    if (max_raw && (uint64_t)length > max_raw) {
        esp_http_client_close(h);
        return XFER_TOO_LARGE;
    }

    char *buf = psram_alloc(READ_BUF_BYTES, false);
    if (!buf) {
        esp_http_client_close(h);
        return XFER_MEM_LOW;
    }

    // For gzip responses (e.g. ~21 KB HKIA feed), accumulate the compact compressed body
    // in PSRAM first so decompression runs cleanly on a single contiguous buffer.
    uint8_t *raw = NULL;
    size_t raw_cap = 0;
    if (meta->is_gzip) {
        raw_cap = (length > 0 && (size_t)length <= max_raw) ? (size_t)length : 32768;
        if (max_raw && raw_cap > max_raw) raw_cap = max_raw;
        raw = psram_alloc(raw_cap, false);
        if (!raw) {
            free(buf);
            esp_http_client_close(h);
            return XFER_MEM_LOW;
        }
    }

    enum transfer_status res = XFER_OK;
    size_t total_raw = 0;
    int64_t deadline = esp_timer_get_time() + 30000000;
    while (esp_timer_get_time() < deadline) {
        int n = esp_http_client_read(h, buf, READ_BUF_BYTES);
        if (n < 0) { res = XFER_ERROR; break; }
        if (n == 0) break;
        if (max_raw && total_raw + (size_t)n > max_raw) { res = XFER_TOO_LARGE; break; }
        if (meta->is_gzip) {
            if (total_raw + (size_t)n > raw_cap) {
                size_t next_cap = raw_cap * 2;
                while (next_cap < total_raw + (size_t)n) next_cap *= 2;
                if (max_raw && next_cap > max_raw) next_cap = max_raw;
                uint8_t *grown = psram_alloc(next_cap, false);
                if (!grown) { res = XFER_MEM_LOW; break; }
                memcpy(grown, raw, total_raw);
                free(raw);
                raw = grown;
                raw_cap = next_cap;
            }
            memcpy(raw + total_raw, buf, (size_t)n);
            total_raw += (size_t)n;
        } else {
            total_raw += (size_t)n;
            if (!sink(sink_ctx, buf, (size_t)n)) { res = XFER_SINK_ERR; break; }
        }
    }

    if (res == XFER_OK) {
        if (!esp_http_client_is_complete_data_received(h) || (length && total_raw != (size_t)length)) {
            res = XFER_ERROR;
        } else if (meta->is_gzip) {
            if (!gzip_decompress_buf(raw, total_raw, sink, sink_ctx)) res = XFER_SINK_ERR;
        }
    }
    if (res != XFER_OK) esp_http_client_close(h);
    free(raw);
    free(buf);
    return res;
}

static bool flight_sink(void *ctx, const char *data, size_t len) {
    return flight_stream_feed((struct flight_stream *)ctx, data, len);
}

const char *network_fetch(enum board b, struct schedule *out) {
    const char *error = connect_station();
    if (error) return error;

    // Lower Wi-Fi sleep latency during active TLS download, then restore MAX_MODEM.
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    const char *result = "INVALID AIRPORT DATA";
    for (int attempt = 0; attempt < 2; ++attempt) {
        time_t now = time(NULL);
        struct tm local;
        localtime_r(&now, &local);
        char day[11], url[212];
        strftime(day, sizeof(day), "%Y-%m-%d", &local);
        snprintf(url, sizeof(url), "https://www.hongkongairport.com/flightinfo-rest/rest/flights"
                 "?date=%s&lang=en&cargo=false&arrival=%s&span=2", day, is_arrival(b) ? "true" : "false");

        struct http_resp_meta meta = {0};
        esp_http_client_config_t config = {
            .url = url,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .event_handler = http_event_cb,
            .user_data = &meta,
            .timeout_ms = 10000,
            .buffer_size = 4096,
            .user_agent = "NOTE4C-HKG/3.0",
        };
        esp_http_client_handle_t h = esp_http_client_init(&config);
        if (!h) { result = "HTTP MEMORY LOW"; break; }
        esp_http_client_set_header(h, "Accept-Encoding", "gzip");

        struct flight_stream *st = flight_stream_new(b, now);
        if (!st) {
            esp_http_client_cleanup(h);
            result = "PSRAM LOW";
            break;
        }

        const char *etag = (attempt == 0 && out->fetched && flight_etag[b][0] && !strcmp(flight_day[b], day))
                           ? flight_etag[b] : NULL;
        enum transfer_status xfer = http_stream(h, &meta, etag, 2 * 1024 * 1024, flight_sink, st, false);
        esp_http_client_cleanup(h);

        if (xfer == XFER_NOT_MODIFIED) {
            flight_stream_free(st);
            out->fetched = time(NULL);
            result = NULL;
            break;
        }
        if (xfer == XFER_TOO_LARGE) { flight_stream_free(st); result = "FEED TOO LARGE"; break; }
        if (xfer == XFER_MEM_LOW)   { flight_stream_free(st); result = "PSRAM LOW"; break; }
        if (xfer == XFER_ERROR) {
            flight_stream_free(st);
            result = "FEED OFFLINE";
            if (attempt == 0) { vTaskDelay(pdMS_TO_TICKS(400)); continue; }
            break;
        }

        bool ok = (xfer == XFER_OK) && flight_stream_finish(st, out);
        flight_stream_free(st);
        if (ok) {
            out->fetched = time(NULL);
            snprintf(flight_day[b], sizeof(flight_day[b]), "%s", day);
            snprintf(flight_etag[b], sizeof(flight_etag[b]), "%s", meta.etag);
            result = NULL;
            break;
        }
        ESP_LOGW(TAG, "Flight parse failed board=%d attempt=%d xfer=%d gzip=%d",
                 b, attempt, (int)xfer, meta.is_gzip);
        result = "INVALID AIRPORT DATA";
        if (attempt == 0) vTaskDelay(pdMS_TO_TICKS(400));
    }
    esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    return result;
}

struct csv_buf {
    char *data;
    size_t used;
    size_t cap;
    size_t limit;
};

static bool csv_sink(void *ctx, const char *data, size_t len) {
    struct csv_buf *cb = ctx;
    if (cb->used + len > cb->limit) return false;
    if (cb->used + len + 1 > cb->cap) {
        size_t next_cap = cb->cap ? cb->cap * 2 : 4096;
        while (next_cap < cb->used + len + 1) next_cap *= 2;
        if (next_cap > cb->limit + 1) next_cap = cb->limit + 1;
        char *grown = psram_alloc(next_cap, false);
        if (!grown) return false;
        if (cb->data && cb->used) memcpy(grown, cb->data, cb->used);
        free(cb->data);
        cb->data = grown;
        cb->cap = next_cap;
    }
    memcpy(cb->data + cb->used, data, len);
    cb->used += len;
    cb->data[cb->used] = 0;
    return true;
}

const char *network_weather(struct airport_weather *out) {
    static const char *const files[] = {
        "latest_1min_temperature.csv",
        "latest_1min_humidity.csv",
        "latest_10min_wind.csv",
    };
    const char *connection = connect_station();
    int failures = 0;

    struct http_resp_meta meta = {0};
    esp_http_client_handle_t h = NULL;
    if (!connection) {
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
        char first_url[128];
        snprintf(first_url, sizeof(first_url),
                 "https://data.weather.gov.hk/weatherAPI/hko_data/regional-weather/%s", files[0]);
        esp_http_client_config_t config = {
            .url = first_url,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .event_handler = http_event_cb,
            .user_data = &meta,
            .timeout_ms = 10000,
            .buffer_size = 4096,
            .keep_alive_enable = true,
            .user_agent = "NOTE4C-HKG/3.0",
        };
        h = esp_http_client_init(&config);
        if (h) esp_http_client_set_header(h, "Accept-Encoding", "gzip");
    }

    for (int i = 0; i < WEATHER_SERIES_COUNT; ++i) {
        bool ok = false;
        if (!connection && h) {
            char url[128];
            snprintf(url, sizeof(url),
                     "https://data.weather.gov.hk/weatherAPI/hko_data/regional-weather/%s", files[i]);
            if (i == 0 || esp_http_client_set_url(h, url) == ESP_OK) {
                struct csv_buf cb = {.limit = WEATHER_MAX_BYTES};
                const char *etag = (out->readings[i].at && weather_etag[i][0]) ? weather_etag[i] : NULL;
                enum transfer_status xfer = http_stream(h, &meta, etag, WEATHER_MAX_BYTES, csv_sink, &cb, true);
                if (xfer == XFER_NOT_MODIFIED) {
                    ok = true;
                } else if (xfer == XFER_OK && cb.data && cb.used) {
                    ok = weather_parse(cb.data, (enum weather_series)i, &out->readings[i]);
                    if (ok) snprintf(weather_etag[i], sizeof(weather_etag[i]), "%s", meta.etag);
                }
                free(cb.data);
            }
        }
        out->failed[i] = !ok;
        if (!ok) ++failures;
    }

    if (h) esp_http_client_cleanup(h);
    if (!connection) esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    if (connection) return connection;
    if (failures == WEATHER_SERIES_COUNT) return "HKO DATA UNAVAILABLE";
    return failures ? "PARTIAL HKO DATA" : NULL;
}
