cmake_minimum_required(VERSION 3.22)
project(Faider VERSION 0.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(FAIDER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (CI turns it on)" OFF)

function(faider_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        if(FAIDER_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    endif()
endfunction()

# RNNoise 0.2 (Xiph.Org / Jean-Marc Valin, BSD: third_party/rnnoise/COPYING), with its built-in
# model. Plain C on its SSE2 path (every x64 CPU has SSE2).
set(_rnnoise "${CMAKE_SOURCE_DIR}/third_party/rnnoise")
add_library(rnnoise STATIC
    ${_rnnoise}/src/denoise.c
    ${_rnnoise}/src/rnn.c
    ${_rnnoise}/src/pitch.c
    ${_rnnoise}/src/kiss_fft.c
    ${_rnnoise}/src/celt_lpc.c
    ${_rnnoise}/src/nnet.c
    ${_rnnoise}/src/nnet_default.c
    ${_rnnoise}/src/parse_lpcnet_weights.c
    ${_rnnoise}/src/rnnoise_data.c
    ${_rnnoise}/src/rnnoise_tables.c)
target_include_directories(rnnoise PUBLIC ${_rnnoise}/include PRIVATE ${_rnnoise}/src)
target_compile_definitions(rnnoise PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS RNNOISE_BUILD
    OPUS_X86_MAY_HAVE_SSE OPUS_X86_MAY_HAVE_SSE2)
if(MSVC)
    target_compile_options(rnnoise PRIVATE /W0 /O2 /fp:fast)
endif()

# The modifier API: one C header, MIT-licensed (sdk/LICENSE).
add_library(faider_sdk INTERFACE)
target_include_directories(faider_sdk INTERFACE sdk/include)

# core: graph, plans, device control and modifier stacks. No JUCE, no GUI, no Windows headers, so
# it also goes into the plugin build later.
add_library(faider_core STATIC
    core/src/graph/Graph.cpp
    core/src/graph/Plan.cpp
    core/src/devices/DeviceControl.cpp
    core/src/modifiers/Stack.cpp
    core/src/modifiers/Gain.cpp
    core/src/modifiers/Input.cpp
    core/src/modifiers/Dynamics.cpp
    core/src/modifiers/Eq.cpp
    core/src/modifiers/VoiceFx.cpp
    core/src/modifiers/Denoise.cpp
    core/src/modifiers/Strip.cpp
    core/src/engine/Engine.cpp
    core/src/engine/DriftFifo.cpp)
target_include_directories(faider_core PUBLIC core/include)
target_link_libraries(faider_core PUBLIC faider_sdk PRIVATE rnnoise)
faider_warnings(faider_core)

# Windows: the platform's side (device control through Core Audio). Kept out of core.
add_library(faider_windows STATIC
    platform/windows/src/WindowsDevices.cpp
    platform/windows/src/WasapiStream.cpp
    platform/windows/src/AppCapture.cpp
    platform/windows/src/AsioDevice.cpp
    platform/windows/src/AudioHost.cpp)
target_include_directories(faider_windows PUBLIC platform/windows/include)
target_link_libraries(faider_windows PUBLIC faider_core PRIVATE ole32 avrt mmdevapi)

# Steinberg ASIO SDK (GPLv3 or proprietary licence; not redistributed: third_party/asiosdk* is
# ignored). Optional: without it, ASIO drivers are listed but not opened.
file(GLOB _asio_candidates "${CMAKE_SOURCE_DIR}/third_party/asiosdk*")
set(_asio "")
foreach(dir ${_asio_candidates})
    if(EXISTS "${dir}/common/iasiodrv.h")
        set(_asio "${dir}")
    endif()
endforeach()
set(ASIO_SDK_DIR "${_asio}" CACHE PATH "The extracted Steinberg ASIO SDK (the folder holding 'common')")
if(ASIO_SDK_DIR AND EXISTS "${ASIO_SDK_DIR}/common/iasiodrv.h")
    target_include_directories(faider_windows PRIVATE "${ASIO_SDK_DIR}/common" "${ASIO_SDK_DIR}/host" "${ASIO_SDK_DIR}/host/pc")
    target_compile_definitions(faider_windows PRIVATE FAIDER_HAS_ASIO=1)
    message(STATUS "ASIO: ${ASIO_SDK_DIR}")
else()
    target_compile_definitions(faider_windows PRIVATE FAIDER_HAS_ASIO=0)
    message(STATUS "ASIO: SDK not found, built without")
endif()
faider_warnings(faider_windows)

enable_testing()
foreach(test GraphTest DeviceControlTest ModifierTest StripTest EngineTest DriftFifoTest WindowsDevicesTest AudioHostTest)
    add_executable(${test} tests/${test}.cpp)
    target_link_libraries(${test} PRIVATE faider_core)
    faider_warnings(${test})
    add_test(NAME ${test} COMMAND ${test})
endforeach()
target_sources(ModifierTest PRIVATE tests/c_modifier.c)
# Reads this machine's devices; its only writes set a device to what it already is.
target_link_libraries(WindowsDevicesTest PRIVATE faider_windows)
# Plays silence on the default playback device and loops it back into a counter for 2 s; skips
# without a device.
target_link_libraries(AudioHostTest PRIVATE faider_windows)
