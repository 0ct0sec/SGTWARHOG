set(analyser_dir "${CMAKE_CURRENT_LIST_DIR}/../../analyser/main")
idf_component_register(SRCS "viewer.cpp" "video.c" "${analyser_dir}/c5_receiver.c"
    PRIV_INCLUDE_DIRS "." "${analyser_dir}"
    PRIV_REQUIRES warhog_board warhog_ui warhog_device app_update nvs_flash esp_wifi esp_phy
                  esp_hw_support esp_timer esp_event heap)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
include("${analyser_dir}/c5_receiver.cmake")
