cmake_minimum_required(VERSION 3.20)
option(WARHOG_HOST "Build host verification and UI preview" OFF)
if(WARHOG_HOST)
  project(sgtwarhog_host LANGUAGES C CXX)
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  find_package(Python3 COMPONENTS Interpreter)
  enable_testing()
  add_subdirectory(components/warhog_core)
  add_subdirectory(components/warhog_store)
  add_subdirectory(components/warhog_ui)
  add_subdirectory(tests)
else()
  set(IDF_TARGET esp32c5)
  include(cmake/board.cmake)
  set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
  warhog_board_defaults()
  # Resolve Recon from its component dependencies, as the standalone Spectrum project does.
  set(COMPONENTS main)
  include("$ENV{IDF_PATH}/tools/cmake/version.cmake")
  if("${IDF_VERSION_MAJOR}.${IDF_VERSION_MINOR}.${IDF_VERSION_PATCH}" VERSION_LESS "5.5.5")
    message(FATAL_ERROR "WARHOG needs ESP-IDF v5.5.5 or newer for safe LCD and SD sharing on SPI2.")
  endif()
  include("$ENV{IDF_PATH}/tools/cmake/project.cmake")
  project(sgtwarhog VERSION 0.1.0)
  warhog_check_board()

  # Each instrument owns its modem state and memory layout until it reboots.
  include(ExternalProject)
  idf_build_get_property(idf_python PYTHON)
  function(add_instrument_image name subtype)
    set(image_build "${CMAKE_BINARY_DIR}/${name}")
    set(binary "${image_build}/warhog_${name}.bin")
    externalproject_add(warhog_${name}_image
      SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/${name}"
      BINARY_DIR "${image_build}"
      CMAKE_ARGS "-DIDF_TARGET=esp32c5" "-DPYTHON=${idf_python}" "-DPYTHON_DEPS_CHECKED=1"
                 "-DSDKCONFIG=${image_build}/sdkconfig" "-DWARHOG_BOARD=${WARHOG_BOARD}"
      BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --target app
      BUILD_ALWAYS 1 BUILD_BYPRODUCTS "${binary}" INSTALL_COMMAND "")
    partition_table_add_check_size_target(${name}_fits
      PARTITION_TYPE app PARTITION_SUBTYPE ${subtype} BINARY_PATH "${binary}" DEPENDS warhog_${name}_image)
    esptool_py_flash_to_partition(flash ${name} "${binary}")
  endfunction()
  add_instrument_image(analyser ota_0)
  add_instrument_image(fpv ota_1)
  add_custom_target(check_analyser
    COMMAND "${CMAKE_COMMAND}" "-DRECON=${CMAKE_BINARY_DIR}/${CMAKE_PROJECT_NAME}.bin"
            "-DSPECTRUM=${CMAKE_BINARY_DIR}/analyser/warhog_analyser.bin" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_handoff.cmake"
    DEPENDS app analyser_fits
    COMMENT "Checking the Recon and Spectrum handoff descriptors"
    VERBATIM)
  add_custom_target(check_instruments ALL DEPENDS check_analyser fpv_fits)
  add_dependencies(flash check_instruments)
  add_dependencies(merge-bin check_instruments blank_ota_data partition_table_bin)
endif()
