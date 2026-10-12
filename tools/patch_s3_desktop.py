"""Reproducible single-page launcher layout for the S3 car firmware."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = root / 'vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components/brookesia_core/systems/phone/widgets/app_launcher/esp_brookesia_app_launcher.cpp'
text = source.read_text(encoding='utf-8')
if '/* CAR_SINGLE_PAGE_DESKTOP */' not in text:
    anchor = '    lv_obj_set_flex_align(page_obj.get(), LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);'
    assert text.count(anchor) == 1
    text = text.replace(anchor, '''    /* CAR_SINGLE_PAGE_DESKTOP */
    const auto alignment = _data.table.default_num == 1 ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START;
    lv_obj_set_flex_align(page_obj.get(), alignment, alignment, alignment);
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
    source.write_text(text, encoding='utf-8', newline='\n')
print('S3 single-page desktop patch ready')
