cmake_minimum_required(VERSION 3.22)
project(Moonlick VERSION 0.2.1 LANGUAGES C CXX)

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
    ICON_BIG Resources/icon.png   # app/taskbar icon (Windows .ico and Mac .icns are made from it)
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
    Source/RiffEngine.cpp
    Source/Sounds.cpp
    Source/PluginCatalog.cpp)

target_compile_definitions(Moonlick PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_PLUGINHOST_VST3=1)     # to play the riff with one of your own VST3 instruments
if(WIN32)
    target_compile_definitions(Moonlick PUBLIC JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)
endif()

target_link_libraries(Moonlick
    PRIVATE MoonlickUI juce::juce_audio_utils juce::juce_gui_extra
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# MoonlickScanner looks inside each of your plugins in its own process while Moonlick builds its list, so a
# plugin that crashes can't take the DAW down. It ships inside each Moonlick bundle (next to the standalone app).
juce_add_console_app(MoonlickScanner PRODUCT_NAME "MoonlickScanner")
target_sources(MoonlickScanner PRIVATE Source/ScannerMain.cpp)
target_compile_definitions(MoonlickScanner PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(MoonlickScanner PRIVATE juce::juce_audio_processors
    PUBLIC juce::juce_recommended_config_flags)
foreach(fmt VST3 AU Standalone)
    if(TARGET Moonlick_${fmt})
        add_dependencies(Moonlick_${fmt} MoonlickScanner)
        if(fmt STREQUAL "Standalone" AND WIN32)
            set(dest "$<TARGET_FILE_DIR:Moonlick_${fmt}>")
        else()
            set(dest "$<TARGET_FILE_DIR:Moonlick_${fmt}>/../Resources")
        endif()
        add_custom_command(TARGET Moonlick_${fmt} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${dest}"
            COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:MoonlickScanner>" "${dest}/"
            VERBATIM)
    endif()
endforeach()

# A tiny host that loads the built VST3 and checks its MIDI behaviour.
juce_add_console_app(MoonlickHostTest PRODUCT_NAME "MoonlickHostTest")
target_sources(MoonlickHostTest PRIVATE Tests/HostTest.cpp)
target_compile_definitions(MoonlickHostTest PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)

# A tiny stand-in for "one of your own instruments", so the host test can check loading your own plugin.
juce_add_plugin(MoonlickTestSynth
    COMPANY_NAME "MLTest"
    PLUGIN_MANUFACTURER_CODE Mlts
    PLUGIN_CODE Mts1
    PRODUCT_NAME "ML Test Sine"
    FORMATS VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Synth)
target_sources(MoonlickTestSynth PRIVATE Tests/TestSynth.cpp)
target_compile_definitions(MoonlickTestSynth PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(MoonlickTestSynth PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
target_link_libraries(MoonlickHostTest PRIVATE juce::juce_audio_processors juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)

# Renders a phrase with every built-in instrument sound to WAV files, to listen to and level-check them.
juce_add_console_app(MoonlickSoundTest PRODUCT_NAME "MoonlickSoundTest")
target_sources(MoonlickSoundTest PRIVATE Tests/SoundTest.cpp Source/Sounds.cpp)
target_compile_definitions(MoonlickSoundTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(MoonlickSoundTest PRIVATE juce::juce_audio_formats
    PUBLIC juce::juce_recommended_config_flags)
