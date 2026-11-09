idf_component_register(SRCS "main.cpp" "car_sd_install.cpp" INCLUDE_DIRS "."
    REQUIRES CarDisplay ScreenPower bsp_extra storage_service nvs_flash
    esp_driver_gpio esp_driver_usb_serial_jtag mbedtls)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
# SD material is installed separately. Use --sd-app-only to retain every other
# Flash region, including the manufacturer's SPIFFS resources and partition table.
