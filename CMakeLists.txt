cmake_minimum_required(VERSION 3.16.0)
if(SDKCONFIG MATCHES "sdkconfig\\.esp32-s3-knx-ets$")
    set(_nuki_low_power_defaults "${CMAKE_BINARY_DIR}/sdkconfig.low_power.defaults")
    file(WRITE "${_nuki_low_power_defaults}"
        "CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=80\n"
        "CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_80=y\n"
        "# CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_160 is not set\n"
        "# CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240 is not set\n"
        "CONFIG_ESP32S3_DEFAULT_CPU_FREQ_80=y\n"
        "# CONFIG_ESP32S3_DEFAULT_CPU_FREQ_160 is not set\n"
        "# CONFIG_ESP32S3_DEFAULT_CPU_FREQ_240 is not set\n"
        "CONFIG_ESP32S3_DEFAULT_CPU_FREQ_MHZ=80\n")
    set(SDKCONFIG_DEFAULTS ${SDKCONFIG_DEFAULTS} "${_nuki_low_power_defaults}")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(nukihub)