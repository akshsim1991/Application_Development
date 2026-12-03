cmake_minimum_required(VERSION 3.16)
project(FeatherPDF VERSION 2026.12.03.1 LANGUAGES CXX)
# The version is the release date: 2026.11.27 (a second release the same day: 2026.11.27.1). A release that adds
# features has a name of its own (a Ford car), shown with the number in About and the status bar; a fix keeps the name.
set(FEATHER_CODENAME "Cortina")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The layout: shared/ is the PDF engine both apps use (tables, header and footer, page objects, forms, ...),
# Windows/ the Windows app and its installer, macOS/ the Mac app, iOS/ the iPhone and iPad app.

# The build date (About, file properties): buildinfo.h is written on every build and changes when the date does.
add_custom_target(buildinfo ALL
  COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_BINARY_DIR}/buildinfo.h -DVERSION=${PROJECT_VERSION} -P ${CMAKE_SOURCE_DIR}/cmake/buildinfo.cmake
  BYPRODUCTS ${CMAKE_BINARY_DIR}/buildinfo.h)

if(WIN32)
  enable_language(RC)
  add_subdirectory(Windows)
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  enable_language(OBJCXX)
  add_subdirectory(iOS)
elseif(APPLE)
  enable_language(OBJCXX)
  add_subdirectory(macOS)
else()
  # Linux: only the engine check (tests/engine), which shows the shared code builds and works off Windows.
  add_subdirectory(tests/engine)
endif()
