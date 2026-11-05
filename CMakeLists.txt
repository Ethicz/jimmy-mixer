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

# ---- RNNoise (Xiph, BSD) for the built-in Noise removal effect --------------------------------
# Source pinned to the v0.2 commit; the model (generated weights) pinned by SHA-256. The model hash
# matches the one nixpkgs pins independently. A changed download fails the build.
option(JM_WITH_RNNOISE "Build the Noise removal effect (fetches xiph/rnnoise v0.2 and its model)" ON)
if(JM_WITH_RNNOISE)
  include(FetchContent)
  FetchContent_Declare(rnnoise
    GIT_REPOSITORY https://github.com/xiph/rnnoise.git
    GIT_TAG 904a876dce1f9ab8860c0a5000ed151f9f6eef58 # v0.2
    GIT_SHALLOW FALSE
    SOURCE_SUBDIR no-cmake)
  FetchContent_Declare(rnnoise_model
    URL https://media.xiph.org/rnnoise/models/rnnoise_data-0b50c45.tar.gz
    URL_HASH SHA256=4ac81c5c0884ec4bd5907026aaae16209b7b76cd9d7f71af582094a2f98f4b43
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR no-cmake)
  FetchContent_MakeAvailable(rnnoise rnnoise_model)
  add_library(jm_rnnoise STATIC
    ${rnnoise_SOURCE_DIR}/src/denoise.c ${rnnoise_SOURCE_DIR}/src/rnn.c ${rnnoise_SOURCE_DIR}/src/pitch.c
    ${rnnoise_SOURCE_DIR}/src/kiss_fft.c ${rnnoise_SOURCE_DIR}/src/celt_lpc.c ${rnnoise_SOURCE_DIR}/src/nnet.c
    ${rnnoise_SOURCE_DIR}/src/nnet_default.c ${rnnoise_SOURCE_DIR}/src/parse_lpcnet_weights.c
    ${rnnoise_SOURCE_DIR}/src/rnnoise_tables.c ${rnnoise_model_SOURCE_DIR}/src/rnnoise_data.c)
  target_include_directories(jm_rnnoise PUBLIC ${rnnoise_SOURCE_DIR}/include PRIVATE ${rnnoise_SOURCE_DIR}/src ${rnnoise_model_SOURCE_DIR}/src)
  target_compile_definitions(jm_rnnoise PRIVATE RNNOISE_BUILD _USE_MATH_DEFINES)
  set_target_properties(jm_rnnoise PROPERTIES POSITION_INDEPENDENT_CODE ON)
  if(MSVC)
    # x64 always has SSE2; MSVC doesn't define __SSE2__, so tell RNNoise so it uses its SSE code path.
    target_compile_definitions(jm_rnnoise PRIVATE OPUS_X86_MAY_HAVE_SSE OPUS_X86_MAY_HAVE_SSE2)
    target_compile_options(jm_rnnoise PRIVATE /W0)
  else()
    target_compile_options(jm_rnnoise PRIVATE -O2 -w)
  endif()
endif()

# Game controllers, joysticks and button boxes: SDL3 (zlib license), joystick part only, built from the
# pinned 3.4.18 release (checked against the git tag). Windows builds only; tests use fake input.
if(WIN32)
  option(JM_WITH_SDL "Game controllers and joysticks as controls (fetches SDL 3.4.18)" ON)
else()
  option(JM_WITH_SDL "Game controllers and joysticks as controls (fetches SDL 3.4.18)" OFF)
endif()
if(JM_WITH_SDL)
  include(FetchContent)
  FetchContent_Declare(sdl3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz
    URL_HASH SHA256=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  foreach(opt SDL_SHARED SDL_TEST_LIBRARY SDL_TESTS SDL_EXAMPLES SDL_INSTALL SDL_AUDIO SDL_VIDEO SDL_GPU SDL_RENDER SDL_CAMERA
              SDL_HAPTIC SDL_POWER SDL_SENSOR SDL_DIALOG SDL_TRAY SDL_PROCESS)
    set(${opt} OFF CACHE BOOL "" FORCE)
  endforeach()
  foreach(opt SDL_STATIC SDL_JOYSTICK SDL_HIDAPI)
    set(${opt} ON CACHE BOOL "" FORCE)
  endforeach()
  FetchContent_MakeAvailable(sdl3)
endif()

# ---- UI files compiled into the .exe -------------------------------------------------------
juce_add_binary_data(JimmyMixerUi
  HEADER_NAME BinaryData.h
  NAMESPACE BinaryData
  SOURCES engine/ui/index.html engine/ui/app.js engine/ui/app.css engine/ui/fluent.js engine/ui/icons.js engine/ui/dsp.js engine/ui/fxui.js engine/ui/controls.js engine/ui/voice.js engine/ui/deck.js engine/ui/iconpack.js engine/ui/studio.js
    engine/ui/fonts/barlow400.woff2 engine/ui/fonts/barlow500.woff2 engine/ui/fonts/barlow600.woff2 engine/ui/fonts/barlow700.woff2 engine/ui/fonts/barlowsc500.woff2 engine/ui/fonts/barlowsc600.woff2 engine/ui/fonts/barlowsc700.woff2)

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

# Stream controllers (Stream Deck, Ulanzi, Ajazz/Mirabox): own protocol code, used by the app and the tests.
set(JM_DECK_SOURCES engine/src/deck/DeckProtocol.cpp engine/src/deck/DeckRender.cpp engine/src/deck/Deck.cpp engine/src/deck/DeckMacro.cpp engine/src/deck/DeckImport.cpp
  engine/src/win/Hid.cpp engine/src/win/SysInput.cpp engine/src/lights/Lights.cpp engine/src/obs/Obs.cpp engine/src/obs/MixShare.cpp engine/src/cams/Cams.cpp engine/src/cams/Obsbot.cpp)

target_sources(JimmyMixer PRIVATE
  engine/src/Main.cpp
  engine/src/Model.cpp
  engine/src/AudioCore.cpp
  engine/src/PluginHost.cpp
  engine/src/Sandbox.cpp
  engine/src/fx/Builtins.cpp
  engine/src/fx/Voice.cpp
  engine/src/fx/Vocal.cpp
  engine/src/ipc/Shm.cpp
  engine/src/Engine.cpp
  engine/src/MainWindow.cpp
  engine/src/win/Cable.cpp
  engine/src/win/DuoHid.cpp
  engine/src/ControlInputs.cpp
  engine/src/win/Serial.cpp
  engine/src/win/PipeServer.cpp
  ${JM_DECK_SOURCES})
if(WIN32)
  target_sources(JimmyMixer PRIVATE engine/src/win/WinAudio.cpp)
else()
  target_sources(JimmyMixer PRIVATE engine/src/win/WinAudioStub.cpp)
endif()
target_include_directories(JimmyMixer PRIVATE engine/src)
if(JM_WITH_RNNOISE)
  target_link_libraries(JimmyMixer PRIVATE jm_rnnoise)
  target_compile_definitions(JimmyMixer PRIVATE JM_HAVE_RNNOISE=1)
endif()
if(JM_WITH_SDL)
  target_link_libraries(JimmyMixer PRIVATE SDL3::SDL3-static)
  target_compile_definitions(JimmyMixer PRIVATE JM_HAVE_SDL=1)
endif()

set(JM_BUILD_LABEL "dev build" CACHE STRING "Build name shown in the title bar, Settings and the installer")
string(REGEX REPLACE "[^A-Za-z0-9 .-]" "" JM_BUILD_LABEL_SAFE "${JM_BUILD_LABEL}")
target_compile_definitions(JimmyMixer PRIVATE "JM_BUILD_LABEL=\"${JM_BUILD_LABEL_SAFE}\"")
target_compile_definitions(JimmyMixer PRIVATE
  JUCE_WEB_BROWSER=1
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
  JUCE_USE_CURL=0
  JUCE_USE_MP3AUDIOFORMAT=1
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
    juce::juce_cryptography
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if(WIN32)
  target_link_libraries(JimmyMixer PRIVATE ole32 oleaut32 strmiids avrt uuid advapi32 wintrust crypt32 shell32 setupapi hid winmm)
  # Read-only recorder of what a RODECaster sends over USB/MIDI (for following its faders)
  add_executable(DuoProbe tools/duoprobe.cpp)
  target_compile_definitions(DuoProbe PRIVATE UNICODE _UNICODE)
  target_link_libraries(DuoProbe PRIVATE setupapi hid winmm)
endif()

# ---- headless engine test (Linux only, fake devices) ---------------------------------------
if(NOT WIN32 AND JM_TESTS)
  juce_add_console_app(EngineTest PRODUCT_NAME "EngineTest" VERSION ${PROJECT_VERSION})
  juce_generate_juce_header(EngineTest)
  target_sources(EngineTest PRIVATE tests/engine_test.cpp engine/src/Model.cpp engine/src/AudioCore.cpp
    engine/src/PluginHost.cpp engine/src/Sandbox.cpp engine/src/fx/Builtins.cpp engine/src/fx/Voice.cpp engine/src/fx/Vocal.cpp engine/src/ipc/Shm.cpp engine/src/Engine.cpp
    engine/src/win/WinAudioStub.cpp engine/src/win/PipeServer.cpp engine/src/win/Cable.cpp engine/src/win/DuoHid.cpp engine/src/ControlInputs.cpp ${JM_DECK_SOURCES})
  target_include_directories(EngineTest PRIVATE engine/src)
  target_compile_definitions(EngineTest PRIVATE "JM_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
  if(JM_WITH_RNNOISE)
    target_link_libraries(EngineTest PRIVATE jm_rnnoise)
    target_compile_definitions(EngineTest PRIVATE JM_HAVE_RNNOISE=1)
  endif()
  target_compile_definitions(EngineTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=0 JUCE_PLUGINHOST_LADSPA=0)
  target_link_libraries(EngineTest PRIVATE juce::juce_gui_extra juce::juce_audio_processors juce::juce_audio_utils juce::juce_cryptography PUBLIC juce::juce_recommended_config_flags)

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

# ---- Jimmy Mixer's OBS source (obs-plugin/): plays a mix in OBS straight from shared memory, no virtual cable.
# Windows only, and only when OBS's libobs headers are given (CI fetches OBS 30.0.0 pinned by commit):
#   -DJM_OBS_HEADERS=<obs-studio>/libobs
# The import library is made from obs-plugin/obs.def (the nine libobs functions it calls), so OBS itself isn't needed.
if(WIN32 AND JM_OBS_HEADERS)
  get_filename_component(JM_MSVC_BIN "${CMAKE_LINKER}" DIRECTORY)
  set(JM_OBS_IMPLIB "${CMAKE_BINARY_DIR}/obs-import/obs.lib")
  add_custom_command(OUTPUT "${JM_OBS_IMPLIB}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/obs-import"
    COMMAND "${JM_MSVC_BIN}/lib.exe" /nologo "/def:${CMAKE_SOURCE_DIR}/obs-plugin/obs.def" /machine:x64 "/out:${JM_OBS_IMPLIB}"
    DEPENDS "${CMAKE_SOURCE_DIR}/obs-plugin/obs.def")
  add_custom_target(jm_obs_implib DEPENDS "${JM_OBS_IMPLIB}")
  add_library(jimmy-mixer-obs MODULE obs-plugin/jimmy-mixer.c)
  set_target_properties(jimmy-mixer-obs PROPERTIES OUTPUT_NAME jimmy-mixer PREFIX "" C_STANDARD 11)
  target_include_directories(jimmy-mixer-obs PRIVATE "${JM_OBS_HEADERS}")
  target_link_libraries(jimmy-mixer-obs PRIVATE "${JM_OBS_IMPLIB}")
  add_dependencies(jimmy-mixer-obs jm_obs_implib)
endif()
