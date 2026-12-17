# One option picks the board for Recon and both instrument images:
#   ws28 (default)  Waveshare ESP32-C5-Touch-LCD-2.8
#   ws35            Waveshare ESP32-C5-Touch-LCD-3.5
# Both have 32 MB of flash and share partitions.csv.
set(WARHOG_BOARD "ws28" CACHE STRING "Target board: ws28 or ws35")
set_property(CACHE WARHOG_BOARD PROPERTY STRINGS ws28 ws35)
if(NOT WARHOG_BOARD MATCHES "^(ws28|ws35)$")
  message(FATAL_ERROR "WARHOG_BOARD is '${WARHOG_BOARD}'. Use ws28 or ws35.")
endif()

set(WARHOG_BOARD_DIR "${CMAKE_CURRENT_LIST_DIR}/../boards")

# The board's defaults come last, so they win over the shared ones.
macro(warhog_board_defaults)
  if(NOT WARHOG_BOARD STREQUAL "ws28")
    list(APPEND SDKCONFIG_DEFAULTS "${WARHOG_BOARD_DIR}/${WARHOG_BOARD}.defaults")
  endif()
endmacro()

# Defaults only fill in what an existing sdkconfig leaves open. One made for the
# other board would silently keep its pins.
function(warhog_check_board)
  idf_build_get_property(is_ws35 CONFIG_WARHOG_BOARD_WS_C5_35)
  if((WARHOG_BOARD STREQUAL "ws35" AND NOT is_ws35) OR (WARHOG_BOARD STREQUAL "ws28" AND is_ws35))
    idf_build_get_property(config SDKCONFIG)
    message(FATAL_ERROR "${config} was made for another board than ${WARHOG_BOARD}. "
                        "Use a separate build folder and sdkconfig for each board.")
  endif()
endfunction()
