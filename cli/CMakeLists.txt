cmake_minimum_required(VERSION 3.24)

project(reazonspeech-cli VERSION 21.0.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  # Static CRT (/MT): the CLI must not require the VC++ redistributable.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(APPLE)
  # macOS microphone permission probing uses AVCaptureDevice.
  enable_language(OBJCXX)
endif()

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum supported macOS")
endif()

option(REAZONSPEECH_BUILD_TESTS "Build the CLI unit tests" ON)
set(REAZONSPEECH_SHERPA_ONNX_DIR "" CACHE PATH
    "Use an existing sherpa-onnx checkout instead of fetching the pinned commit")

# ---------------------------------------------------------------------------
# sherpa-onnx: pinned, static, CPU only (DESIGN.md 27).
# The C API target also builds the C++ wrapper library (cxx-api.h) this CLI
# uses; BUILD_SHARED_LIBS=OFF keeps every symbol statically linked.
# ---------------------------------------------------------------------------
set(SHERPA_ONNX_PINNED_TAG "v2.0.4")
set(SHERPA_ONNX_PINNED_COMMIT "4d40f91e0ddedf4bc7937aee5a2ca5862785a745")

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_PYTHON OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_CHECK OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_GPU OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_DIRECTML OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_JNI OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_WEBSOCKET OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_WASM OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_TTS OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_SPEAKER_DIARIZATION OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_BINARY OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_PORTAUDIO OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_USE_PRE_INSTALLED_ONNXRUNTIME_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_USE_STATIC_CRT ON CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_C_API ON CACHE BOOL "" FORCE)

find_package(Threads REQUIRED)
include(FetchContent)
if(REAZONSPEECH_SHERPA_ONNX_DIR)
  message(STATUS "Using local sherpa-onnx checkout: ${REAZONSPEECH_SHERPA_ONNX_DIR}")
  add_subdirectory("${REAZONSPEECH_SHERPA_ONNX_DIR}" sherpa-onnx EXCLUDE_FROM_ALL)
else()
  FetchContent_Declare(
    sherpa_onnx
    GIT_REPOSITORY https://github.com/k2-fsa/sherpa-onnx.git
    GIT_TAG ${SHERPA_ONNX_PINNED_COMMIT}
    GIT_SHALLOW FALSE)
  FetchContent_MakeAvailable(sherpa_onnx)
endif()

if(NOT TARGET sherpa-onnx-cxx-api)
  message(FATAL_ERROR "sherpa-onnx C++ API target is missing from the pinned checkout")
endif()
if(BUILD_SHARED_LIBS)
  message(FATAL_ERROR "BUILD_SHARED_LIBS must stay OFF: the CLI is statically linked")
endif()

# ---------------------------------------------------------------------------
# Generated inputs
# ---------------------------------------------------------------------------
set(REAZONSPEECH_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../resources")
file(READ "${REAZONSPEECH_RESOURCES}/models/registry.json" REAZONSPEECH_REGISTRY_JSON)
set(REAZONSPEECH_VERSION "${PROJECT_VERSION}")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/generated.hpp.in"
               "${CMAKE_CURRENT_BINARY_DIR}/generated/generated.hpp" @ONLY)

set(REAZONSPEECH_SOURCES
    main.cpp
    src/common/errors.cpp
    src/common/logger.cpp
    src/common/utils.cpp
    src/common/sha256.cpp
    src/common/http.cpp
    src/audio/wav.cpp
    src/audio/decode.cpp
    src/audio/miniaudio.cpp
    src/audio/resampler.cpp
    src/audio/capture.cpp
    src/audio/permission.cpp
    src/model/manifest.cpp
    src/model/registry.cpp
    src/model/installer.cpp
    src/model/paths.cpp
    src/engine/sherpa_engine.cpp
    src/vad/segmenter.cpp
    src/protocol/events.cpp
    src/protocol/writer.cpp
    src/protocol/control.cpp
    src/session/session.cpp
    src/app/output.cpp
    src/commands/models.cpp
    src/commands/transcribe.cpp
    src/commands/serve.cpp
    src/commands/diagnostics.cpp
    src/commands/commands.hpp)

if(APPLE)
  list(APPEND REAZONSPEECH_SOURCES src/audio/permission_mac.mm)
endif()

if(MSVC)
  # Every path in the CLI is UTF-8 text. The manifest makes that the process code
  # page, so std::filesystem, streams and getenv accept Japanese paths whatever
  # the system locale is (Windows 10 version 1903 or later).
  list(APPEND REAZONSPEECH_SOURCES src/utf8.manifest)
endif()

add_executable(reazonspeech-cli ${REAZONSPEECH_SOURCES})

target_include_directories(reazonspeech-cli PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${CMAKE_CURRENT_SOURCE_DIR}/vendor"
  "${CMAKE_CURRENT_BINARY_DIR}/generated")

target_link_libraries(reazonspeech-cli PRIVATE sherpa-onnx-cxx-api Threads::Threads)
target_compile_features(reazonspeech-cli PRIVATE cxx_std_17)
set_target_properties(reazonspeech-cli PROPERTIES
  CXX_EXTENSIONS OFF
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(MSVC)
  target_compile_options(reazonspeech-cli PRIVATE /utf-8 /W4)
  target_link_libraries(reazonspeech-cli PRIVATE winhttp ole32 winmm uuid)
else()
  target_compile_options(reazonspeech-cli PRIVATE -Wall -Wextra -Wno-unused-parameter)
  if(APPLE)
    find_library(CURL_LIBRARY curl REQUIRED)
    target_link_libraries(reazonspeech-cli PRIVATE
      ${CURL_LIBRARY}
      "-framework CoreFoundation"
      "-framework CoreAudio"
      "-framework AudioToolbox"
      "-framework AudioUnit"
      "-framework AVFoundation"
      "-framework Foundation")
  endif()
endif()

# ---------------------------------------------------------------------------
# Unit tests (CTest)
# ---------------------------------------------------------------------------
if(REAZONSPEECH_BUILD_TESTS)
  enable_testing()
  add_executable(reazonspeech-cli-tests
      tests/test_main.cpp
      src/common/errors.cpp
      src/common/logger.cpp
      src/common/utils.cpp
      src/common/sha256.cpp
      src/audio/wav.cpp
      src/audio/decode.cpp
      src/audio/miniaudio.cpp
      src/audio/resampler.cpp
      src/model/manifest.cpp
      src/model/paths.cpp
      src/model/registry.cpp
      src/protocol/events.cpp
      src/protocol/writer.cpp
      src/app/output.cpp)
  target_include_directories(reazonspeech-cli-tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor"
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
  target_link_libraries(reazonspeech-cli-tests PRIVATE Threads::Threads)
  target_compile_features(reazonspeech-cli-tests PRIVATE cxx_std_17)
  target_compile_definitions(reazonspeech-cli-tests PRIVATE
    REAZONSPEECH_TEST_RESOURCES="${CMAKE_CURRENT_SOURCE_DIR}/../resources"
    REAZONSPEECH_TEST_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/tests/assets"
    REAZONSPEECH_TEST_TMP="${CMAKE_CURRENT_BINARY_DIR}")
  set_target_properties(reazonspeech-cli-tests PROPERTIES CXX_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(reazonspeech-cli-tests PRIVATE /utf-8)
    target_link_libraries(reazonspeech-cli-tests PRIVATE ole32 winmm uuid)
  elseif(APPLE)
    target_link_libraries(reazonspeech-cli-tests PRIVATE
      "-framework CoreFoundation"
      "-framework CoreAudio"
      "-framework AudioToolbox"
      "-framework AudioUnit")
  endif()
  add_test(NAME unit COMMAND reazonspeech-cli-tests)
endif()
