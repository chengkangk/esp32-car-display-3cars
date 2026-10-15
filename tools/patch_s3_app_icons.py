"""Connect the Settings app to the generated S3 launcher icon resources."""
from pathlib import Path


root = Path(__file__).resolve().parents[1]
component = root / "vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components/Settings"

settings_source = component / "Settings.cpp"
text = settings_source.read_text(encoding="utf-8")
original_text = text
marker = "/* S3_APP_LAUNCHER_ICON */"
if marker not in text:
    anchor = "// Settings page icons."
    assert text.count(anchor) == 1, f"Unexpected Settings icon declarations in {settings_source}"
    text = text.replace(
        anchor,
        anchor + "\n" + marker + "\nextern const lv_image_dsc_t settings_launcher_icon;",
    )

old_constructor = ': App("Settings", &img_app_settings, true, use_status_bar, use_navigation_bar),'
new_constructor = ': App("Settings", &settings_launcher_icon, true, use_status_bar, use_navigation_bar),'
if new_constructor not in text:
    assert text.count(old_constructor) == 1, f"Unexpected Settings app constructor in {settings_source}"
    text = text.replace(old_constructor, new_constructor)
if text != original_text:
    settings_source.write_text(text, encoding="utf-8", newline="\n")

cmake = component / "CMakeLists.txt"
cmake_text = cmake.read_text(encoding="utf-8")
dependency_line = "             system_status storage_service rtc_service esp_system esp_hw_support heap esp_timer"
if " CarDisplay" not in cmake_text:
    assert cmake_text.count(dependency_line) == 1, f"Unexpected Settings component dependencies in {cmake}"
    cmake_text = cmake_text.replace(dependency_line, dependency_line + " CarDisplay")
    cmake.write_text(cmake_text, encoding="utf-8", newline="\n")

print("Settings now uses the supplied launcher icon resource")
