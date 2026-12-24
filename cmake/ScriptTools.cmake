# What turns the TypeScript of games into JavaScript: the native compiler of TypeScript, which checks types, and
# esbuild, which writes the code. Both are programs that need nothing else. They stay beside the development tools,
# in "typescript", and never go to players.
if(WIN32)
  set(typescript_name win32-x64)
  set(typescript_hash 8b337c0f12bdd65c6377bee8a9457e0f9ad5684d738601af0557de550f4b6b66)
  set(esbuild_hash e842c63cb6d7ae26af2ea6290f8d5c7b4042d0d56adfb1ad1f7d9b9fdf3e3f2c)
else()
  set(typescript_name linux-x64)
  set(typescript_hash aebf2043dea481bfe914e5c5243c3cd988ab3b390a412340de0f96583938e866)
  set(esbuild_hash 822e9d5ff45b588f5af388f3ae17a4cd4d0d1b93d04220ee92956e941e7b8d9d)
endif()
FetchContent_Declare(typescript
  URL https://registry.npmjs.org/@typescript/typescript-${typescript_name}/-/typescript-${typescript_name}-7.1.2.tgz
  URL_HASH SHA256=${typescript_hash}
  SOURCE_SUBDIR unused)
FetchContent_Declare(esbuild
  URL https://registry.npmjs.org/@esbuild/${typescript_name}/-/${typescript_name}-0.25.0.tgz
  URL_HASH SHA256=${esbuild_hash}
  SOURCE_SUBDIR unused)
# The package with the program has no license text; the one of all platforms does.
FetchContent_Declare(esbuild_about
  URL https://registry.npmjs.org/esbuild/-/esbuild-0.25.0.tgz
  URL_HASH SHA256=b8f1eda6f66657b929c96660340bd4307b3d1718a8505d5e8e12ad8ea9ae8a10
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(typescript esbuild esbuild_about)

get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
set(HANIYA_SCRIPT_TOOLS "${PROJECT_BINARY_DIR}/typescript")
if(multi_config)
  set(HANIYA_SCRIPT_TOOLS "${PROJECT_BINARY_DIR}/$<CONFIG>/typescript")
endif()
set(esbuild_program "${esbuild_SOURCE_DIR}/bin/esbuild")
if(WIN32)
  set(esbuild_program "${esbuild_SOURCE_DIR}/esbuild.exe")
endif()
add_custom_command(OUTPUT "${HANIYA_SCRIPT_TOOLS}/version.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${typescript_SOURCE_DIR}/lib" "${HANIYA_SCRIPT_TOOLS}"
  COMMAND ${CMAKE_COMMAND} -E copy "${esbuild_program}" "${HANIYA_SCRIPT_TOOLS}"
  COMMAND ${CMAKE_COMMAND} -E echo "TypeScript 7.1.2, esbuild 0.25.0" > "${HANIYA_SCRIPT_TOOLS}/version.txt"
  DEPENDS "${esbuild_program}" "${CMAKE_CURRENT_LIST_FILE}" VERBATIM)
add_custom_target(haniya_script_tools ALL DEPENDS "${HANIYA_SCRIPT_TOOLS}/version.txt")
function(haniya_script_tools_install component)
  install(DIRECTORY "${typescript_SOURCE_DIR}/lib/" DESTINATION typescript COMPONENT ${component} USE_SOURCE_PERMISSIONS)
  install(PROGRAMS "${esbuild_program}" DESTINATION typescript COMPONENT ${component})
  install(FILES "${typescript_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME typescript.txt COMPONENT ${component})
  install(FILES "${typescript_SOURCE_DIR}/NOTICE.txt" DESTINATION licenses RENAME typescript-notice.txt COMPONENT ${component})
  install(FILES "${esbuild_about_SOURCE_DIR}/LICENSE.md" DESTINATION licenses RENAME esbuild.txt COMPONENT ${component})
endfunction()
