# The raw sample ABI is private. Keep its implementing binaries pinned
# independently of the IDF tag, including when components are overridden.
idf_component_get_property(c5_phy_dir esp_phy COMPONENT_DIR)
function(check_c5_phy_archive archive expected)
    set(path "${c5_phy_dir}/lib/esp32c5/${archive}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(SHA256 "${path}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Unqualified C5 analyser PHY archive ${archive}: ${actual}")
    endif()
endfunction()
check_c5_phy_archive(libphy.a dbf33c418c8d408d4005c849d12a1432deea82e2e5e57de3c8ddf914d104fffb)
check_c5_phy_archive(librftest.a 0f9680b41612762d854accf2334412e3e01b206a3ec290bbbb232842fdaec7ba)
target_linker_script(${COMPONENT_LIB} INTERFACE "${CMAKE_CURRENT_LIST_DIR}/c5_receiver.ld")
