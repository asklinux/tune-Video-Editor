cmake_minimum_required(VERSION 3.24)

project(TuneVideoEditor
  VERSION 0.1.0
  DESCRIPTION "C++ video editor foundation for Linux"
  LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TUNE_BUILD_TESTS "Build smoke/unit tests" ON)
option(TUNE_BUILD_GTK_APP "Build GTK desktop application when GTK 3 is available" ON)
option(TUNE_REQUIRE_PRO_DEPS "Fail configure when professional media dependencies are missing" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(Dependencies)

add_library(tune_core
  src/core/Project.cpp
  src/core/Timeline.cpp
  src/core/TimelineModel.cpp
  src/editor/CommandManager.cpp
  src/editor/CommandRegistry.cpp
  src/editor/EditingSession.cpp
  src/editor/TimelineController.cpp
  src/editor/TimelineView.cpp
  src/effects/EffectCatalog.cpp
  src/export/ExportEngine.cpp
  src/export/ExportPreset.cpp
  src/media/MediaTypes.cpp
  src/render/RenderPlan.cpp
)

target_include_directories(tune_core
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(tune_core PUBLIC cxx_std_20)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(tune_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(TUNE_BUILD_GTK_APP AND TUNE_GTK3_FOUND AND TUNE_GSTREAMER_FOUND)
  add_executable(tune-editor src/gui/GtkEditorApp.cpp)
  target_link_libraries(tune-editor PRIVATE tune_core PkgConfig::GTK3 PkgConfig::GSTREAMER)
  target_compile_definitions(tune-editor PRIVATE
    TUNE_HAS_GTK=1
    TUNE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    TUNE_DATA_DIR="${CMAKE_INSTALL_PREFIX}/share/tune-videoeditor"
  )
else()
  message(FATAL_ERROR "GTK 3 and GStreamer development packages are required for the GUI-only application")
endif()

if(TUNE_BUILD_TESTS)
  enable_testing()
  add_executable(tune-smoke tests/smoke.cpp)
  target_link_libraries(tune-smoke PRIVATE tune_core)
  add_test(NAME tune-smoke COMMAND tune-smoke)

  find_program(TUNE_XVFB_RUN xvfb-run)
  if(TUNE_XVFB_RUN AND TARGET tune-editor)
    add_test(NAME tune-gui-smoke COMMAND ${TUNE_XVFB_RUN} -a $<TARGET_FILE:tune-editor> --smoke-exit)
  endif()
endif()

install(TARGETS tune-editor RUNTIME DESTINATION bin)
install(DIRECTORY presets DESTINATION share/tune-videoeditor)
install(DIRECTORY assets DESTINATION share/tune-videoeditor)
install(FILES logo.png DESTINATION share/tune-videoeditor)
