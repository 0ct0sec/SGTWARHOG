# Each production subsystem sees only the SDK headers supplied by its test double.
function(add_fake_sdk target provider)
    add_library(${target} INTERFACE)
    set(include_root "${CMAKE_CURRENT_BINARY_DIR}/${target}")
    foreach(header IN LISTS ARGN)
        get_filename_component(directory "${include_root}/${header}" DIRECTORY)
        file(MAKE_DIRECTORY "${directory}")
        file(CONFIGURE OUTPUT "${include_root}/${header}"
             CONTENT "#include \"@provider@\"\n" @ONLY)
    endforeach()
    target_include_directories(${target} INTERFACE "${include_root}" "${CMAKE_CURRENT_SOURCE_DIR}")
endfunction()

add_fake_sdk(board_sdk board_fake.h
    esp_err.h driver/gpio.h driver/i2c_master.h driver/spi_master.h driver/sdspi_host.h
    driver/uart.h esp_check.h esp_heap_caps.h esp_lcd_panel_io.h esp_lcd_panel_commands.h
    esp_lcd_panel_ops.h esp_lcd_panel_vendor.h esp_log.h esp_rom_sys.h esp_vfs_fat.h freertos/FreeRTOS.h
    freertos/queue.h freertos/semphr.h freertos/task.h sdmmc_cmd.h)

add_fake_sdk(network_sdk network_fake.hpp
    esp_crt_bundle.h esp_event.h esp_http_client.h esp_log.h esp_netif.h nvs_flash.h
    esp_sntp.h esp_timer.h esp_wifi.h freertos/FreeRTOS.h freertos/event_groups.h
    mbedtls/base64.h)

add_fake_sdk(handoff_sdk vision_handoff_fake.hpp
    esp_ota_ops.h esp_attr.h esp_system.h esp_app_format.h esp_random.h nvs.h nvs_flash.h)

add_fake_sdk(receiver_sdk c5_receiver_fake.h
    esp_event.h esp_idf_version.h esp_log.h esp_rom_sys.h esp_timer.h esp_wifi.h
    heap_memory_layout.h nvs_flash.h esp_private/esp_modem_clock.h soc/soc.h)

add_fake_sdk(settings_mutex_sdk settings_mutex_fake.hpp freertos/FreeRTOS.h freertos/semphr.h)
