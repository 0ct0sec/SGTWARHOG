idf_component_register(SRCS "app_main.cpp" "storage.cpp" "network.cpp" "config.cpp" "battery_log.cpp" "battery_monitor.cpp" "vision_handoff.cpp" "care_session.cpp"
  INCLUDE_DIRS "."
  REQUIRES warhog_core warhog_ui warhog_board esp_wifi esp_netif esp_event
    nvs_flash esp_http_client mbedtls json lwip esp_timer app_update esp_driver_usb_serial_jtag)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
