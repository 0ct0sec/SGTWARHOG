idf_component_register(
    SRCS
        "src/boot_image.cpp"
        "src/battery_log.cpp"
        "src/battery_monitor.cpp"
        "src/config_store.cpp"
        "src/pose_sampler.cpp"
        "src/vision_handoff.cpp"
    INCLUDE_DIRS "include"
    REQUIRES warhog_core warhog_board app_update json
    PRIV_REQUIRES esp_timer nvs_flash esp_driver_usb_serial_jtag vfs)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
