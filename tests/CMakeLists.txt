add_subdirectory(fakes)

if(Python3_Interpreter_FOUND)
    add_test(NAME preview_conversion COMMAND ${Python3_EXECUTABLE}
             ${CMAKE_CURRENT_SOURCE_DIR}/ui_preview_tests.py)
    add_test(NAME vision_console_replay COMMAND ${Python3_EXECUTABLE}
             ${CMAKE_CURRENT_SOURCE_DIR}/vision_replay_tests.py)
endif()

# Every CTest executable keeps assertions enabled, including in release builds.
function(add_contract subject contract)
    add_executable(${subject}_tests ${ARGN})
    target_compile_options(${subject}_tests PRIVATE -Wall -Wextra -UNDEBUG
                           $<$<COMPILE_LANGUAGE:CXX>:-Wpedantic>)
    add_test(NAME ${contract} COMMAND ${subject}_tests)
endfunction()

function(core_contract subject contract)
    add_contract(${subject} ${contract} ${subject}_tests.cpp)
    target_link_libraries(${subject}_tests PRIVATE warhog_core)
endfunction()

foreach(subject IN ITEMS core care signal_plot bearing_fit walking_bearing beacon_vision spectrum battery_profile)
    core_contract(${subject} ${subject}_contracts)
endforeach()
core_contract(raw_vision raw_iq_vision_contracts)
core_contract(gnss gnss_stability)
core_contract(gps_capture gps_capture)
add_contract(m8_output m8_output_setup m8_output_tests.cpp ../main/recon/m8_output.cpp)
target_include_directories(m8_output_tests PRIVATE ../main)
target_link_libraries(m8_output_tests PRIVATE warhog_core)

foreach(subject IN ITEMS ui modal mode_menu sarge keyboard settings wifi_qr boot_screen
                         signal_views spectrum_ui fpv_ui)
    add_contract(${subject} ${subject}_contracts ${subject}_tests.cpp)
    target_link_libraries(${subject}_tests PRIVATE warhog_ui)
endforeach()

set(device_dir "../components/warhog_device")
set(board_dir "../components/warhog_board")
set(instrument_dir "../analyser/main")

add_library(warhog_test_json STATIC vendor/cjson/cJSON.c)
target_include_directories(warhog_test_json PUBLIC vendor/cjson)
add_library(warhog_test_config STATIC ${device_dir}/src/config_store.cpp)
target_include_directories(warhog_test_config PUBLIC ${device_dir}/include)
target_compile_options(warhog_test_config PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(warhog_test_config PUBLIC warhog_core PRIVATE warhog_test_json)

add_contract(storage storage_recovery storage_tests.cpp)
target_link_libraries(storage_tests PRIVATE warhog_store)
target_link_options(storage_tests PRIVATE -Wl,--wrap=fopen -Wl,--wrap=rename)

add_contract(battery_log battery_session_storage battery_log_tests.cpp ${device_dir}/src/battery_log.cpp)
target_include_directories(battery_log_tests PRIVATE ${device_dir}/include)
target_link_libraries(battery_log_tests PRIVATE warhog_core)
target_link_options(battery_log_tests PRIVATE -Wl,--wrap=fsync -Wl,--wrap=readdir -Wl,--wrap=fgets)

add_contract(wigle wigle_receipts wigle_tests.cpp)
target_include_directories(wigle_tests PRIVATE ../main ${device_dir}/include)
target_link_libraries(wigle_tests PRIVATE warhog_test_json warhog_store)

add_contract(network network_lifecycle network_tests.cpp ../main/sync/network.cpp ../main/sync/wigle_client.cpp)
target_include_directories(network_tests PRIVATE ../main ${device_dir}/include)
target_link_libraries(network_tests PRIVATE network_sdk warhog_test_json warhog_store)

add_contract(config config_persistence config_tests.cpp)
target_link_libraries(config_tests PRIVATE warhog_test_config)
target_link_options(config_tests PRIVATE -Wl,--wrap=rename -Wl,--wrap=fsync -Wl,--wrap=fopen)

add_contract(settings_exchange settings_save_handoff settings_exchange_tests.cpp ../main/recon/settings_exchange.cpp)
target_include_directories(settings_exchange_tests PRIVATE ../main)
target_link_libraries(settings_exchange_tests PRIVATE settings_mutex_sdk warhog_core)

add_contract(screen_input screen_idle_wake screen_input_tests.cpp)
target_include_directories(screen_input_tests PRIVATE ${device_dir}/include)
target_link_libraries(screen_input_tests PRIVATE warhog_core)

add_contract(beacon_clock beacon_schedule beacon_clock_tests.cpp)
target_include_directories(beacon_clock_tests PRIVATE ${instrument_dir})

add_contract(target_discovery vision_target_discovery target_discovery_tests.cpp
             ${instrument_dir}/vision/target_discovery.cpp)
target_include_directories(target_discovery_tests PRIVATE ${instrument_dir})
target_link_libraries(target_discovery_tests PRIVATE warhog_core)

add_contract(vision_session vision_dwell_brackets vision_session_tests.cpp)
target_include_directories(vision_session_tests PRIVATE ../main ${instrument_dir} ${device_dir}/include)
target_link_libraries(vision_session_tests PRIVATE warhog_core)

add_contract(vision_handoff vision_one_shot_boot vision_handoff_tests.cpp)
target_include_directories(vision_handoff_tests PRIVATE ${device_dir}/include)
target_link_libraries(vision_handoff_tests PRIVATE handoff_sdk warhog_core)

add_contract(care_session care_session_persistence care_session_tests.cpp ../main/recon/care_session.cpp)
target_include_directories(care_session_tests PRIVATE ../main)
target_link_libraries(care_session_tests PRIVATE handoff_sdk warhog_ui)

add_contract(board_transport gps_transport board_transport_tests.c ${board_dir}/battery_gauge.c)
target_include_directories(board_transport_tests PRIVATE ${board_dir}/include)
target_compile_options(board_transport_tests PRIVATE -Wpedantic)
target_link_libraries(board_transport_tests PRIVATE board_sdk m)

add_contract(wigle_ws35 wigle_ws35_header wigle_ws35_tests.cpp ../components/warhog_core/src/survey/csv_export.cpp)
target_compile_definitions(wigle_ws35_tests PRIVATE CONFIG_WARHOG_BOARD_WS_C5_35=1)
target_link_libraries(wigle_ws35_tests PRIVATE warhog_core)

add_contract(board_ws35 board_ws35_contracts board_ws35_tests.c ${board_dir}/battery_gauge.c)
target_compile_definitions(board_ws35_tests PRIVATE CONFIG_WARHOG_BOARD_WS_C5_35=1)
target_include_directories(board_ws35_tests PRIVATE ${board_dir}/include)
target_compile_options(board_ws35_tests PRIVATE -Wpedantic)
target_link_libraries(board_ws35_tests PRIVATE board_sdk m)

add_contract(c5_receiver c5_receiver c5_receiver_tests.c ${instrument_dir}/c5_receiver.c)
target_include_directories(c5_receiver_tests PRIVATE ${instrument_dir})
target_link_libraries(c5_receiver_tests PRIVATE receiver_sdk)

add_contract(fpv_search fpv_channel_search fpv_search_tests.cpp)
target_include_directories(fpv_search_tests PRIVATE ../fpv/main)
add_contract(fpv_readings fpv_page_readings fpv_readings_tests.cpp)
target_include_directories(fpv_readings_tests PRIVATE ../fpv/main)

add_contract(fpv_video fpv_analog_video fpv_video_tests.c)
target_include_directories(fpv_video_tests SYSTEM PRIVATE ../fpv/main/vendor)
target_link_libraries(fpv_video_tests PRIVATE m)
