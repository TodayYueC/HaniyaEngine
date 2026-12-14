# Seed editable examples once. Never overwrite a scene saved by its user.
if(NOT EXISTS "${example_dir}")
  file(COPY "${CMAKE_CURRENT_LIST_DIR}/../Samples/" DESTINATION "${example_dir}"
    FILES_MATCHING PATTERN "*.json" PATTERN "*.png" PATTERN "*.glb" PATTERN "*.lua" PATTERN "*.wav"
    PATTERN ".haniya" EXCLUDE)
endif()

# Older editor installations predate the scene checks. Add only absent suites.
foreach(scene Harbor Switchback)
  if(NOT EXISTS "${example_dir}/${scene}.check.json" AND EXISTS "${example_dir}/${scene}.json")
    file(COPY "${CMAKE_CURRENT_LIST_DIR}/../Samples/${scene}.check.json" DESTINATION "${example_dir}")
  endif()
endforeach()
