add_library(ddc_core STATIC
  include/ddc/Json.h
  include/ddc/Text.h
  include/ddc/Model.h
  include/ddc/Fs.h
  include/ddc/Rules.h
  include/ddc/ProjectIndex.h
  include/ddc/VsInventory.h
  include/ddc/Engine.h
  include/ddc/Discovery.h
  include/ddc/Cleaner.h
  src/Json.cpp
  src/Text.cpp
  src/Model.cpp
  src/Fs.cpp
  src/Rules.cpp
  src/ProjectIndex.cpp
  src/VsInventory.cpp
  src/Engine.cpp
  src/Discovery.cpp
  src/Cleaner.cpp
  src/Report.cpp
)
target_include_directories(ddc_core PUBLIC include)
target_compile_definitions(ddc_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(ddc_core PUBLIC shell32 advapi32)
