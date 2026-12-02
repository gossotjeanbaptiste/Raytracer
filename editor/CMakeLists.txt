# Raytracer scene editor (GLFW + Dear ImGui + OpenGL 3.3).
#
#   make editor                  (from the repository root, calls the two commands below)
#   cmake -S editor -B editor/build
#   cmake --build editor/build --config Release
#   ./raytracer_editor scenes/epic.cfg
#
# The editor executable is written at the repository root, the tests in editor/bin.
# The command-line raytracer is still built by the Makefile at the repository root.
cmake_minimum_required(VERSION 3.20)
project(raytracer_editor LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
foreach(cfg "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${cfg} ${CMAKE_CURRENT_SOURCE_DIR}/bin)
endforeach()

# ---------- Dependencies (downloaded once into the build directory) ----------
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

# ---------- Raytracer engine (everything but the CLI entry point and the POSIX network code) ----------
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS ${ROOT}/src/*.cpp)
list(FILTER CORE_SOURCES EXCLUDE REGEX ".*/src/network/.*")
add_library(raytracer_core STATIC ${CORE_SOURCES})
target_include_directories(raytracer_core PUBLIC ${ROOT}/include)
find_package(Threads REQUIRED)
target_link_libraries(raytracer_core PUBLIC Threads::Threads)

# ---------- Editor ----------
add_library(editor_document STATIC src/document.cpp src/editing.cpp src/sceneview.cpp src/orbitcamera.cpp
    src/renderjob.cpp)
target_include_directories(editor_document PUBLIC include)
target_link_libraries(editor_document PUBLIC raytracer_core)

add_executable(raytracer_editor src/main.cpp src/gl.cpp src/viewport.cpp src/filedialog.cpp)
target_link_libraries(raytracer_editor PRIVATE editor_document imgui)

add_executable(editor_roundtrip tests/roundtrip.cpp)
target_link_libraries(editor_roundtrip PRIVATE editor_document)

add_executable(editor_tests tests/editor_tests.cpp)
target_link_libraries(editor_tests PRIVATE editor_document)

foreach(target raytracer_core editor_document raytracer_editor editor_roundtrip editor_tests imgui)
    if(MSVC)
        # M_PI in the math headers, no min/max macros from windows.h, UTF-8 sources and strings
        target_compile_definitions(${target} PRIVATE _USE_MATH_DEFINES NOMINMAX _CRT_SECURE_NO_WARNINGS)
        target_compile_options(${target} PRIVATE /utf-8 /permissive- /W3)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()
foreach(cfg "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set_target_properties(raytracer_editor PROPERTIES RUNTIME_OUTPUT_DIRECTORY${cfg} ${ROOT})
endforeach()
if(WIN32)
    # Icon of the executable in the explorer (resources/logo.ico, made from logo.svg)
    target_sources(raytracer_editor PRIVATE resources/editor.rc)
    target_link_libraries(raytracer_editor PRIVATE comdlg32)
    # Windows application with a console kept for messages
    set_target_properties(raytracer_editor PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY ${ROOT})
endif()
