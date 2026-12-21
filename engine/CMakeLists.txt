# The render engine: stretch/pitch algorithms, resampling and the note map.
# Deliberately free of JUCE so the command-line tools and tests can use it too.

add_library(plethora_engine STATIC
    src/Common.cpp
    src/Registry.cpp
    src/Resampler.cpp
    src/dsp/Fft.cpp
    src/algorithms/phasevocoder/PhaseVocoder.cpp
    src/algorithms/wsola/Wsola.cpp)

add_library(plethora::engine ALIAS plethora_engine)

target_include_directories(plethora_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(plethora_engine PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(plethora_engine PRIVATE /W4 /fp:fast)
endif()
