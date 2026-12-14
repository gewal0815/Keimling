cmake_minimum_required(VERSION 3.22)
project(keimling VERSION 0.1.0 LANGUAGES C CXX)

# Header-only chord engine. Link `keimling::chords` from the plugin target.
add_library(keimling_chords INTERFACE)
add_library(keimling::chords ALIAS keimling_chords)
target_include_directories(keimling_chords INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(keimling_chords INTERFACE cxx_std_17)

# Header-only seeds: 3 stages, base values, UUID save/load. Link `keimling::seed`.
add_library(keimling_seed INTERFACE)
add_library(keimling::seed ALIAS keimling_seed)
target_link_libraries(keimling_seed INTERFACE keimling::chords)

option(KEIMLING_BUILD_TESTS "Build tests" ON)
if(KEIMLING_BUILD_TESTS)
  enable_testing()
  add_executable(test_chords tests/test_chords.cpp)
  target_link_libraries(test_chords PRIVATE keimling::chords)
  if(MSVC)
    target_compile_options(test_chords PRIVATE /W4 /WX /permissive-)
  else()
    target_compile_options(test_chords PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)
  endif()
  add_test(NAME test_chords COMMAND test_chords)

  add_executable(test_seed tests/test_seed.cpp)
  target_link_libraries(test_seed PRIVATE keimling::seed)
  if(MSVC)
    target_compile_options(test_seed PRIVATE /W4 /WX /permissive- /utf-8)
  else()
    target_compile_options(test_seed PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)
  endif()
  add_test(NAME test_seed COMMAND test_seed)

  add_executable(test_sequencer tests/test_sequencer.cpp)
  target_link_libraries(test_sequencer PRIVATE keimling::seed)
  if(MSVC)
    target_compile_options(test_sequencer PRIVATE /W4 /WX /permissive- /utf-8)
  else()
    target_compile_options(test_sequencer PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)
  endif()
  add_test(NAME test_sequencer COMMAND test_sequencer)
endif()

# VST3 / AU / Standalone plugin (JUCE). Off by default so the engine and tests
# build without downloading JUCE. Turn on with -DKEIMLING_BUILD_PLUGIN=ON.
option(KEIMLING_BUILD_PLUGIN "Build the JUCE plugin" OFF)
if(KEIMLING_BUILD_PLUGIN)
  add_subdirectory(plugin)
endif()
