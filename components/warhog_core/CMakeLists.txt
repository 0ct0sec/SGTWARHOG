set(core_sources
    src/battery_profile.cpp
    src/care.cpp
    src/config.cpp
    src/text.cpp
    src/navigation/gnss.cpp
    src/navigation/navigation.cpp
    src/signal/beacon_vision.cpp
    src/signal/bearing_fit.cpp
    src/signal/raw_vision.cpp
    src/signal/signal_plot.cpp
    src/signal/spectrum.cpp
    src/survey/csv_export.cpp
    src/survey/journal.cpp
    src/survey/observation.cpp
    src/survey/progression.cpp
    src/survey/survey_engine.cpp
)

if(WARHOG_HOST)
    add_library(warhog_core STATIC ${core_sources})
    target_include_directories(warhog_core PUBLIC include)
    target_compile_features(warhog_core PUBLIC cxx_std_17)
    add_executable(journal_export ../../tools/journal_export.cpp)
    target_link_libraries(journal_export PRIVATE warhog_core)
    target_compile_options(journal_export PRIVATE -Wall -Wextra -Wpedantic)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME journal_export_contracts COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/core_export_tests.py $<TARGET_FILE:journal_export>)
    endif()
else()
    idf_component_register(SRCS ${core_sources} INCLUDE_DIRS "include")
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
endif()
