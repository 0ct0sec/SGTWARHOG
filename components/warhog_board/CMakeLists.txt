idf_component_register(
    SRCS "warhog_board.c" "battery_gauge.c" "qmi8658.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_uart fatfs sdmmc
)
