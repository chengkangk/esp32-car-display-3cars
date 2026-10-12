#pragma once
#include "esp_err.h"

esp_err_t screen_power_start();
bool screen_power_is_off();
bool screen_power_menu_is_open();
