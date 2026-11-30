cmake_minimum_required(VERSION 3.5)

project(deps)

set(CMAKE_CXX_STANDARD 17)

if (CMAKE_SYSTEM_NAME STREQUAL Windows)
    add_definitions(-D_USE_MATH_DEFINES)
    add_definitions(-DNOMINMAX)
ENDIF ()

# On Android the NDK provides the window, and hot reload doesn't apply to assets packaged in an APK.
if (NOT ANDROID)
    add_subdirectory("efsw")
    add_subdirectory("glfw")
endif ()

add_subdirectory("glm")

if (ANDROID)
    # Only the glslang library is used on a device.
    set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(SPIRV_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
    set(SPIRV_SKIP_TESTS ON CACHE BOOL "" FORCE)
endif ()
add_subdirectory("glslang")
