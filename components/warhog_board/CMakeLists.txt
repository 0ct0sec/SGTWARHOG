set(sources "warhog_board.c" "battery_gauge.c" "qmi8658.c")
if(CONFIG_WARHOG_BOARD_WS_C5_35)
  list(APPEND sources "board_ws_c5_35.c" "lc76g.c")
endif()
idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_uart fatfs sdmmc
)

# The 3.5-inch board scales every pixel it sends, in this file. At -Og a full redraw
# takes about 92 ms on the board, at -O2 about 77.
if(CONFIG_WARHOG_BOARD_WS_C5_35)
    set_source_files_properties("warhog_board.c" PROPERTIES COMPILE_OPTIONS "-O2")
endif()
