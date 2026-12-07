if(NOT EXISTS "${MAP_FILE}")
  message(FATAL_ERROR "Link map was not generated")
endif()
file(READ "${MAP_FILE}" map)
if(NOT map MATCHES "__config_journal_sector6_start__ = 0x0?8040000")
  message(FATAL_ERROR "Reserved journal sector symbols are absent from link map")
endif()
if(NOT DEFINED BIN_FILE OR NOT EXISTS "${BIN_FILE}")
  message(FATAL_ERROR "Application binary was not generated")
endif()
if(NOT DEFINED ELF_FILE OR NOT EXISTS "${ELF_FILE}")
  message(FATAL_ERROR "Application ELF was not generated")
endif()
if(NOT DEFINED READELF_EXECUTABLE OR NOT EXISTS "${READELF_EXECUTABLE}")
  message(FATAL_ERROR "readelf executable is unavailable for application segment validation")
endif()
file(SIZE "${BIN_FILE}" application_size)
if(application_size GREATER 65536)
  message(FATAL_ERROR "Application binary is ${application_size} bytes and exceeds sectors 0-3 ending at 0x08010000")
endif()

execute_process(
  COMMAND "${READELF_EXECUTABLE}" -lW "${ELF_FILE}"
  RESULT_VARIABLE readelf_result
  OUTPUT_VARIABLE program_headers
  ERROR_VARIABLE readelf_error)
if(NOT readelf_result EQUAL 0)
  message(FATAL_ERROR "Could not inspect ELF load segments: ${readelf_error}")
endif()

# Check all loadable bytes whose physical image belongs to the STM32 Flash
# region. This includes the RAM data segment's Flash source image.
string(REGEX MATCHALL
  "LOAD[ \t]+0x[0-9A-Fa-f]+[ \t]+0x[0-9A-Fa-f]+[ \t]+0x[0-9A-Fa-f]+[ \t]+0x[0-9A-Fa-f]+"
  load_segments "${program_headers}")
if(NOT load_segments)
  message(FATAL_ERROR "ELF contains no parseable LOAD segments")
endif()
foreach(load_segment IN LISTS load_segments)
  string(REGEX MATCH
    "LOAD[ \t]+0x[0-9A-Fa-f]+[ \t]+0x[0-9A-Fa-f]+[ \t]+(0x[0-9A-Fa-f]+)[ \t]+(0x[0-9A-Fa-f]+)"
    segment_match "${load_segment}")
  set(segment_physaddr "${CMAKE_MATCH_1}")
  set(segment_filesize "${CMAKE_MATCH_2}")
  math(EXPR segment_end "${segment_physaddr} + ${segment_filesize}")
  if(segment_physaddr GREATER_EQUAL 0x08000000 AND segment_physaddr LESS 0x08080000)
    if(segment_end GREATER 0x08010000)
      message(FATAL_ERROR
        "ELF LOAD segment ${segment_physaddr}..${segment_end} exceeds application sectors 0-3 ending at 0x08010000")
    endif()
  endif()
endforeach()
message(STATUS "Application Flash: 0x08000000..0x0800FFFF (${application_size} bytes); sectors 6-7 reserved")
