set(store_sources
    src/journal_store.cpp
    src/batch_files.cpp
    src/export_batches.cpp
    src/upload_receipts.cpp)

if(WARHOG_HOST)
    add_library(warhog_store STATIC ${store_sources})
    target_include_directories(warhog_store PUBLIC include)
    target_link_libraries(warhog_store PUBLIC warhog_core)
    target_compile_options(warhog_store PRIVATE -Wall -Wextra -Wpedantic)
else()
    idf_component_register(SRCS ${store_sources} INCLUDE_DIRS "include"
                           REQUIRES warhog_core PRIV_REQUIRES vfs)
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
endif()
