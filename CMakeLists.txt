# Music Toolbox Arpeggiator: a VST3 plugin for Linux, macOS and Windows. See README.md.
cmake_minimum_required(VERSION 3.16)

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
endif()

project(MusicToolboxArpeggiator VERSION 1.0.0 LANGUAGES C CXX)
include(cmake/Plugin.cmake)

set(ENGINE src/Engine.cpp src/Patterns.cpp src/Rhythms.cpp)

music_toolbox_plugin(
    TITLE "Music Toolbox Arpeggiator"
    COMMON ${ENGINE} src/ChordNames.cpp
    DSP src/ArpPlugin.cpp
    UI src/ArpUI.cpp)

music_toolbox_tests(
    ENGINE_TEST test/engine_test.cpp ${ENGINE} src/ChordNames.cpp
    PLUGIN_TEST test/plugin_test.cpp ${ENGINE})
