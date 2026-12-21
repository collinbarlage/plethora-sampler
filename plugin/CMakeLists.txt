juce_add_plugin(PlethoraSampler
    COMPANY_NAME "Plethora"
    PRODUCT_NAME "Plethora Sampler"
    PLUGIN_MANUFACTURER_CODE Plth
    PLUGIN_CODE Plsm
    FORMATS VST3 Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    NEEDS_WEBVIEW2 TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(PlethoraSampler PRIVATE
    src/PluginProcessor.cpp
    src/PluginEditor.cpp
    src/RenderManager.cpp)

target_compile_definitions(PlethoraSampler PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    PLETHORA_UI_DEV_SERVER=$<BOOL:${PLETHORA_UI_DEV_SERVER}>)

# --- Embedded UI -----------------------------------------------------------
# The React app in ui/ is built with Vite into ui/dist, then compiled into the
# plugin binary so the plugin is a single self-contained .vst3.
set(ui_dist "${PROJECT_SOURCE_DIR}/ui/dist")

if(NOT EXISTS "${ui_dist}/index.html")
    message(FATAL_ERROR
        "ui/dist is missing. Build the UI first:\n"
        "    cd ui; npm install; npm run build\n"
        "or use build.cmd, which does it for you.")
endif()

file(GLOB_RECURSE ui_files CONFIGURE_DEPENDS "${ui_dist}/*")

juce_add_binary_data(PlethoraUI
    HEADER_NAME PlethoraUIData.h
    NAMESPACE PlethoraUIData
    SOURCES ${ui_files})

target_link_libraries(PlethoraSampler
    PRIVATE
        PlethoraUI
        plethora::engine
        juce::juce_audio_utils
        juce::juce_cryptography
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
