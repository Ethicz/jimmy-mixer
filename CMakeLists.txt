cmake_minimum_required(VERSION 3.22)
project(JimmyMixer VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  # Static runtime: one self-contained .exe, no Visual C++ redistributable needed.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# JUCE 8.0.9, pinned to an exact commit so a moved tag can't change what we build.
set(JM_JUCE_DIR "" CACHE PATH "Use a local JUCE checkout instead of downloading")
if(JM_JUCE_DIR)
  add_subdirectory(${JM_JUCE_DIR} juce EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG f72bad64d29715216226685810c5196bd0d79d77 # 8.0.9
    GIT_SHALLOW FALSE)
  FetchContent_MakeAvailable(JUCE)
endif()

# ---- UI files compiled into the .exe -------------------------------------------------------
juce_add_binary_data(JimmyMixerUi
  HEADER_NAME BinaryData.h
  NAMESPACE BinaryData
  SOURCES engine/ui/index.html engine/ui/app.js engine/ui/app.css engine/ui/fluent.js engine/ui/icons.js engine/ui/dsp.js engine/ui/fxui.js engine/ui/controls.js)

# ---- the app --------------------------------------------------------------------------------
juce_add_gui_app(JimmyMixer
  PRODUCT_NAME "Jimmy Mixer"
  COMPANY_NAME "Pixel Slasher"
  BUNDLE_ID "com.pixelslasher.jimmymixer"
  VERSION ${PROJECT_VERSION}
  ICON_BIG engine/assets/icon.png
  NEEDS_WEBVIEW2 TRUE
  NEEDS_WEB_BROWSER TRUE)
juce_generate_juce_header(JimmyMixer)
set_target_properties(JimmyMixer PROPERTIES OUTPUT_NAME JimmyMixer)

target_sources(JimmyMixer PRIVATE
  engine/src/Main.cpp
  engine/src/Model.cpp
  engine/src/AudioCore.cpp
  engine/src/PluginHost.cpp
  engine/src/Sandbox.cpp
  engine/src/fx/Builtins.cpp
  engine/src/ipc/Shm.cpp
  engine/src/Engine.cpp
  engine/src/MainWindow.cpp
  engine/src/win/Cable.cpp
  engine/src/win/PipeServer.cpp)
if(WIN32)
  target_sources(JimmyMixer PRIVATE engine/src/win/WinAudio.cpp)
else()
  target_sources(JimmyMixer PRIVATE engine/src/win/WinAudioStub.cpp)
endif()
target_include_directories(JimmyMixer PRIVATE engine/src)

target_compile_definitions(JimmyMixer PRIVATE
  JUCE_WEB_BROWSER=1
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
  JUCE_USE_CURL=0
  JUCE_PLUGINHOST_VST3=1
  JUCE_PLUGINHOST_VST=0
  JUCE_PLUGINHOST_LADSPA=0
  JUCE_PLUGINHOST_LV2=0
  JUCE_USE_CAMERA=0
  JUCE_STRICT_REFCOUNTEDPOINTER=1
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:JimmyMixer,JUCE_PRODUCT_NAME>"
  JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:JimmyMixer,JUCE_VERSION>")

target_link_libraries(JimmyMixer
  PRIVATE
    JimmyMixerUi
    juce::juce_gui_extra
    juce::juce_audio_processors
    juce::juce_audio_utils
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if(WIN32)
  target_link_libraries(JimmyMixer PRIVATE ole32 avrt uuid advapi32 wintrust crypt32 shell32)
  # Stream Deck / Companion helper: tiny console program, no JUCE.
  add_executable(jmctl tools/jmctl.cpp)
  target_include_directories(jmctl PRIVATE engine/src)
  target_link_libraries(jmctl PRIVATE advapi32)
endif()

# ---- headless engine test (Linux only, fake devices) ---------------------------------------
if(NOT WIN32 AND JM_TESTS)
  juce_add_console_app(EngineTest PRODUCT_NAME "EngineTest" VERSION ${PROJECT_VERSION})
  juce_generate_juce_header(EngineTest)
  target_sources(EngineTest PRIVATE tests/engine_test.cpp engine/src/Model.cpp engine/src/AudioCore.cpp
    engine/src/PluginHost.cpp engine/src/Sandbox.cpp engine/src/fx/Builtins.cpp engine/src/ipc/Shm.cpp engine/src/Engine.cpp
    engine/src/win/WinAudioStub.cpp engine/src/win/PipeServer.cpp engine/src/win/Cable.cpp)
  target_include_directories(EngineTest PRIVATE engine/src)
  target_compile_definitions(EngineTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=0 JUCE_PLUGINHOST_LADSPA=0)
  target_link_libraries(EngineTest PRIVATE juce::juce_gui_extra juce::juce_audio_processors juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

  # A tiny VST3 effect so the test can exercise real plugin hosting.
  juce_add_plugin(TestGain FORMATS VST3 PRODUCT_NAME "Test Gain" COMPANY_NAME "JimmyMixerTests"
    PLUGIN_MANUFACTURER_CODE Jmtz PLUGIN_CODE Tgn1 IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE COPY_PLUGIN_AFTER_BUILD FALSE)
  target_sources(TestGain PRIVATE tests/TestGainPlugin.cpp)
  target_compile_definitions(TestGain PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
  target_link_libraries(TestGain PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
  add_dependencies(EngineTest TestGain_VST3)

  # Badly behaved plugins for the sandbox tests: one crashes, one hangs, after ~1 s of audio.
  foreach(fault Crash Hang)
    if(fault STREQUAL "Crash")
      set(code Tcr1)
      set(mode 1)
    else()
      set(code Thg1)
      set(mode 2)
    endif()
    juce_add_plugin(Test${fault} FORMATS VST3 PRODUCT_NAME "Test ${fault}" COMPANY_NAME "JimmyMixerTests"
      PLUGIN_MANUFACTURER_CODE Jmtz PLUGIN_CODE ${code} IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE COPY_PLUGIN_AFTER_BUILD FALSE)
    target_sources(Test${fault} PRIVATE tests/TestFaultPlugin.cpp)
    target_compile_definitions(Test${fault} PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JM_FAULT_MODE=${mode} JM_FAULT_NAME="Test ${fault}")
    target_link_libraries(Test${fault} PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
    add_dependencies(EngineTest Test${fault}_VST3)
  endforeach()
  target_compile_definitions(EngineTest PRIVATE
    JM_TEST_PLUGIN_DIR="${CMAKE_BINARY_DIR}/TestGain_artefacts/$<CONFIG>/VST3"
    JM_TEST_CRASH_DIR="${CMAKE_BINARY_DIR}/TestCrash_artefacts/$<CONFIG>/VST3"
    JM_TEST_HANG_DIR="${CMAKE_BINARY_DIR}/TestHang_artefacts/$<CONFIG>/VST3")
endif()
