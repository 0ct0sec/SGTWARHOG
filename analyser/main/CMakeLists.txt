idf_component_register(SRCS "analyser.cpp" "c5_receiver.c" "../../main/config.cpp"
  "../../main/battery_log.cpp" "../../main/battery_monitor.cpp" "../../main/vision_handoff.cpp"
  INCLUDE_DIRS "." "../../main"
  PRIV_REQUIRES warhog_board warhog_ui warhog_core app_update esp_timer esp_wifi esp_phy
                esp_hw_support esp_event nvs_flash heap json esp_driver_usb_serial_jtag)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
include("${CMAKE_CURRENT_LIST_DIR}/c5_receiver.cmake")
