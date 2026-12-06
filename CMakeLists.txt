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
  # Resolve Recon from its component dependencies, as the standalone Spectrum project does.
  set(COMPONENTS main)
  include("$ENV{IDF_PATH}/tools/cmake/version.cmake")
  if("${IDF_VERSION_MAJOR}.${IDF_VERSION_MINOR}.${IDF_VERSION_PATCH}" VERSION_LESS "5.5.5")
    message(FATAL_ERROR "WARHOG needs ESP-IDF v5.5.5 or newer for safe LCD and SD sharing on SPI2.")
  endif()
  include("$ENV{IDF_PATH}/tools/cmake/project.cmake")
  project(sgtwarhog VERSION 0.1.0)

  # The modem owns a fixed SRAM bank in the instrument. Keep that requirement
  # out of Recon's memory layout and let both images use the same board drivers.
  include(ExternalProject)
  idf_build_get_property(idf_python PYTHON)
  set(analyser_build "${CMAKE_BINARY_DIR}/analyser")
  set(analyser_bin "${analyser_build}/warhog_analyser.bin")
  externalproject_add(warhog_analyser_image
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/analyser"
    BINARY_DIR "${analyser_build}"
    CMAKE_ARGS "-DIDF_TARGET=esp32c5" "-DPYTHON=${idf_python}" "-DPYTHON_DEPS_CHECKED=1"
               "-DSDKCONFIG=${analyser_build}/sdkconfig"
    BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --target app
    BUILD_ALWAYS 1 BUILD_BYPRODUCTS "${analyser_bin}" INSTALL_COMMAND "")
  partition_table_add_check_size_target(analyser_fits
    PARTITION_TYPE app PARTITION_SUBTYPE ota_0 BINARY_PATH "${analyser_bin}" DEPENDS warhog_analyser_image)
  add_custom_target(check_analyser ALL
    COMMAND "${CMAKE_COMMAND}" "-DRECON=${CMAKE_BINARY_DIR}/${CMAKE_PROJECT_NAME}.bin"
            "-DSPECTRUM=${analyser_bin}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_handoff.cmake"
    DEPENDS app analyser_fits
    COMMENT "Checking the Recon and Spectrum handoff descriptors"
    VERBATIM)
  esptool_py_flash_to_partition(flash analyser "${analyser_bin}")
  add_dependencies(flash check_analyser)
  add_dependencies(merge-bin check_analyser blank_ota_data partition_table_bin)
endif()
