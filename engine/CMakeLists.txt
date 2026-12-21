# The render engine: stretch/pitch algorithms, resampling and the note map.
# Deliberately free of JUCE so the command-line tools and tests can use it too.

add_library(plethora_engine STATIC
    src/Common.cpp
    src/Registry.cpp
    src/PitchByStretch.cpp
    src/Resampler.cpp
    src/dsp/Fft.cpp
    src/algorithms/cyclic/Cyclic.cpp
    src/algorithms/paulstretch/Paulstretch.cpp
    src/algorithms/phasevocoder/PhaseVocoder.cpp
    src/algorithms/pghi/Pghi.cpp
    src/algorithms/rubberband/RubberBandR3.cpp
    src/algorithms/sinusoidal/SinusoidalModel.cpp
    src/algorithms/soundtouch/SoundTouchAlgorithm.cpp
    src/algorithms/wsola/Wsola.cpp)

add_library(plethora::engine ALIAS plethora_engine)

# SoundTouch (LGPL-2.1), built from the submodule in external/soundtouch with our own
# small target: its CMake file also builds a command-line tool and install rules.
set(soundtouch_dir "${PROJECT_SOURCE_DIR}/external/soundtouch")

if(NOT EXISTS "${soundtouch_dir}/source/SoundTouch/SoundTouch.cpp")
    message(FATAL_ERROR "external/soundtouch is missing. Run: git submodule update --init")
endif()

add_library(plethora_soundtouch STATIC
    "${soundtouch_dir}/source/SoundTouch/AAFilter.cpp"
    "${soundtouch_dir}/source/SoundTouch/cpu_detect_x86.cpp"
    "${soundtouch_dir}/source/SoundTouch/FIFOSampleBuffer.cpp"
    "${soundtouch_dir}/source/SoundTouch/FIRFilter.cpp"
    "${soundtouch_dir}/source/SoundTouch/InterpolateCubic.cpp"
    "${soundtouch_dir}/source/SoundTouch/InterpolateLinear.cpp"
    "${soundtouch_dir}/source/SoundTouch/InterpolateShannon.cpp"
    "${soundtouch_dir}/source/SoundTouch/mmx_optimized.cpp"
    "${soundtouch_dir}/source/SoundTouch/RateTransposer.cpp"
    "${soundtouch_dir}/source/SoundTouch/SoundTouch.cpp"
    "${soundtouch_dir}/source/SoundTouch/sse_optimized.cpp"
    "${soundtouch_dir}/source/SoundTouch/TDStretch.cpp")

target_include_directories(plethora_soundtouch SYSTEM PUBLIC "${soundtouch_dir}/include")
target_compile_definitions(plethora_soundtouch PUBLIC SOUNDTOUCH_FLOAT_SAMPLES=1)

if(MSVC)
    target_compile_options(plethora_soundtouch PRIVATE /W0 /fp:fast)
endif()

target_link_libraries(plethora_engine PRIVATE plethora_soundtouch)

# Rubber Band Library (GPL-2.0-or-later, used under GPLv3 with this AGPL-3.0 plugin), from
# the submodule in external/rubberband. Its single-file build compiles the whole library
# as one unit with the built-in FFT and resampler, so no extra dependencies.
set(rubberband_dir "${PROJECT_SOURCE_DIR}/external/rubberband")

if(NOT EXISTS "${rubberband_dir}/single/RubberBandSingle.cpp")
    message(FATAL_ERROR "external/rubberband is missing. Run: git submodule update --init")
endif()

add_library(plethora_rubberband STATIC "${rubberband_dir}/single/RubberBandSingle.cpp")
target_include_directories(plethora_rubberband SYSTEM PUBLIC "${rubberband_dir}")

if(MSVC)
    target_compile_definitions(plethora_rubberband PRIVATE _USE_MATH_DEFINES NOMINMAX)
    target_compile_options(plethora_rubberband PRIVATE /W0 /fp:fast /bigobj)
endif()

target_link_libraries(plethora_engine PRIVATE plethora_rubberband)

target_include_directories(plethora_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(plethora_engine PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(plethora_engine PRIVATE /W4 /fp:fast)
endif()
