add_executable(DevDiskCleanerCli main.cpp cli.rc)
target_link_libraries(DevDiskCleanerCli PRIVATE ddc_core)
target_compile_definitions(DevDiskCleanerCli PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
add_custom_command(TARGET DevDiskCleanerCli POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${PROJECT_SOURCE_DIR}/rules/rules.json $<TARGET_FILE_DIR:DevDiskCleanerCli>/rules.json)
