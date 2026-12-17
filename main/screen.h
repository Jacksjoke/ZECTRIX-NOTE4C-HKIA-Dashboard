#pragma once
#include "flights.h"
#include "nearby.h"
#include "weather.h"
#include <stdint.h>
#define SCREEN_W 400
#define SCREEN_H 300
#define FRAME_BYTES (SCREEN_W * SCREEN_H / 4)

enum page { PAGE_DEPARTURES, PAGE_ARRIVALS, PAGE_AIRLINES, PAGE_MAPS, PAGE_WEATHER, PAGE_COUNT };
enum airport_map { MAP_GATES, MAP_TRANSPORT };
enum auto_mode { AUTO_OFF, AUTO_ACTIVE, AUTO_PAUSED };
enum settings_row {
    SET_AUTO_ENABLED,
    SET_AUTO_INTERVAL,
    SET_AUTO_RESUME,
    SET_SYNC_NOW,
    SET_WIFI_SETUP,
    SET_ROW_COUNT,
};
struct app_settings {
    bool auto_enabled;
    int auto_interval_min;
    int auto_resume_min;
};
void screen_auto_mode(enum auto_mode mode);
void screen_battery(uint8_t *fb,int percent);
void screen_settings(uint8_t *fb, const struct app_settings *cfg, int selected,
                     const char *ssid, const char *ip, bool wifi_connected, time_t now);

void screen_board(uint8_t *fb, enum board b, const struct schedule *s, int first,
                  const char *error, time_t now, time_t footer_stamp);
void screen_board_footer(uint8_t *fb,const struct schedule *s,int first,const char *error,
                         time_t now,time_t footer_stamp);
int screen_airlines_count(const struct schedule *dep);
void screen_airlines(uint8_t *fb, const struct schedule *dep, int first,
                     const char *error, time_t now);
void screen_map(uint8_t *fb, enum airport_map map);
void screen_weather(uint8_t *fb,const struct airport_weather *weather,const char *error,time_t now);
void screen_welcome(uint8_t *fb);
void screen_setup(uint8_t *fb, const char *ssid, const char *password);
enum { NETWORK_ROWS=5 };
void screen_networks(uint8_t *fb,const struct nearby *list,int first,bool failed);
