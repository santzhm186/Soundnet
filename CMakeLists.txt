cmake_minimum_required(VERSION 3.21)

project(Soundnet VERSION 3.0.0 LANGUAGES CXX)

# Windows Studio and the CLI share the graph, node and rendering code with App/AU.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

option(SOUNDNET_BUILD_PORTABLE_CLI "Build the portable offline CLI" ON)
option(SOUNDNET_BUILD_PORTABLE_TESTS "Build dependency-free C++ tests" ON)
option(SOUNDNET_BUILD_PORTABLE_NODE_TESTS "Build independent portable node tests" OFF)
option(SOUNDNET_BUILD_WASAPI "Build the Windows shared-mode output adapter" ON)
option(SOUNDNET_BUILD_WINDOWS_GUI "Build the native Windows studio GUI" ON)
option(SOUNDNET_ENABLE_WARNINGS "Enable useful compiler warnings" ON)
option(SOUNDNET_ENABLE_SANITIZERS "Enable AddressSanitizer (or ASan/UBSan on non-MSVC)" OFF)

# The standalone ZIP works on machines without Visual Studio or a separate
# VC++ runtime installation. Sanitized builds use the toolset's dynamic runtime.
if(MSVC AND NOT SOUNDNET_ENABLE_SANITIZERS AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(soundnet_headers INTERFACE)
target_include_directories(soundnet_headers INTERFACE "${PROJECT_SOURCE_DIR}")
target_compile_features(soundnet_headers INTERFACE cxx_std_17)
if(WIN32)
  target_compile_definitions(soundnet_headers INTERFACE UNICODE _UNICODE NOMINMAX)
endif()

# Keep the generated registry in the source tree for the existing macOS build,
# but make stale-registry failures visible in portable CI when Python is present.
find_package(Python3 3.8 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_custom_target(soundnet-registry-check
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/generate-node-registry.py" --check
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    COMMENT "Checking generated node registry")
endif()

find_package(Threads REQUIRED)

if(SOUNDNET_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  # /RTC1 is incompatible with the MSVC address sanitizer in Debug.
  string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  get_filename_component(msvc_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
  set(asan_runtime "${msvc_bin}/clang_rt.asan_dynamic-x86_64.dll")
  if(NOT EXISTS "${asan_runtime}" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Install the MSVC x64 AddressSanitizer component for this toolset.")
  endif()
  # Make the runtime available even outside a Visual Studio developer shell.
  set(asan_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
  if(CMAKE_CONFIGURATION_TYPES)
    string(APPEND asan_dir "/$<CONFIG>")
  endif()
  add_custom_target(soundnet-asan-runtime
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${asan_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${asan_runtime}" "${asan_dir}/"
    VERBATIM)
endif()

function(soundnet_enable_test_assertions target)
  if(MSVC)
    target_compile_options("${target}" PRIVATE /UNDEBUG)
  else()
    target_compile_options("${target}" PRIVATE -UNDEBUG)
  endif()
endfunction()

function(soundnet_configure_target target)
  target_link_libraries("${target}" PRIVATE soundnet_headers Threads::Threads)
  if(TARGET soundnet-registry-check)
    add_dependencies("${target}" soundnet-registry-check)
  endif()
  if(TARGET soundnet-asan-runtime)
    add_dependencies("${target}" soundnet-asan-runtime)
  endif()
  if(MSVC)
    target_compile_options("${target}" PRIVATE /permissive- /utf-8 /EHsc)
    if(SOUNDNET_ENABLE_WARNINGS)
      target_compile_options("${target}" PRIVATE /W4)
    endif()
  elseif(SOUNDNET_ENABLE_WARNINGS)
    target_compile_options("${target}" PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(SOUNDNET_ENABLE_SANITIZERS)
    if(MSVC)
      # MSVC/clang-cl supports ASan, but not the GCC-style UBSan switch.
      target_compile_options("${target}" PRIVATE /fsanitize=address)
      target_link_options("${target}" PRIVATE /INCREMENTAL:NO)
    else()
      target_compile_options("${target}" PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options("${target}" PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
endfunction()

if(WIN32 AND SOUNDNET_BUILD_WASAPI)
  add_library(soundnet-wasapi STATIC platform/audio/WasapiOutput.cpp)
  soundnet_configure_target(soundnet-wasapi)
  target_compile_definitions(soundnet-wasapi PUBLIC SOUNDNET_HAS_WASAPI=1)
  target_link_libraries(soundnet-wasapi PUBLIC ole32 avrt uuid)
endif()

if(SOUNDNET_BUILD_PORTABLE_CLI)
  add_executable(soundnet-portable tools/soundnet-portable.cpp)
  soundnet_configure_target(soundnet-portable)
  if(TARGET soundnet-wasapi)
    target_link_libraries(soundnet-portable PRIVATE soundnet-wasapi)
  endif()
  install(TARGETS soundnet-portable RUNTIME DESTINATION .)
endif()

if(WIN32 AND (SOUNDNET_BUILD_WINDOWS_GUI OR SOUNDNET_BUILD_PORTABLE_TESTS))
  add_library(soundnet-studio-core STATIC platform/windows/WindowsStudio.cpp)
  soundnet_configure_target(soundnet-studio-core)
  if(TARGET soundnet-wasapi)
    target_link_libraries(soundnet-studio-core PUBLIC soundnet-wasapi)
  endif()
endif()
if(WIN32 AND SOUNDNET_BUILD_WINDOWS_GUI)
  add_executable(soundnet-studio WIN32 tools/soundnet-windows.cpp)
  soundnet_configure_target(soundnet-studio)
  target_link_libraries(soundnet-studio PRIVATE soundnet-studio-core
    user32 gdi32 gdiplus dwmapi uxtheme comdlg32 comctl32 shell32 ole32)
  install(TARGETS soundnet-studio RUNTIME DESTINATION .)
endif()

install(FILES LICENSE NOTICE DESTINATION .)
install(FILES examples/three-voice-arrangement.v4.json examples/composition.json
  examples/filter-reverb-noise.json examples/layered-arp.json
  examples/metronome-click.json examples/Soundnet1.json DESTINATION examples)
# Some Windows ZIP extractors assume the local code page for archive names.
# Ship a standalone guide with an ASCII filename and no source-tree links.
install(FILES docs/Windows-开发与性能.md DESTINATION . RENAME README.md)
if(WIN32 AND NOT SOUNDNET_ENABLE_SANITIZERS)
  set(CPACK_GENERATOR ZIP)
  set(CPACK_PACKAGE_VENDOR "Santzhm186")
  set(CPACK_PACKAGE_FILE_NAME "Soundnet-${PROJECT_VERSION}-Windows-${CMAKE_SYSTEM_PROCESSOR}")
  include(CPack)
endif()

if(SOUNDNET_BUILD_PORTABLE_TESTS)
  enable_testing()
  if(TARGET soundnet-portable)
    add_test(NAME PortableSelfTest COMMAND soundnet-portable --self-test)
  endif()
  if(Python3_Interpreter_FOUND)
    add_test(NAME NodeRegistryGeneratorTests
      COMMAND "${Python3_EXECUTABLE}" -I -B "${PROJECT_SOURCE_DIR}/tests/NodeRegistryGeneratorTests.py")
    set_tests_properties(NodeRegistryGeneratorTests PROPERTIES
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    if(TARGET soundnet-portable)
      add_test(NAME PortableCliTests COMMAND "${Python3_EXECUTABLE}" -I -B
        "${PROJECT_SOURCE_DIR}/tests/PortableCliTests.py" "$<TARGET_FILE:soundnet-portable>"
        "${PROJECT_SOURCE_DIR}/examples/three-voice-arrangement.v4.json")
    endif()
  endif()
  # Keep this list explicit. The repository also contains Objective-C++ tests
  # and POSIX/Metal generation tests that must not leak into a Windows target.
  set(SOUNDNET_PORTABLE_TEST_SOURCES
    tests/AbcScoreTests.cpp
    tests/ArrangerTests.cpp
    tests/AudioFileTests.cpp
    tests/AudioNodesTests.cpp
    tests/ConcurrencyTests.cpp
    tests/EngineTests.cpp
    tests/InstanceGraphTests.cpp
    tests/KernelIntegrationTests.cpp
    tests/MusicNodesTests.cpp
    tests/NodeCompilerContractTests.cpp
    tests/NodeModuleTests.cpp
    tests/NodePackageContractTests.cpp
    tests/NodeSpecTests.cpp
    tests/OfflineRenderTests.cpp
    tests/ParserFuzzTests.cpp
    tests/PerformanceBudgetTests.cpp
    tests/PluginHostContractTests.cpp
    tests/ProjectEnvironmentTests.cpp
    tests/ProjectPathTests.cpp
    tests/RecorderTests.cpp
    tests/RegistryTests.cpp
    tests/SoakTests.cpp
    tests/TaskServiceTests.cpp
    tests/WorkflowSourcesTests.cpp)
  if(WIN32)
    list(APPEND SOUNDNET_PORTABLE_TEST_SOURCES
      tests/WindowsProjectStoreTests.cpp
      tests/WindowsStudioTests.cpp)
    if(TARGET soundnet-wasapi)
      list(APPEND SOUNDNET_PORTABLE_TEST_SOURCES tests/WasapiOutputTests.cpp)
    endif()
  endif()
  foreach(source IN LISTS SOUNDNET_PORTABLE_TEST_SOURCES)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/${source}")
      message(FATAL_ERROR "Portable test source is missing: ${source}")
    endif()
    get_filename_component(test_name "${source}" NAME_WE)
    add_executable("soundnet-${test_name}" "${source}")
    soundnet_configure_target("soundnet-${test_name}")
    soundnet_enable_test_assertions("soundnet-${test_name}")
    if(WIN32 AND test_name STREQUAL "WindowsStudioTests")
      target_link_libraries("soundnet-${test_name}" PRIVATE soundnet-studio-core)
    elseif(test_name STREQUAL "WasapiOutputTests")
      target_link_libraries("soundnet-${test_name}" PRIVATE soundnet-wasapi)
    endif()
    add_test(NAME "${test_name}" COMMAND "soundnet-${test_name}")
    set_tests_properties("${test_name}" PROPERTIES
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  endforeach()

  if(WIN32 AND TARGET soundnet-studio)
    add_test(NAME WindowsStudioSmoke COMMAND soundnet-studio --self-test)
    add_test(NAME WindowsStudioProject COMMAND soundnet-studio --self-test
      "${PROJECT_SOURCE_DIR}/examples/three-voice-arrangement.v4.json")
    set_tests_properties(WindowsStudioSmoke WindowsStudioProject PROPERTIES
      TIMEOUT 30 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  endif()

  if(SOUNDNET_BUILD_PORTABLE_NODE_TESTS)
    file(GLOB SOUNDNET_NODE_TEST_SOURCES CONFIGURE_DEPENDS
      "${PROJECT_SOURCE_DIR}/nodes/*/Tests.cpp")
    foreach(source IN LISTS SOUNDNET_NODE_TEST_SOURCES)
      get_filename_component(node_directory "${source}" DIRECTORY)
      get_filename_component(node_slug "${node_directory}" NAME)
      if(node_slug MATCHES "^_")
        continue()
      endif()
      set(descriptor "${node_directory}/Node.hpp")
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${descriptor}" "${source}")
      file(STRINGS "${descriptor}" apple_node REGEX "^// soundnet-platform: macos$")
      file(STRINGS "${source}" apple_test REGEX "^// soundnet-platform: macos$")
      if(NOT APPLE AND (apple_node OR apple_test))
        continue()
      endif()
      set(test_name "node-${node_slug}")
      add_executable("${test_name}" "${source}")
      soundnet_configure_target("${test_name}")
      soundnet_enable_test_assertions("${test_name}")
      add_test(NAME "${test_name}" COMMAND "${test_name}")
      set_tests_properties("${test_name}" PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    endforeach()
  endif()
endif()

# This target is deliberately small and deterministic: it is the first health
# check for a new Windows checkout before any device or plugin SDK is installed.
if(SOUNDNET_BUILD_PORTABLE_CLI)
  add_custom_target(soundnet-portable-check
    COMMAND "$<TARGET_FILE:soundnet-portable>" --self-test
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    DEPENDS soundnet-portable
    COMMENT "Checking node registration and offline rendering")
endif()

message(STATUS "Soundnet portable targets enabled")
message(STATUS "  CLI:   ${SOUNDNET_BUILD_PORTABLE_CLI}")
message(STATUS "  tests: ${SOUNDNET_BUILD_PORTABLE_TESTS}")
message(STATUS "  WASAPI: ${SOUNDNET_BUILD_WASAPI}")
message(STATUS "  GUI:   ${SOUNDNET_BUILD_WINDOWS_GUI} (Windows only)")
