cmake_minimum_required(VERSION 3.22)
project(FiveLoop VERSION 0.3.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Link the Visual C++ runtime statically, so users don't have to install it
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(EngineTests tests/EngineTests.cpp)
if(MSVC)
    target_compile_options(EngineTests PRIVATE /W4 /EHsc)
endif()

add_subdirectory(third_party/juce/JUCE JUCE EXCLUDE_FROM_ALL)

juce_add_plugin(FiveLoop
    FORMATS VST3
    PRODUCT_NAME "FiveLoop"
    COMPANY_NAME "FiveLoop"
    BUNDLE_ID com.fiveloop.plugin
    PLUGIN_MANUFACTURER_CODE Bslp
    PLUGIN_CODE Blp5
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES Fx Delay
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(FiveLoop PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp)
target_compile_definitions(FiveLoop PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(FiveLoop
    PRIVATE juce::juce_audio_utils juce::juce_audio_formats
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

# Developer checks (not built by default): cmake --build build --target HostCheck UiCheck
juce_add_console_app(HostCheck PRODUCT_NAME "HostCheck")
target_sources(HostCheck PRIVATE tests/HostCheck.cpp)
target_compile_definitions(HostCheck PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(HostCheck PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)

juce_add_console_app(UiCheck PRODUCT_NAME "UiCheck")
target_sources(UiCheck PRIVATE tests/UiCheck.cpp)
target_link_libraries(UiCheck PRIVATE FiveLoop)
target_include_directories(UiCheck PRIVATE $<TARGET_PROPERTY:FiveLoop,INCLUDE_DIRECTORIES>)
target_compile_definitions(UiCheck PRIVATE $<TARGET_PROPERTY:FiveLoop,COMPILE_DEFINITIONS>)
set_target_properties(HostCheck UiCheck PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Run with: ctest --test-dir build -C Release (build EngineTests, HostCheck and FiveLoop_VST3 first)
enable_testing()
add_test(NAME EngineTests COMMAND EngineTests)
add_test(NAME HostCheck COMMAND HostCheck "${CMAKE_BINARY_DIR}/FiveLoop_artefacts/$<CONFIG>/VST3/FiveLoop.vst3")
