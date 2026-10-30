"""Avoid periodic console errors for an intentionally disabled battery label."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = root / (
    'vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components/'
    'brookesia_core/systems/phone/widgets/status_bar/esp_brookesia_status_bar.cpp'
)
text = source.read_text(encoding='utf-8')
for action in ('show', 'hide'):
    start = text.index(f'bool StatusBar::{action}BatteryPercent(void) const\n')
    end = text.index('\n}\n', start) + 3
    block = text[start:end]
    marker = '    // CAR_OPTIONAL_BATTERY_LABEL: disabled labels need no visibility update.\n'
    guard = marker + '    if (!_data.flags.enable_battery_label) return true;\n'
    anchor = '    ESP_UTILS_CHECK_NULL_RETURN(_battery_label, false, "No battery label");'
    if marker in block:
        if block.count(guard) != 1 or block.count(anchor) != 1:
            raise RuntimeError(f'Partial optional battery label patch: {action}')
    else:
        if block.count(anchor) != 1:
            raise RuntimeError(f'Battery label anchor mismatch: {action}')
        block = block.replace(anchor, guard + anchor, 1)
        text = text[:start] + block + text[end:]
source.write_text(text, encoding='utf-8', newline='\n')
print('S3 optional battery label: skip disabled label updates, retain missing-label errors when enabled')
