cmake_minimum_required(VERSION 3.20)
project(gridlegends_enhanced LANGUAGES CXX ASM_MASM)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT MSVC)
    message(FATAL_ERROR "This project targets 64-bit x64 MSVC (run from vcvarsall.bat x64 or via build_dll.py).")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "d3d12.dll proxy must be built as 64-bit x64 (got pointer size ${CMAKE_SIZEOF_VOID_P}).")
endif()

# Static CRT (/MT) so d3d12.dll has zero VC++ runtime redistributable dependencies.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# Place outputs directly in CMAKE_BINARY_DIR (dll/build) even on multi-config generators.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
foreach(cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${cfg}" cfg_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${cfg_upper} "${CMAKE_BINARY_DIR}")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${cfg_upper} "${CMAKE_BINARY_DIR}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${cfg_upper} "${CMAKE_BINARY_DIR}")
endforeach()

set(GL_MOD_SOURCES
    # Core proxy & infrastructure
    dll/core/d3d12_proxy.cpp
    dll/core/d3d12_thunks.asm
    dll/core/d3d12.def
    dll/core/logger.cpp

    # Config & persistence
    dll/config/settings_io.cpp

    # Camera & FOV
    dll/camera/fov_controller.cpp

    # Gameplay bug fixes
    dll/fixes/sponsor_progress_fix.cpp
    dll/fixes/unfocused_pause.cpp
    dll/fixes/vehicle_collision_fix.cpp

    # HUD motion & customizable layout
    dll/hud/hud_motion.cpp
    dll/hud/hud_curve.cpp
    dll/hud/hud_element_align.cpp
    dll/hud/minimap_circle.cpp
    dll/hud/minimap_behavior.cpp
    dll/hud/hud_layout.cpp
    dll/hud/hud_layout_preview.cpp

    # Native menus & boot flow
    dll/menus/options_combo_ui.cpp
    dll/menus/slider_text_input.cpp
    dll/menus/gameplay_fov_menu.cpp
    dll/menus/video_options_menu.cpp
    dll/menus/main_menu_options_list.cpp
    dll/menus/intro_skip.cpp
)

add_library(d3d12 SHARED ${GL_MOD_SOURCES})
set_target_properties(d3d12 PROPERTIES
    OUTPUT_NAME "d3d12"
    PREFIX ""
)
target_include_directories(d3d12 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/dll")
target_compile_options(d3d12 PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:/O2 /EHsc /W3 /nologo>
)
target_link_libraries(d3d12 PRIVATE user32)
