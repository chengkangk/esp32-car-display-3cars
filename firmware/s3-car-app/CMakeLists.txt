cmake_minimum_required(VERSION 3.16)
set(IDF_TARGET esp32s3)
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../../vendor/ESP32-S3-Touch-AMOLED-1.8/firmware/brookesia/components"
    "${CMAKE_CURRENT_LIST_DIR}/../../components/CarDisplay"
    "${CMAKE_CURRENT_LIST_DIR}/../../components/ScreenPower")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)
project(s3_car_app)
if(TARGET __idf_espressif__mcp-c-sdk AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    target_compile_options(__idf_espressif__mcp-c-sdk PRIVATE -Wno-error=stringop-truncation)
endif()
