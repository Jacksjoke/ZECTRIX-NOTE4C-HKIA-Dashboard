#include "flights.h"
#include "network.h"
#include "note4c.h"
#include "screen.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

enum action {
    NONE,
    PREVIOUS_PAGE,
    NEXT_PAGE,
    SUBPAGE_PREV,
    SUBPAGE_NEXT,
    DETAILS,
    REFRESH,
    OPEN_SETTINGS,
    RESTART,
};
static QueueHandle_t keys;
static struct view {
    struct schedule schedule;
    const char *error;
    int first;
    int64_t due;
    unsigned failures;
    bool manual_refresh;
} views[BOARD_COUNT];

enum {
    FLIGHT_POLL_SECONDS = 240,
    RETRY_SECONDS = 120,
    RETRY_BACKOFF_SECONDS = 300,
    STAMP_SECONDS = 300,
    SETTINGS_IDLE_MS = 180000,
    LOW_BATT_MV = 3250,
    CRITICAL_BATT_MV = 3150,
};
static const int64_t SECOND_US = 1000000;
static const int64_t SHORT_HOLD_MIN_US = 1 * SECOND_US;
static const int64_t SHORT_HOLD_MAX_US = 5 * SECOND_US;
static const int64_t SETTINGS_HOLD_US = 10 * SECOND_US;

static int next_poll_seconds(struct view *v) {
    if (!v->error) {
        v->failures = 0;
        return FLIGHT_POLL_SECONDS;
    }
    if (v->failures < 3) ++v->failures;
    return v->failures < 3 ? RETRY_SECONDS : RETRY_BACKOFF_SECONDS;
}

static int pressed_key(void) {
    if (note4c_pressed(BTN_FRONT)) return BTN_FRONT;
    if (note4c_pressed(BTN_UP)) return BTN_UP;
    if (note4c_pressed(BTN_DOWN)) return BTN_DOWN;
    return -1;
}

static enum action button_action(int key, int64_t held_us) {
    bool short_hold = held_us >= SHORT_HOLD_MIN_US && held_us <= SHORT_HOLD_MAX_US;
    if (key == BTN_UP) {
        if (held_us < SHORT_HOLD_MIN_US) return PREVIOUS_PAGE;
        return short_hold ? SUBPAGE_PREV : NONE;
    }
    if (key == BTN_DOWN) {
        if (held_us < SHORT_HOLD_MIN_US) return NEXT_PAGE;
        return short_hold ? SUBPAGE_NEXT : NONE;
    }
    if (held_us >= SETTINGS_HOLD_US) return OPEN_SETTINGS;
    if (short_hold) return REFRESH;
    return held_us < SHORT_HOLD_MIN_US ? DETAILS : NONE;
}

static void read_keys(void *unused) {
    (void)unused;
    // Interrupt-driven when idle (enabling automatic light sleep); 20 ms sampling only while held.
    int raw = pressed_key(), stable = raw;
    int64_t changed = esp_timer_get_time(), down = changed;
    bool armed = stable < 0;
    for (;;) {
        if (raw < 0 && stable < 0) {
            note4c_wait_button_press();
            raw = pressed_key();
            changed = esp_timer_get_time();
        }
        int key = pressed_key();
        int64_t now = esp_timer_get_time();
        if (key != raw) { raw = key; changed = now; }
        if (raw != stable && now - changed >= 40000) {
            if (raw < 0 && armed) {
                enum action action = button_action(stable, now - down);
                if (action != NONE) xQueueSend(keys, &action, 0);
            }
            if (raw >= 0) down = now;
            if (raw < 0) armed = true;
            stable = raw;
        }
        // Trigger Settings live at the 10-second mark while OK is still held so the panel
        // gives immediate refresh feedback, then disarm until release.
        if (stable == BTN_FRONT && raw == BTN_FRONT && armed && now - down >= SETTINGS_HOLD_US) {
            enum action action = OPEN_SETTINGS;
            xQueueSend(keys, &action, 0);
            armed = false;
        }
        if (raw >= 0 || stable >= 0) vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void request_restart(void) {
    enum action a = RESTART;
    xQueueSend(keys, &a, pdMS_TO_TICKS(100));
}

static int last_offset(const struct view *v) {
    return v->schedule.count ? (v->schedule.count - 1) / ROWS * ROWS : 0;
}

static enum page page = PAGE_DEPARTURES;
static enum airport_map map = MAP_GATES;
static int airlines_first;
static struct app_settings settings = {
    .auto_enabled = true,
    .auto_interval_min = 5,
    .auto_resume_min = 10,
};
static bool auto_paused;
static int64_t auto_due;
static bool settings_open;
static struct airport_weather weather;
static int64_t weather_due;
static const char *weather_error;

static int64_t auto_switch_us(void) {
    return (int64_t)settings.auto_interval_min * 60 * SECOND_US;
}

static int64_t auto_resume_us(void) {
    return (int64_t)settings.auto_resume_min * 60 * SECOND_US;
}

static enum board selected_flight_board(void) {
    return page == PAGE_ARRIVALS ? PAX_ARR : PAX_DEP;
}

static enum page next_auto_page(enum page current) {
    switch (current) {
    case PAGE_DEPARTURES: return PAGE_ARRIVALS;
    case PAGE_ARRIVALS:   return PAGE_AIRLINES;
    case PAGE_AIRLINES:   return PAGE_WEATHER;
    default:              return PAGE_DEPARTURES;
    }
}

static enum auto_mode current_auto_state(void) {
    if (!settings.auto_enabled) return AUTO_OFF;
    return auto_paused ? AUTO_PAUSED : AUTO_ACTIVE;
}

static int last_airlines_offset(void) {
    int total = screen_airlines_count(&views[PAX_DEP].schedule);
    return total ? (total - 1) / AIRLINE_ROWS * AIRLINE_ROWS : 0;
}

static void pause_auto_switch(void) {
    if (settings.auto_enabled) {
        auto_paused = true;
        auto_due = esp_timer_get_time() + auto_resume_us();
    }
}

static void apply(enum action a) {
    if (a == OPEN_SETTINGS) {
        settings_open = true;
        return;
    }
    if (a == PREVIOUS_PAGE || a == NEXT_PAGE) {
        pause_auto_switch();
        page = (page + (a == NEXT_PAGE ? 1 : PAGE_COUNT - 1)) % PAGE_COUNT;
        if (page == PAGE_ARRIVALS || page == PAGE_DEPARTURES) views[selected_flight_board()].first = 0;
        else if (page == PAGE_AIRLINES) airlines_first = 0;
        return;
    }
    if (page == PAGE_AIRLINES) {
        int last = last_airlines_offset();
        if (a == SUBPAGE_PREV) {
            pause_auto_switch();
            airlines_first = airlines_first >= AIRLINE_ROWS ? airlines_first - AIRLINE_ROWS : last;
        } else if (a == SUBPAGE_NEXT || a == DETAILS) {
            pause_auto_switch();
            airlines_first = airlines_first < last ? airlines_first + AIRLINE_ROWS : 0;
        }
        return;
    }
    if (page == PAGE_MAPS) {
        if (a == DETAILS) {
            pause_auto_switch();
            map = map == MAP_GATES ? MAP_TRANSPORT : MAP_GATES;
        }
        return;
    }
    if (page == PAGE_WEATHER) {
        if (a == REFRESH) {
            pause_auto_switch();
            weather_due = 0;
        }
        return;
    }
    struct view *v = &views[selected_flight_board()];
    int last = last_offset(v);
    if (a == SUBPAGE_PREV) {
        pause_auto_switch();
        v->first = v->first >= ROWS ? v->first - ROWS : last;
    } else if (a == SUBPAGE_NEXT || a == DETAILS) {
        pause_auto_switch();
        v->first = v->first < last ? v->first + ROWS : 0;
    }
}

struct panel {
    uint8_t *frame, *shown;
    bool valid;
    int battery;
    unsigned low_batt_streak;
    time_t stamp;
    int64_t last_paint;
};

static void present_frame(struct panel *p, time_t stamp, bool show_battery) {
    if (show_battery) screen_battery(p->frame, p->battery);
    if (p->valid && !memcmp(p->shown, p->frame, FRAME_BYTES)) return;
    int mv = note4c_battery_mv();
    p->battery = note4c_percent_from_mv(mv);
    if (mv > 0 && mv < LOW_BATT_MV) ++p->low_batt_streak;
    else if (mv > 0) p->low_batt_streak = 0;
    bool shutdown = (mv > 0 && mv < CRITICAL_BATT_MV) || p->low_batt_streak >= 2;
    if (show_battery) screen_battery(p->frame, shutdown ? 0 : p->battery);
    p->valid = note4c_show(p->frame);
    if (p->valid) {
        memcpy(p->shown, p->frame, FRAME_BYTES);
        p->stamp = stamp;
        p->last_paint = esp_timer_get_time();
    }
    if (shutdown) {
        ESP_LOGW("HKG", "Battery low (%d mV); shutting down cleanly", mv);
        network_wifi_suspend();
        note4c_power_off();
    }
}

static void present(struct panel *p, time_t stamp) {
    present_frame(p, stamp, true);
}

static TickType_t wait_until(int64_t due, bool valid) {
    int64_t wait_us = due - esp_timer_get_time();
    if (!valid && wait_us > 30 * SECOND_US) wait_us = 30 * SECOND_US;
    const int64_t tick_us = portTICK_PERIOD_MS * 1000;
    return wait_us > 0 ? (TickType_t)((wait_us + tick_us - 1) / tick_us) : 0;
}

static int64_t update_flights(struct panel *p) {
    enum board b = selected_flight_board();
    struct view *v = &views[b];
    // When a poll (or manual refresh) is due, fetch first so coinciding expirations
    // and network updates complete in a single e-paper refresh.
    bool polled = esp_timer_get_time() >= v->due;
    if (polled) {
        v->error = network_fetch(b, &v->schedule);
        if (v->error) ESP_LOGW("HKG", "%s on board %d", v->error, b);
    }
    // A request can span a minute boundary. Sample the clock again before drawing.
    struct timeval wall;
    gettimeofday(&wall, NULL);
    int64_t sampled_at = esp_timer_get_time();
    time_t now = wall.tv_sec;
    flight_expire(&v->schedule, now);
    if (v->first > last_offset(v)) v->first = last_offset(v);
    time_t latest = v->schedule.published ? v->schedule.published : v->schedule.fetched;
    time_t compare_stamp = p->valid && p->stamp ? p->stamp : latest;
    screen_board(p->frame, b, &v->schedule, v->first, v->error, now, compare_stamp);
    screen_battery(p->frame, p->battery);
    bool changed = !p->valid || memcmp(p->shown, p->frame, FRAME_BYTES) != 0;
    int64_t checked_at = esp_timer_get_time();
    bool manual = polled && v->manual_refresh;
    if (polled) {
        v->due = checked_at + next_poll_seconds(v) * SECOND_US;
        v->manual_refresh = false;
    }
    bool stamp_due = manual || checked_at - p->last_paint >= STAMP_SECONDS * SECOND_US;
    if (changed || (stamp_due && compare_stamp != latest)) {
        if (compare_stamp != latest)
            screen_board_footer(p->frame, &v->schedule, v->first, v->error, now, latest);
        present(p, latest);
    }
    int64_t wake_at = v->due;
    time_t next_expiry = flight_next_expiry(&v->schedule);
    if (next_expiry) {
        int64_t expires_at = sampled_at + (next_expiry - now) * SECOND_US - wall.tv_usec;
        if (expires_at < wake_at) wake_at = expires_at;
    }
    return wake_at;
}

static bool weather_timestamps_aligned(const struct airport_weather *w) {
    time_t ref = w->readings[0].at;
    if (!ref) return false;
    for (int i = 0; i < WEATHER_SERIES_COUNT; ++i)
        if (w->failed[i] || w->readings[i].at != ref) return false;
    return true;
}

static TickType_t update_page(struct panel *p) {
    bool auto_switched = false;
    int64_t now_us = esp_timer_get_time();
    if (settings.auto_enabled && auto_due && now_us >= auto_due) {
        page = next_auto_page(page);
        if (page == PAGE_DEPARTURES || page == PAGE_ARRIVALS)
            views[selected_flight_board()].first = 0;
        else if (page == PAGE_AIRLINES)
            airlines_first = 0;
        auto_paused = false;
        auto_switched = true;
    }
    screen_auto_mode(current_auto_state());

    int64_t data_wake_at = 0;
    if (page == PAGE_AIRLINES) {
        struct view *v = &views[PAX_DEP];
        if (v->manual_refresh || (!v->schedule.fetched && esp_timer_get_time() >= v->due)) {
            v->error = network_fetch(PAX_DEP, &v->schedule);
            if (v->error) ESP_LOGW("HKG", "%s on airlines refresh", v->error);
            v->due = esp_timer_get_time() + next_poll_seconds(v) * SECOND_US;
            v->manual_refresh = false;
        }
        int last = last_airlines_offset();
        if (airlines_first > last) airlines_first = last;
        screen_airlines(p->frame, &v->schedule, airlines_first, v->error, time(NULL));
        present(p, 0);
        // Suspend Wi-Fi while parked on Airlines unless actively cycling in AUTO mode
        // (avoids reconnect churn right before rotating to WEATHER).
        if (!settings.auto_enabled || auto_paused) network_wifi_suspend();
    } else if (page == PAGE_MAPS) {
        screen_map(p->frame, map);
        present(p, 0);
        // Maps are completely offline; suspend Wi-Fi while idle to maximize battery life.
        network_wifi_suspend();
    } else if (page == PAGE_WEATHER) {
        if (esp_timer_get_time() >= weather_due) {
            weather_error = network_weather(&weather);
            int next_s = weather_error ? 120 : (weather_timestamps_aligned(&weather) ? 300 : 60);
            weather_due = esp_timer_get_time() + (int64_t)next_s * SECOND_US;
        }
        screen_weather(p->frame, &weather, weather_error, time(NULL));
        present(p, 0);
        data_wake_at = weather_due;
    } else {
        data_wake_at = update_flights(p);
    }

    if (settings.auto_enabled && (auto_switched || !auto_due))
        auto_due = esp_timer_get_time() + auto_switch_us();

    int64_t wake_at = data_wake_at;
    if (settings.auto_enabled && auto_due) {
        // Avoid a redundant poll/redraw right before an upcoming automatic page switch.
        if (!wake_at || auto_due < wake_at || auto_due - wake_at <= 90 * SECOND_US)
            wake_at = auto_due;
    }
    if (!wake_at) return p->valid ? portMAX_DELAY : pdMS_TO_TICKS(30000);
    return wait_until(wake_at, p->valid);
}

static int next_interval_min(int cur) {
    if (cur == 3) return 5;
    if (cur == 5) return 10;
    if (cur == 10) return 15;
    return 3;
}

static int next_resume_min(int cur) {
    if (cur == 5) return 10;
    if (cur == 10) return 15;
    return 5;
}

static void run_settings(struct panel *panel) {
    struct app_settings before = settings;
    int selected = SET_AUTO_ENABLED;
    char ssid[33], ip[16];
    bool connected = false;

    for (;;) {
        network_status(ssid, ip, &connected);
        screen_settings(panel->frame, &settings, selected, ssid, ip, connected, time(NULL));
        present(panel, 0);

        enum action a;
        if (xQueueReceive(keys, &a, pdMS_TO_TICKS(SETTINGS_IDLE_MS)) != pdTRUE)
            break;

        bool exit_menu = false;
        bool launch_setup = false;
        do {
            if (a == PREVIOUS_PAGE || a == SUBPAGE_PREV) {
                selected = (selected + SET_ROW_COUNT - 1) % SET_ROW_COUNT;
            } else if (a == NEXT_PAGE || a == SUBPAGE_NEXT) {
                selected = (selected + 1) % SET_ROW_COUNT;
            } else if (a == DETAILS) {
                if (selected == SET_AUTO_ENABLED) {
                    settings.auto_enabled = !settings.auto_enabled;
                } else if (selected == SET_AUTO_INTERVAL) {
                    settings.auto_interval_min = next_interval_min(settings.auto_interval_min);
                    settings.auto_enabled = true;
                } else if (selected == SET_AUTO_RESUME) {
                    settings.auto_resume_min = next_resume_min(settings.auto_resume_min);
                } else if (selected == SET_SYNC_NOW) {
                    views[PAX_DEP].manual_refresh = true;
                    views[PAX_DEP].due = 0;
                    views[PAX_ARR].manual_refresh = true;
                    views[PAX_ARR].due = 0;
                    weather_due = 0;
                    exit_menu = true;
                } else if (selected == SET_WIFI_SETUP) {
                    launch_setup = true;
                    exit_menu = true;
                }
            } else if (a == REFRESH || a == OPEN_SETTINGS) {
                exit_menu = true;
            }
        } while (!exit_menu && xQueueReceive(keys, &a, 0) == pdTRUE);

        if (launch_setup) {
            if (memcmp(&before, &settings, sizeof(settings)) != 0)
                network_save_settings(&settings);
            network_request_setup_on_boot();
            esp_restart();
        }
        if (exit_menu) break;
    }

    if (memcmp(&before, &settings, sizeof(settings)) != 0)
        network_save_settings(&settings);
    settings_open = false;
    auto_paused = false;
    auto_due = 0;
}

static int setup_page_count(int networks) {
    int sheets = (networks + NETWORK_ROWS - 1) / NETWORK_ROWS;
    return 1 + (sheets ? sheets : 1); // QR plus at least one results screen.
}

static void run_welcome(struct panel *panel) {
    screen_welcome(panel->frame);
    present_frame(panel, 0, false);
    enum action a;
    while (xQueueReceive(keys, &a, panel->valid ? portMAX_DELAY : pdMS_TO_TICKS(30000)) != pdTRUE) {
        if (!panel->valid) present_frame(panel, 0, false);
    }
    while (xQueueReceive(keys, &a, 0) == pdTRUE) {}
}

static void run_setup(struct panel *panel, bool can_cancel) {
    char ssid[33], password[17];
    network_setup(ssid, password, request_restart);
    struct nearby list = {0};
    int index = 0;
    bool scanned = false, failed = false;
    for (;;) {
        if (index == 0) screen_setup(panel->frame, ssid, password);
        else screen_networks(panel->frame, &list, (index - 1) * NETWORK_ROWS, failed);
        present(panel, 0);
        enum action a;
        if (xQueueReceive(keys, &a, panel->valid ? portMAX_DELAY : pdMS_TO_TICKS(30000)) != pdTRUE)
            continue;
        enum action pending;
        while (a != RESTART && xQueueReceive(keys, &pending, 0) == pdTRUE) {
            a = pending;
        }
        if (a == RESTART || (can_cancel && (a == OPEN_SETTINGS || (a == REFRESH && index == 0)))) {
            free(list.items);
            esp_restart();
        }
        if (a == OPEN_SETTINGS) continue;
        if (a == PREVIOUS_PAGE || a == SUBPAGE_PREV || a == NEXT_PAGE || a == SUBPAGE_NEXT) {
            if (!scanned) { failed = !network_scan(&list); scanned = true; }
            int pages = setup_page_count(list.count);
            bool next = (a == NEXT_PAGE || a == SUBPAGE_NEXT);
            index = (index + (next ? 1 : pages - 1)) % pages;
        } else if (a == DETAILS && index) {
            failed = !network_scan(&list);
            int last = setup_page_count(list.count) - 1;
            if (index > last) index = last;
        }
    }
}

void app_main(void) {
    note4c_init();
    bool setup_button = note4c_pressed(BTN_UP);
    esp_pm_config_t pm = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 40,
        .light_sleep_enable = true,
    };
    ESP_ERROR_CHECK(esp_pm_configure(&pm));
    setenv("TZ", "HKT-8", 1);
    tzset();
    network_init();

    // Place active framebuffer in internal DMA RAM to eliminate SPI bounce-buffer copies.
    uint8_t *frame = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (!frame) frame = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *shown = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!shown) shown = malloc(FRAME_BYTES);
    ESP_ERROR_CHECK(frame && shown ? ESP_OK : ESP_ERR_NO_MEM);

    keys = xQueueCreate(12, sizeof(enum action));
    configASSERT(keys);
    BaseType_t started = xTaskCreate(read_keys, "buttons", 2048, NULL, 4, NULL);
    ESP_ERROR_CHECK(started == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    struct panel panel = {.frame = frame, .shown = shown, .battery = -1};
    wifi_config_t station = {0};
    bool has_station = network_load(&station);
    bool setup_requested = setup_button || network_take_setup_request();
    if (setup_requested || !has_station) {
        if (!has_station && !setup_requested)
            run_welcome(&panel);
        run_setup(&panel, has_station);
        return;
    }

    // Start station connection immediately and go straight into the live dashboard
    // (avoids an unnecessary 12-second "CONNECTING" e-paper refresh on every boot).
    network_load_settings(&settings);
    network_station(&station);
    for (;;) {
        if (settings_open) run_settings(&panel);
        TickType_t ticks = update_page(&panel);
        enum action a;
        if (xQueueReceive(keys, &a, ticks) == pdTRUE) {
            do { apply(a); } while (!settings_open && xQueueReceive(keys, &a, 0) == pdTRUE);
        }
    }
}
