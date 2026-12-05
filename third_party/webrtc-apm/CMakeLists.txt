# WebRTC's audio processing (BSD-3-Clause: the echo canceller, AEC3), as freedesktop.org packages
# it (webrtc-audio-processing v2.1), with Abseil (Apache-2.0) that it needs. Both fetched at pinned
# versions; built here as one static library, webrtc_apm, from the sources its own meson build uses
# on Windows x64 (sources.cmake).

include(FetchContent)
FetchContent_Declare(abseil GIT_REPOSITORY https://github.com/abseil/abseil-cpp.git GIT_TAG 20240722.0 GIT_SHALLOW ON)
FetchContent_Declare(webrtc_apm_src GIT_REPOSITORY https://gitlab.freedesktop.org/pulseaudio/webrtc-audio-processing.git
    GIT_TAG v2.1 GIT_SHALLOW ON)

set(ABSL_PROPAGATE_CXX_STD ON CACHE BOOL "" FORCE)
set(ABSL_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ABSL_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ABSL_MSVC_STATIC_RUNTIME ON CACHE BOOL "" FORCE)  # (the static runtime, as the rest of Faider)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(abseil)
FetchContent_GetProperties(webrtc_apm_src)
if(NOT webrtc_apm_src_POPULATED)
    FetchContent_Populate(webrtc_apm_src)
endif()
set(WEBRTC_APM_DIR "${webrtc_apm_src_SOURCE_DIR}" PARENT_SCOPE)

include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)
list(TRANSFORM WEBRTC_APM_SOURCES PREPEND "${webrtc_apm_src_SOURCE_DIR}/")
list(TRANSFORM WEBRTC_APM_AVX2_SOURCES PREPEND "${webrtc_apm_src_SOURCE_DIR}/")

add_library(webrtc_apm STATIC ${WEBRTC_APM_SOURCES} ${WEBRTC_APM_AVX2_SOURCES})
set_source_files_properties(${WEBRTC_APM_AVX2_SOURCES} PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
target_compile_features(webrtc_apm PUBLIC cxx_std_20)
target_include_directories(webrtc_apm PUBLIC "${webrtc_apm_src_SOURCE_DIR}" "${webrtc_apm_src_SOURCE_DIR}/webrtc")
target_compile_definitions(webrtc_apm
    PUBLIC WEBRTC_WIN NOMINMAX _USE_MATH_DEFINES WEBRTC_APM_DEBUG_DUMP=0
    PRIVATE WEBRTC_LIBRARY_IMPL WEBRTC_ENABLE_AVX2 _WINSOCKAPI_ __STDC_FORMAT_MACROS=1 _CRT_SECURE_NO_WARNINGS
            WIN32_LEAN_AND_MEAN NDEBUG)
target_compile_options(webrtc_apm PRIVATE /W0 /utf-8 /bigobj)
target_link_libraries(webrtc_apm PUBLIC absl::base absl::strings absl::numeric absl::synchronization absl::optional
    absl::flags absl::string_view winmm)
