juce_add_console_app(PlethoraSelfTest PRODUCT_NAME "plethora-selftest")

target_sources(PlethoraSelfTest PRIVATE
    selftest/SelfTest.cpp
    ../plugin/src/RenderManager.cpp)

target_compile_definitions(PlethoraSelfTest PRIVATE
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0)

target_link_libraries(PlethoraSelfTest
    PRIVATE
        plethora::engine
        juce::juce_audio_formats
        juce::juce_cryptography
        juce::juce_events
        juce::juce_data_structures
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
