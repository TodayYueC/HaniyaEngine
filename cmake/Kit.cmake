# The development package: everything that makes games, without a compiler, Python or Node.js on the computer.
#   cmake --install <build> --config Release --component Kit --prefix <folder>

# Beside haniya, what haniya pack gives to players: "standard", and what games with their own shader compiler have besides.
set(players "$<TARGET_FILE_DIR:haniya>/players")
add_custom_command(OUTPUT "${PROJECT_BINARY_DIR}/players-$<CONFIG>.txt"
  COMMAND ${CMAKE_COMMAND} -E rm -rf "${players}"
  COMMAND ${CMAKE_COMMAND} --install "${PROJECT_BINARY_DIR}" --config $<CONFIG> --component Player --prefix "${players}/standard"
  COMMAND ${CMAKE_COMMAND} --install "${PROJECT_BINARY_DIR}" --config $<CONFIG> --component PlayerShaders --prefix "${players}/shaders"
  COMMAND ${CMAKE_COMMAND} -E touch "${PROJECT_BINARY_DIR}/players-$<CONFIG>.txt"
  DEPENDS player player-shaders "${CMAKE_CURRENT_LIST_FILE}" LICENSE ThirdParty.md VERBATIM)
add_custom_target(haniya_players ALL DEPENDS "${PROJECT_BINARY_DIR}/players-$<CONFIG>.txt")

install(TARGETS haniya RUNTIME DESTINATION . COMPONENT Kit)
install(DIRECTORY "${players}/" DESTINATION players COMPONENT Kit USE_SOURCE_PERMISSIONS)
install(FILES "${HANIYA_FONT_SANS_SC}" DESTINATION fonts COMPONENT Kit)
if(WIN32)
  install(FILES ${HANIYA_SLANG_RUNTIME} DESTINATION . COMPONENT Kit)
else()
  install(DIRECTORY "${slang_SOURCE_DIR}/lib/" DESTINATION . COMPONENT Kit FILES_MATCHING PATTERN "libslang-compiler.so*" PATTERN "libslang-glsl*.so*")
endif()
haniya_script_tools_install(Kit)
install(FILES "${slang_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME slang.txt COMPONENT Kit)
install(FILES "${acorn_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME acorn.txt COMPONENT Kit)
install(FILES "${miniz_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME miniz.txt COMPONENT Kit)
if(vulkan_editor)
  install(FILES "${imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION licenses RENAME imgui.txt COMPONENT Kit)
endif()

install(FILES Docs/Kit.md DESTINATION . RENAME README.md COMPONENT Kit)
install(FILES LICENSE DESTINATION . COMPONENT Kit)
install(FILES Docs/GameDevelopment.md DESTINATION Docs COMPONENT Kit)
foreach(doc Script Runtime Renderer Generation Import Outside Editing Cook Package Packages Physics Animation Navigation Audio Scenes Extensions Text 2D)
  install(FILES "Docs/Contracts/${doc}.md" DESTINATION Docs/Contracts COMPONENT Kit)
endforeach()
install(FILES Docs/Decisions/D-009-CapabilityFirst.md Docs/Decisions/D-010-RealAssetsAndNativeScripts.md Docs/Decisions/D-011-CompiledScripts.md DESTINATION Docs/Decisions COMPONENT Kit)
# Without dist/, which every command makes from src/ when it is not there.
install(DIRECTORY Samples/Basics Samples/Extensions DESTINATION Samples COMPONENT Kit PATTERN dist EXCLUDE PATTERN .haniya EXCLUDE PATTERN node_modules EXCLUDE PATTERN "*.py" EXCLUDE PATTERN "*.map" EXCLUDE)
install(DIRECTORY Samples/Games/StylizedBay Samples/Games/Starter DESTINATION Samples/Games COMPONENT Kit PATTERN dist EXCLUDE PATTERN .haniya EXCLUDE PATTERN node_modules EXCLUDE PATTERN "*.py" EXCLUDE PATTERN "*.map" EXCLUDE)
install(FILES Engine/Extensions/include/haniya/ext.hpp Engine/Extensions/include/haniya/ext_table.hpp Engine/Extensions/include/haniya/ext_save.hpp Engine/Extensions/include/haniya/ext_abi.h Engine/Extensions/include/haniya/ext_content.h Engine/Extensions/include/haniya/ext_vulkan.h DESTINATION Engine/Extensions/include/haniya COMPONENT Kit)
if(TARGET starter_ext)
  install(TARGETS starter_ext LIBRARY DESTINATION Samples/Games/Starter/Extensions COMPONENT Kit)
endif()
