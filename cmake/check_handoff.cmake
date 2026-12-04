# vision_handoff.cpp reads this custom descriptor immediately after the ESP image
# header (24 bytes), first segment header (8), and app descriptor (256).
function(read_handoff image output)
  file(READ "${image}" descriptor OFFSET 288 LIMIT 12 HEX)
  string(LENGTH "${descriptor}" length)
  string(HEX "WHIQ" magic)
  if(NOT length EQUAL 24 OR NOT descriptor MATCHES "^${magic}" OR descriptor MATCHES "00000000$")
    message(FATAL_ERROR "Missing Vision handoff descriptor or RTC address in ${image}")
  endif()
  set(${output} "${descriptor}" PARENT_SCOPE)
endfunction()

read_handoff("${RECON}" recon_descriptor)
read_handoff("${SPECTRUM}" spectrum_descriptor)
if(NOT recon_descriptor STREQUAL spectrum_descriptor)
  message(FATAL_ERROR "Vision handoff version or RTC address differs between Recon and Spectrum")
endif()
