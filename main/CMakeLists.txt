idf_component_register(
    SRCS
        "app_main.cpp"
        "recon/care_session.cpp"
        "recon/display_task.cpp"
        "recon/gps_task.cpp"
        "recon/m8_output.cpp"
        "recon/runtime.cpp"
        "recon/settings_exchange.cpp"
        "recon/survey_journal.cpp"
        "recon/survey_task.cpp"
        "sync/network.cpp"
        "sync/wigle_client.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES warhog_core warhog_ui warhog_board warhog_device warhog_store
                  esp_wifi esp_netif esp_event nvs_flash esp_http_client mbedtls
                  json lwip esp_timer app_update)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
