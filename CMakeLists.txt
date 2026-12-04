# Raytracer: one program, ./raytracer, for the scene editor and the rendering without a window.
#
#   make                         (calls the two commands below, see the Makefile)
#   cmake -S . -B build
#   cmake --build build --config Release
#
# -DRAYTRACER_EDITOR=OFF builds the program without the editor (no GLFW / ImGui / OpenGL),
# for a server or a cluster worker.
cmake_minimum_required(VERSION 3.20)
project(raytracer LANGUAGES C CXX)

option(RAYTRACER_EDITOR "Build the scene editor (GLFW + Dear ImGui + OpenGL 3.3)" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR})
# The program at the root of the repository, the tests in tests/bin
foreach(cfg "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${cfg} ${ROOT}/tests/bin)
endforeach()

function(raytracer_warnings target)
    if(MSVC)
        # M_PI in the math headers, no min/max macros from windows.h, UTF-8 sources and strings
        target_compile_definitions(${target} PRIVATE _USE_MATH_DEFINES NOMINMAX _CRT_SECURE_NO_WARNINGS)
        target_compile_options(${target} PRIVATE /utf-8 /permissive- /W3)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# ---------- Engine (everything but the editor, the command line and the entry point) ----------
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS ${ROOT}/src/*.cpp)
list(FILTER CORE_SOURCES EXCLUDE REGEX ".*/src/editor/.*")
list(REMOVE_ITEM CORE_SOURCES ${ROOT}/src/cli.cpp)
if(WIN32)
    # cluster mode: POSIX sockets only
    list(FILTER CORE_SOURCES EXCLUDE REGEX ".*/src/network/.*")
endif()
add_library(raytracer_core STATIC ${CORE_SOURCES})
target_include_directories(raytracer_core PUBLIC ${ROOT}/include)
find_package(Threads REQUIRED)
target_link_libraries(raytracer_core PUBLIC Threads::Threads)
# GPU raytracing (src/gpu): OpenGL is loaded at run time, nothing to install
if(WIN32)
    target_link_libraries(raytracer_core PUBLIC opengl32 gdi32 user32)
else()
    target_link_libraries(raytracer_core PUBLIC ${CMAKE_DL_LIBS})
endif()
if(NOT WIN32)
    target_compile_definitions(raytracer_core PUBLIC RAYTRACER_HAS_CLUSTER)
endif()
raytracer_warnings(raytracer_core)

# ---------- Program ----------
add_executable(raytracer main.cpp src/cli.cpp)
target_link_libraries(raytracer PRIVATE raytracer_core)
raytracer_warnings(raytracer)
foreach(cfg "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set_target_properties(raytracer PROPERTIES RUNTIME_OUTPUT_DIRECTORY${cfg} ${ROOT})
endforeach()

if(NOT RAYTRACER_EDITOR)
    return()
endif()

# ---------- Editor dependencies (downloaded once into the build directory) ----------
include(FetchContent)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE) # X11 only on Linux: fewer packages, XWayland runs it
FetchContent_Declare(glfw
    URL https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.8.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(glfw imgui)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC glfw)

# ---------- Editor ----------
# Document model, without any window (also used by the tests)
add_library(editor_document STATIC src/editor/document.cpp src/editor/editing.cpp src/editor/sceneview.cpp
    src/editor/orbitcamera.cpp src/editor/renderjob.cpp)
target_link_libraries(editor_document PUBLIC raytracer_core)
raytracer_warnings(editor_document)

target_sources(raytracer PRIVATE
    src/editor/editor.cpp
    src/editor/app.cpp
    src/editor/app_animation.cpp
    src/editor/app_gizmo.cpp
    src/editor/app_inspector.cpp
    src/editor/app_panels.cpp
    src/editor/app_scene.cpp
    src/editor/app_video.cpp
    src/editor/app_viewport.cpp
    src/editor/filedialog.cpp
    src/editor/gl.cpp
    src/editor/viewport.cpp
    src/editor/viewport_effects.cpp
    src/editor/viewport_gl.cpp
    src/editor/viewport_shaders.cpp)
target_link_libraries(raytracer PRIVATE editor_document imgui)
target_compile_definitions(raytracer PRIVATE RAYTRACER_HAS_EDITOR)
if(WIN32)
    # Icon of the executable in the explorer (resources/logo.ico, made from logo.svg)
    target_sources(raytracer PRIVATE resources/editor.rc)
    target_link_libraries(raytracer PRIVATE comdlg32)
    set_target_properties(raytracer PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY ${ROOT})
endif()

# ---------- Tests (run from scenes/: make tests) ----------
add_executable(editor_tests tests/editor_tests.cpp)
target_link_libraries(editor_tests PRIVATE editor_document)
raytracer_warnings(editor_tests)
add_executable(editor_roundtrip tests/roundtrip.cpp)
target_link_libraries(editor_roundtrip PRIVATE editor_document)
raytracer_warnings(editor_roundtrip)
