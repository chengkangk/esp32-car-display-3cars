#pragma once
#include "esp_brookesia.hpp"
#include "lvgl.h"
#include <atomic>

namespace esp_brookesia::apps {
class TimePage : public systems::phone::App {
public:
    static TimePage *requestInstance(bool status = false, bool navigation = false);
    TimePage(bool status, bool navigation);
    bool run() override;
    bool back() override;
    bool close() override;
private:
    static TimePage *_instance;
    static void save_cb(lv_event_t *e);
    static void save_worker(void *arg);
    static void save_timer_cb(lv_timer_t *timer);
    void show_saving(bool saving);
    lv_obj_t *page_root = nullptr;
    lv_obj_t *hour = nullptr;
    lv_obj_t *minute = nullptr;
    lv_obj_t *message = nullptr;
    lv_obj_t *save_button = nullptr;
    lv_obj_t *save_label = nullptr;
    lv_timer_t *save_timer = nullptr;
    std::atomic_bool save_busy{false};
    std::atomic_bool save_done{false};
    esp_err_t save_result = ESP_OK;
    int selected_hour = 0;
    int selected_minute = 0;
    uint32_t page_generation = 0;
    uint32_t save_generation = 0;
};
}
