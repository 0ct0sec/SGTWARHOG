idf_component_register(
    SRCS "analyser.cpp" "spectrum/acquisition.cpp" "vision/raw_capture.cpp"
         "vision/target_discovery.cpp" "c5_receiver.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES warhog_board warhog_ui warhog_core warhog_device app_update esp_timer
                  esp_wifi esp_phy esp_hw_support esp_event nvs_flash heap)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
include("${CMAKE_CURRENT_LIST_DIR}/c5_receiver.cmake")
