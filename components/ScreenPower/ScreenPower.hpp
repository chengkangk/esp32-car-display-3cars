#pragma once
#include "esp_err.h"

esp_err_t screen_power_start();
// True while a PMIC shutdown is in progress; PWR no longer toggles the display.
bool screen_power_is_off();
bool screen_power_menu_is_open();
// GUI requests sampling; the existing PWR task performs I2C. -1 means unknown.
void screen_power_battery_monitor(bool enabled);
int screen_power_battery_icon();
