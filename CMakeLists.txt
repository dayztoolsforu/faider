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
    core/src/modifiers/Strip.cpp)
target_include_directories(faider_core PUBLIC core/include)
target_link_libraries(faider_core PUBLIC faider_sdk)
faider_warnings(faider_core)

enable_testing()
foreach(test GraphTest DeviceControlTest ModifierTest StripTest)
    add_executable(${test} tests/${test}.cpp)
    target_link_libraries(${test} PRIVATE faider_core)
    faider_warnings(${test})
    add_test(NAME ${test} COMMAND ${test})
endforeach()
target_sources(ModifierTest PRIVATE tests/c_modifier.c)
