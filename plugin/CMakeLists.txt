cmake_minimum_required(VERSION 3.22)
project(Moonlick VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Everything the build needs lives inside the project folder (see ../toolchain and ../vendor).
# On Windows the UI runs in WebView2; on macOS it runs in the system WKWebView.
if(WIN32)
    set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_CURRENT_LIST_DIR}/../toolchain/webview2" CACHE PATH "" FORCE)
    set(MOONLICK_FORMATS VST3 Standalone)
    set(MOONLICK_WEBVIEW2 TRUE)
else()
    set(MOONLICK_FORMATS VST3 AU Standalone)   # AU for Logic and GarageBand
    set(MOONLICK_WEBVIEW2 FALSE)
endif()
add_subdirectory(../vendor/JUCE JUCE)

juce_add_plugin(Moonlick
    COMPANY_NAME "Moonlick"
    PLUGIN_MANUFACTURER_CODE Mnlk
    PLUGIN_CODE Mlk1
    PRODUCT_NAME "Moonlick"
    FORMATS ${MOONLICK_FORMATS}
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    NEEDS_WEBVIEW2 ${MOONLICK_WEBVIEW2}
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Generator)

# The UI is the same HTML page as the design mockup.
juce_add_binary_data(MoonlickUI SOURCES
    ../design/mockup.html
    ../design/data/phrasing.json
    ../design/data/default-riff.json)

target_sources(Moonlick PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/RiffEngine.cpp)

target_compile_definitions(Moonlick PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
if(WIN32)
    target_compile_definitions(Moonlick PUBLIC JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)
endif()

target_link_libraries(Moonlick
    PRIVATE MoonlickUI juce::juce_audio_utils juce::juce_gui_extra
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# A tiny host that loads the built VST3 and checks its MIDI behaviour.
juce_add_console_app(MoonlickHostTest PRODUCT_NAME "MoonlickHostTest")
target_sources(MoonlickHostTest PRIVATE Tests/HostTest.cpp)
target_compile_definitions(MoonlickHostTest PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(MoonlickHostTest PRIVATE juce::juce_audio_processors juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
