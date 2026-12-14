# Seed editable examples once. Never overwrite a scene saved by its user.
if(NOT EXISTS "${example_dir}")
  file(COPY "${CMAKE_CURRENT_LIST_DIR}/../Samples/" DESTINATION "${example_dir}"
    FILES_MATCHING PATTERN "*.json" PATTERN "*.png" PATTERN "*.glb" PATTERN "*.lua" PATTERN "*.wav")
endif()
