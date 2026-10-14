idf_component_register(
    SRCS "CarDisplay.cpp" "CarPack.cpp" "CarIcon.cpp" "CarPerf.cpp" "CarCodecBench.cpp"
    INCLUDE_DIRS "."
    REQUIRES ScreenPower brookesia_core storage_service esp_partition esp_rom esp_timer
             esp32_s3_touch_amoled_1_8 qmi8658 esp_driver_i2c
             espressif__esp_new_jpeg)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
