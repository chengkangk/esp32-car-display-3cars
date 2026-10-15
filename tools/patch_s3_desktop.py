"""Reproducible single-page launcher layout for the S3 car firmware."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = root / 'vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components/brookesia_core/systems/phone/widgets/app_launcher/esp_brookesia_app_launcher.cpp'
text = source.read_text(encoding='utf-8')
if '/* CAR_SINGLE_PAGE_DESKTOP */' not in text:
    anchor = '    lv_obj_set_flex_align(page_obj.get(), LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    /* CAR_SINGLE_PAGE_DESKTOP */
    lv_obj_set_flex_align(page_obj.get(), LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    if (_data.table.default_num == 1) {
        lv_obj_clear_flag(page_main_obj.get(), LV_OBJ_FLAG_SCROLLABLE);
    }''')
    anchor = '    // Mix\n    for (size_t i = 0; i < _mix_objs.size(); i++) {'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    // A single page has no pagination controls or empty swipe destinations.
    if (_mix_objs.size() == 1) {
        lv_obj_add_flag(_indicator_obj.get(), LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(_main_obj.get(), LV_OBJ_FLAG_SCROLLABLE);
    } else {
        lv_obj_clear_flag(_indicator_obj.get(), LV_OBJ_FLAG_HIDDEN);
    }
''' + anchor)
old_alignment = '''    const auto alignment = _data.table.default_num == 1 ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START;
    lv_obj_set_flex_align(page_obj.get(), alignment, alignment, alignment);'''
text = text.replace(old_alignment, '''    // Keep the incomplete last row in its column: Settings below Car Display.
    lv_obj_set_flex_align(page_obj.get(), LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);''')
source.write_text(text, encoding='utf-8', newline='\n')
icon_source = source.with_name('esp_brookesia_app_launcher_icon.cpp')
icon_text = icon_source.read_text(encoding='utf-8')
legacy_rounding = '''    /* CAR_DESKTOP_ROUNDED_ICON */
    // Clip the square car artwork to match the other rounded app icons.
    if (std::string(_info.name) == "Car Display") {
        lv_obj_set_style_radius(_icon_main_obj.get(), _data.image.default_size.width * 22 / 100, 0);
        lv_obj_set_style_clip_corner(_icon_main_obj.get(), true, 0);
    }'''
if legacy_rounding in icon_text:
    # The launcher PNG already includes its rounded frame. An additional
    # LVGL clip mask cut into all four corners of that artwork.
    icon_text = icon_text.replace(legacy_rounding, '', 1)
    icon_source.write_text(icon_text, encoding='utf-8', newline='\n')
elif 'CAR_DESKTOP_ROUNDED_ICON' in icon_text:
    raise RuntimeError('Found a partial legacy Car Display icon clipping patch')
print('S3 single-page desktop patch ready')
