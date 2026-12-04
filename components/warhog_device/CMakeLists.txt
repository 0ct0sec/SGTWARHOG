idf_component_register(
    SRCS
        "src/battery_log.cpp"
        "src/battery_monitor.cpp"
        "src/config_store.cpp"
        "src/vision_handoff.cpp"
    INCLUDE_DIRS "include"
    REQUIRES warhog_core warhog_ui warhog_board app_update esp_timer json
    PRIV_REQUIRES nvs_flash esp_driver_usb_serial_jtag)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
