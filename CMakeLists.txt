cmake_minimum_required(VERSION 3.20)

project(sage_overdrive LANGUAGES CXX RC)

include(CTest)

add_library(d3d9 SHARED
    d3d9_proxy.cpp
    d3d9_proxy.def
)

target_compile_features(d3d9 PRIVATE cxx_std_17)

target_compile_definitions(d3d9 PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(d3d9 PRIVATE user32 advapi32 gdi32)

set_target_properties(d3d9 PROPERTIES
    OUTPUT_NAME "d3d9"
)

add_library(d3dx9_29 SHARED
    d3d9_proxy.cpp
    d3dx9_29_proxy.cpp
    d3dx9_29_proxy.def
)

target_compile_features(d3dx9_29 PRIVATE cxx_std_17)

target_compile_definitions(d3dx9_29 PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    RA3FPS_D3DX9_29_PROXY
)

target_link_libraries(d3dx9_29 PRIVATE user32 advapi32 gdi32)

set_target_properties(d3dx9_29 PROPERTIES
    OUTPUT_NAME "d3dx9_29"
)

add_executable(sage_overdrive_installer WIN32
    sage_overdrive_installer.cpp
    sage_stable_profile.rc
)

target_compile_features(sage_overdrive_installer PRIVATE cxx_std_17)

target_compile_definitions(sage_overdrive_installer PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(sage_overdrive_installer PRIVATE
    userenv
    comdlg32
    shell32
    advapi32
)

set_target_properties(sage_overdrive_installer PROPERTIES
    OUTPUT_NAME "SAGEOverdriveSetup"
)

if(BUILD_TESTING)
    add_executable(test_ra3_stable_install tests/test_ra3_stable_install.cpp sage_stable_profile.rc)
    target_compile_features(test_ra3_stable_install PRIVATE cxx_std_17)
    add_test(NAME ra3_stable_install COMMAND test_ra3_stable_install "${CMAKE_CURRENT_SOURCE_DIR}/profiles/ra3-1.13-60fps.ini")
    add_executable(test_uprising_timing_policy tests/test_uprising_timing_policy.cpp)
    target_compile_features(test_uprising_timing_policy PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(test_uprising_timing_policy PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_uprising_timing_policy PRIVATE -UNDEBUG)
    endif()
    add_test(NAME uprising_timing_policy COMMAND test_uprising_timing_policy)
    add_executable(test_sage_overlay_policy tests/test_sage_overlay_policy.cpp)
    target_compile_features(test_sage_overlay_policy PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(test_sage_overlay_policy PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_sage_overlay_policy PRIVATE -UNDEBUG)
    endif()
    add_test(NAME sage_overlay_policy COMMAND test_sage_overlay_policy)
    add_executable(test_ra3_zoom_pan_math tests/test_ra3_zoom_pan_math.cpp)
    target_compile_features(test_ra3_zoom_pan_math PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(test_ra3_zoom_pan_math PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_ra3_zoom_pan_math PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ra3_zoom_pan_math COMMAND test_ra3_zoom_pan_math)
    add_executable(test_ra3_unit_type_icon_scale tests/test_ra3_unit_type_icon_scale.cpp)
    target_compile_features(test_ra3_unit_type_icon_scale PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(test_ra3_unit_type_icon_scale PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_ra3_unit_type_icon_scale PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ra3_unit_type_icon_scale COMMAND test_ra3_unit_type_icon_scale)
    add_executable(test_ra3_terrain_skirt_math tests/test_ra3_terrain_skirt_math.cpp)
    target_compile_features(test_ra3_terrain_skirt_math PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(test_ra3_terrain_skirt_math PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_ra3_terrain_skirt_math PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ra3_terrain_skirt_math COMMAND test_ra3_terrain_skirt_math)

    add_executable(test_ra3_visible_footprint tests/test_ra3_visible_footprint.cpp)
    target_compile_features(test_ra3_visible_footprint PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(test_ra3_visible_footprint PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_ra3_visible_footprint PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ra3_visible_footprint COMMAND test_ra3_visible_footprint)
    if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 4)
        add_executable(test_uprising_client_clock_native tests/test_uprising_client_clock_native.cpp)
        target_compile_features(test_uprising_client_clock_native PRIVATE cxx_std_17)
        target_compile_definitions(test_uprising_client_clock_native PRIVATE NOMINMAX)
        target_compile_options(test_uprising_client_clock_native PRIVATE /UNDEBUG)
        target_link_libraries(test_uprising_client_clock_native PRIVATE user32 advapi32)
        add_test(NAME uprising_client_clock_native COMMAND test_uprising_client_clock_native)
        set_tests_properties(uprising_client_clock_native PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
endif()

