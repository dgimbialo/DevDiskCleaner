# Static MFC (CMAKE_MFC_FLAG 1) so the exe runs without the MFC redistributable.
set(CMAKE_MFC_FLAG 1)
add_executable(DevDiskCleaner WIN32
  App.cpp
  App.h
  MainDlg.cpp
  MainDlg.h
  FoldersDlg.cpp
  FoldersDlg.h
  DiscoverDlg.cpp
  DiscoverDlg.h
  CleanDlg.cpp
  CleanDlg.h
  Colors.h
  framework.h
  resource.h
  DevDiskCleaner.rc
  app.manifest
)
target_link_libraries(DevDiskCleaner PRIVATE ddc_core)
# Unicode MFC needs the wide entry point.
target_link_options(DevDiskCleaner PRIVATE /ENTRY:wWinMainCRTStartup)
add_custom_command(TARGET DevDiskCleaner POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${PROJECT_SOURCE_DIR}/rules/rules.json $<TARGET_FILE_DIR:DevDiskCleaner>/rules.json)
# The window runs the console tool elevated for the items that need administrator rights,
# so the tool must sit next to it.
add_dependencies(DevDiskCleaner DevDiskCleanerCli)
add_custom_command(TARGET DevDiskCleaner POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          $<TARGET_FILE:DevDiskCleanerCli> $<TARGET_FILE_DIR:DevDiskCleaner>/DevDiskCleanerCli.exe)
