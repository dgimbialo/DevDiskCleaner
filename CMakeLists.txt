cmake_minimum_required(VERSION 3.25)

# Static CRT everywhere: the GUI links MFC statically, so core and cli must match.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Keep the user-wide "vcpkg integrate install" out of this project (see CLAUDE.md rule 5).
set(CMAKE_VS_GLOBALS "VcpkgEnabled=false")

project(DevDiskCleaner VERSION 0.2.0 LANGUAGES CXX)

if(NOT MSVC)
  message(FATAL_ERROR "DevDiskCleaner is a Windows / MSVC project")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(/utf-8 /W4 /permissive- /EHsc /MP)
add_compile_definitions(UNICODE _UNICODE)

add_subdirectory(core)
add_subdirectory(cli)
add_subdirectory(gui)
