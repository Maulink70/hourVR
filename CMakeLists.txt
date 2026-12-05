cmake_minimum_required(VERSION 3.20)
project(hourVR LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static C++ runtime: the DLL runs on any PC without installing a redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(HOURVR_VERSION "dev" CACHE STRING "Version shown in the log")

enable_testing()

# Portable logic and its tests (any platform).
add_library(hourvr_core STATIC layer/core.cpp)
add_executable(core_test tests/core_test.cpp)
target_link_libraries(core_test PRIVATE hourvr_core)
add_test(NAME core COMMAND core_test)

if(WIN32)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS)

    # The OpenXR API layer.
    add_library(XR_APILAYER_MAULINK_hourvr SHARED
        layer/layer.cpp
        layer/platform.cpp
        layer/pads_dinput.cpp
        layer/render_gdi.cpp
        layer/gfx_d3d11.cpp
        layer/gfx_d3d12.cpp)
    set_target_properties(XR_APILAYER_MAULINK_hourvr PROPERTIES PREFIX "")
    target_include_directories(XR_APILAYER_MAULINK_hourvr PRIVATE third_party/openxr)
    target_compile_definitions(XR_APILAYER_MAULINK_hourvr PRIVATE HOURVR_VERSION="${HOURVR_VERSION}")
    target_link_libraries(XR_APILAYER_MAULINK_hourvr PRIVATE hourvr_core gdi32 user32 winmm dinput8 dxguid)

    # End-to-end test against a fake OpenXR runtime.
    add_executable(mock_runtime_test tests/mock_runtime_test.cpp)
    target_include_directories(mock_runtime_test PRIVATE third_party/openxr)
    target_link_libraries(mock_runtime_test PRIVATE hourvr_core d3d11 d3d12 dxgi)
    add_test(NAME mock_runtime
        COMMAND mock_runtime_test $<TARGET_FILE:XR_APILAYER_MAULINK_hourvr> ${CMAKE_BINARY_DIR}/captures)
    if(MINGW)
        target_link_options(mock_runtime_test PRIVATE -municode)
        target_link_libraries(mock_runtime_test PRIVATE dxguid)
    endif()
endif()
