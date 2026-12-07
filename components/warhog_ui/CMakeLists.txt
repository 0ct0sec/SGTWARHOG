set(ui_sources
  src/boot/boot_screen.cpp
  src/boot/urboar_logo.cpp
  src/companion/motion.cpp
  src/companion/porkchop.cpp
  src/companion/pose.cpp
  src/companion/routines.cpp
  src/companion/sarge.cpp
  src/companion/sarge_lines.cpp
  src/companion/sarge_scene.cpp
  src/companion/speech.cpp
  src/companion/survey_reactions.cpp
  src/graphics/canvas.cpp
  src/graphics/theme.cpp
  src/instruments/fpv_ui.cpp
  src/instruments/signal_views.cpp
  src/instruments/spectrum_ui.cpp
  src/settings/keyboard.cpp
  src/settings/settings_editor.cpp
  src/settings/wifi_qr.cpp
  src/wardrive/actions.cpp
  src/wardrive/care.cpp
  src/wardrive/journal_comms.cpp
  src/wardrive/layout.cpp
  src/wardrive/navigation.cpp
  src/wardrive/recon.cpp
  src/wardrive/service_record.cpp
  src/widgets/battery_page.cpp
  src/widgets/modal.cpp
  src/widgets/mode_menu.cpp
  donor/qr/qrcodegen.c
)

if(WARHOG_HOST)
  add_library(warhog_ui ${ui_sources})
  target_include_directories(warhog_ui PUBLIC include ../warhog_board/include PRIVATE src donor)
  target_link_libraries(warhog_ui PUBLIC warhog_core)
  target_compile_options(warhog_ui PRIVATE -Wall -Wextra -Wpedantic)
  add_executable(warhog_ui_preview ../../tools/ui_preview.cpp)
  add_executable(sarge_preview ../../tools/sarge_preview.cpp)
  add_executable(spectrum_preview ../../tools/spectrum_preview.cpp)
  foreach(preview IN ITEMS warhog_ui_preview sarge_preview spectrum_preview)
    target_link_libraries(${preview} PRIVATE warhog_ui)
    target_compile_options(${preview} PRIVATE -Wall -Wextra -Wpedantic)
  endforeach()
  target_compile_options(warhog_ui_preview PRIVATE -UNDEBUG)
else()
  idf_component_register(SRCS ${ui_sources} INCLUDE_DIRS include PRIV_INCLUDE_DIRS src donor
    REQUIRES warhog_core warhog_board)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
endif()
