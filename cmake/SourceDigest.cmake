# haniya_source_digest(<header> <constant> <pattern>...) writes a digest of the engine's own sources, so
# that a changed importer or operator never answers with what an older one left in a build cache.
if(CMAKE_SCRIPT_MODE_FILE)
  file(STRINGS "${LIST}" sources)
  set(all "${TOOLCHAIN}")
  foreach(source IN LISTS sources)
    file(READ "${source}" text HEX)
    string(REPLACE "0d0a" "0a" text "${text}")
    string(SHA256 digest "${text}")
    string(APPEND all "${digest}\n")
  endforeach()
  string(SHA256 digest "${all}")
  string(SUBSTRING "${digest}" 0 16 digest)
  file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT "constexpr char ${CONSTANT}[] = \"${digest}\";\n" @ONLY)
  return()
endif()
function(haniya_source_digest header constant)
  file(GLOB_RECURSE sources CONFIGURE_DEPENDS LIST_DIRECTORIES false ${ARGN})
  list(SORT sources)
  string(REPLACE ";" "\n" lines "${sources}")
  file(CONFIGURE OUTPUT "${header}.txt" CONTENT "${lines}\n" @ONLY)
  add_custom_command(OUTPUT "${header}"
    COMMAND ${CMAKE_COMMAND} "-DLIST=${header}.txt" "-DOUTPUT=${header}" "-DCONSTANT=${constant}"
      "-DTOOLCHAIN=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} $<CONFIG>" -P "${PROJECT_SOURCE_DIR}/cmake/SourceDigest.cmake"
    DEPENDS ${sources} "${header}.txt" "${PROJECT_SOURCE_DIR}/cmake/SourceDigest.cmake"
    VERBATIM)
endfunction()
