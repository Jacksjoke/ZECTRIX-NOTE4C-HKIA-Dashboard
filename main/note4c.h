#pragma once
#include <stdbool.h>
#include <stdint.h>
enum button { BTN_FRONT = 0, BTN_DOWN = 18, BTN_UP = 39 };
void note4c_init(void);
int note4c_battery_mv(void);      // Calibrated cell voltage in mV, or -1 if unavailable.
int note4c_battery_percent(void); // Voltage-based estimate, or -1 if unavailable.
int note4c_percent_from_mv(int mv);
void note4c_power_off(void);      // Release battery power latch after panel is safely off.
bool note4c_pressed(enum button button);
void note4c_wait_button_press(void); // Block (allowing light sleep) until any button is pressed.
bool note4c_show(const uint8_t *frame);
