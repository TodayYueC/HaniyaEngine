# Both command hosts and the editor use the same proposal, asset and check services.
add_library(haniya_operations Apps/Studio/Session.cpp Apps/Studio/Review.cpp Apps/Studio/Inbox.cpp
  Apps/Studio/QuickEdit.cpp Apps/Studio/Dispatch.cpp Apps/Projects.cpp Apps/Checks.cpp Engine/Checks.cpp)
target_link_libraries(haniya_operations PUBLIC haniya_decode)

if(NOT HANIYA_BUILD_EDITOR)
  add_executable(haniya Apps/Command.cpp Apps/OfflineCommand.cpp)
  target_link_libraries(haniya PRIVATE haniya_operations)
  install(TARGETS haniya RUNTIME DESTINATION . COMPONENT Tools)

  if(BUILD_TESTING)
    add_test(NAME OfflineCommand COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tests/OfflineCommand.py"
      $<TARGET_FILE:haniya>)
  endif()
endif()

if(BUILD_TESTING)
  set(graphics_arg)
  if(HANIYA_BUILD_EDITOR AND HANIYA_GRAPHICS_TESTS)
    set(graphics_arg --graphics)
  endif()
  add_executable(haniya_v1 Compatibility/V1/Read.cpp)
  target_link_libraries(haniya_v1 PRIVATE haniya_core)
  add_test(NAME V1Compatibility COMMAND Python3::Interpreter
    "${PROJECT_SOURCE_DIR}/Tests/CompareV1.py" $<TARGET_FILE:haniya_v1> $<TARGET_FILE:haniya>)
  add_test(NAME V1Game COMMAND Python3::Interpreter
    "${PROJECT_SOURCE_DIR}/Tests/CompareV1.py" $<TARGET_FILE:haniya_v1> $<TARGET_FILE:haniya_v1next>)
  add_executable(StreetTests Tests/Contracts/StreetTests.cpp)
  target_link_libraries(StreetTests PRIVATE haniya_gameapi haniya_modelimport)
  add_test(NAME Street COMMAND StreetTests "${PROJECT_SOURCE_DIR}/Samples")
  add_executable(ProjectsTests Tests/ProjectsTests.cpp)
  target_link_libraries(ProjectsTests PRIVATE haniya_operations)
  add_test(NAME Projects COMMAND ProjectsTests "${PROJECT_SOURCE_DIR}/Samples")
  foreach(suite Dispatch Inbox)
    add_executable(${suite}Tests Tests/${suite}Tests.cpp)
    target_link_libraries(${suite}Tests PRIVATE haniya_operations)
    add_test(NAME ${suite} COMMAND ${suite}Tests)
  endforeach()
  add_test(NAME Agent COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tests/Agent.py"
    $<TARGET_FILE:haniya> "${PROJECT_SOURCE_DIR}/Samples/Harbor.json")
  add_test(NAME Proposals COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tests/Proposals.py" $<TARGET_FILE:haniya>)
  add_test(NAME Checks COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tests/Checks.py"
    $<TARGET_FILE:haniya> ${graphics_arg})
  if(TARGET assetpack)
    foreach(suite Textures Models Script Audio)
      add_test(NAME ${suite} COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tests/${suite}.py"
        $<TARGET_FILE:haniya> $<TARGET_FILE:assetpack> ${graphics_arg})
    endforeach()
  endif()
endif()
