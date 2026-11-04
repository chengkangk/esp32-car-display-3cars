#pragma once
#include "lvgl.h"

namespace app {
bool init_material(); // Startup only, before constructing the GUI.
unsigned car_frame_count();
unsigned dashboard_frame_count();
const lv_image_dsc_t *car_frame(unsigned index);
const lv_image_dsc_t *dashboard_frame(unsigned index);
// Nonblocking GUI publication. JPEG decoding is owned by a separate task.
bool present_material(lv_obj_t *image, bool dashboard, unsigned index);
}
