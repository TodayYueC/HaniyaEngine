# Seed editable examples once. Never overwrite a scene saved by its user.
if(NOT EXISTS "${example_dir}")
  file(COPY "${CMAKE_CURRENT_LIST_DIR}/../Samples/" DESTINATION "${example_dir}"
    FILES_MATCHING PATTERN "*.json" PATTERN "*.lua"
    PATTERN "*.png" PATTERN "*.jpg" PATTERN "*.jpeg" PATTERN "*.gif" PATTERN "*.bmp" PATTERN "*.tga"
    PATTERN "*.glb" PATTERN "*.gltf" PATTERN "*.bin" PATTERN "*.obj"
    PATTERN "*.wav" PATTERN "*.mp3" PATTERN "*.ogg" PATTERN "*.flac"
    PATTERN ".haniya" EXCLUDE)
endif()

# Older editor installations predate the scene checks. Add only absent suites.
foreach(scene Harbor Switchback)
  if(NOT EXISTS "${example_dir}/${scene}.check.json" AND EXISTS "${example_dir}/${scene}.json")
    file(COPY "${CMAKE_CURRENT_LIST_DIR}/../Samples/${scene}.check.json" DESTINATION "${example_dir}")
  endif()
endforeach()
