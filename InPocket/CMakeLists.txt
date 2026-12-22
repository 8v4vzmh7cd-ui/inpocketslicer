cmake_minimum_required(VERSION 3.22)
project(InPocket VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()
if(NOT JUCE_DIR_LOCAL)
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE GIT_TAG 7.0.12 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(juce)
else()
  add_subdirectory(${JUCE_DIR_LOCAL} juce EXCLUDE_FROM_ALL)
endif()
set(IP_FORMATS VST3)
if(APPLE)
  list(APPEND IP_FORMATS AU)
endif()
juce_add_plugin(InPocket
  COMPANY_NAME "InPocket" BUNDLE_ID com.inpocket.sampler
  PLUGIN_MANUFACTURER_CODE Inpk PLUGIN_CODE Ipk1
  FORMATS ${IP_FORMATS} PRODUCT_NAME "InPocket"
  IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE COPY_PLUGIN_AFTER_BUILD FALSE
  VST3_CATEGORIES Instrument Sampler AU_MAIN_TYPE kAudioUnitType_MusicDevice
  VST3_AUTO_MANIFEST FALSE)
target_sources(InPocket PRIVATE Source/Processor.cpp Source/Editor.cpp)
target_include_directories(InPocket PRIVATE libs/inc libs/signalsmith-stretch)
target_compile_definitions(InPocket PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_USE_MP3AUDIOFORMAT=1 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_REPORT_APP_USAGE=0)
target_link_libraries(InPocket PRIVATE juce::juce_audio_utils juce::juce_audio_formats
  PUBLIC juce::juce_recommended_config_flags)
if(MINGW)
  target_link_options(InPocket_VST3 PRIVATE -static -s)
endif()
if(IP_TESTS)
  juce_add_console_app(HostTest PRODUCT_NAME "HostTest")
  target_sources(HostTest PRIVATE Tests/host_test.cpp)
  target_compile_definitions(HostTest PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
  target_link_libraries(HostTest PRIVATE juce::juce_audio_utils)
  if(MINGW)
    target_link_options(HostTest PRIVATE -static -s)
  endif()
endif()
