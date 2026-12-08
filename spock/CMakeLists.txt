cmake_minimum_required(VERSION 3.15)

if (CMAKE_SYSTEM_NAME STREQUAL Windows)
    add_definitions(-D_USE_MATH_DEFINES)
    add_definitions(-DNOMINMAX)
ENDIF ()

set(SOURCE
    src/app.cpp
    src/assets.cpp
    src/camera.cpp
    src/creators.cpp
    src/debug_lines.cpp
    src/device_selector.cpp
    src/foundry.cpp
    src/frame_state.cpp
    src/conductor.cpp
    src/helpers.cpp
    src/loader.cpp
    src/math.cpp
    src/presenter.cpp
    src/profiler.cpp
    src/renderer.cpp
    src/shaders.cpp
    src/utils.cpp
    src/wrappers.cpp
)

set(HEADERS
    include/spock/app.h
    include/spock/assets.h
    include/spock/camera.h
    include/spock/creators.h
    include/spock/debug_lines.h
    include/spock/device_selector.h
    include/spock/foundry.h
    include/spock/frame_state.h
    include/spock/helpers.h
    include/spock/loader.h
    include/spock/math.h
    include/spock/presenter.h
    include/spock/profiler.h
    include/spock/renderer.h
    include/spock/shaders.h
    include/spock/types.h
    include/spock/utils.h
    include/spock/window.h
    include/spock/wrappers.h
)

if (ANDROID)
    list(APPEND SOURCE src/app_android.cpp src/window_android.cpp)
else ()
    list(APPEND SOURCE src/file_watcher.cpp src/window.cpp)
    list(APPEND HEADERS include/spock/file_watcher.h)
endif ()

add_library(${BINARY_NAME} STATIC ${SOURCE} ${HEADERS})

target_include_directories(
    ${BINARY_NAME} PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${Vulkan_INCLUDE_DIRS}
    ${CMAKE_SOURCE_DIR}/deps/glm)

target_include_directories(${BINARY_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/deps/stb)

target_link_libraries(
    ${BINARY_NAME} PUBLIC
    ${Vulkan_LIBRARIES}
    Vulkan::Headers
    glslang::glslang
    glslang::glslang-default-resource-limits
    glslang::SPIRV)

if (ANDROID)
    add_library(native_app_glue STATIC ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
    target_include_directories(native_app_glue PUBLIC ${ANDROID_NDK}/sources/android/native_app_glue)
    target_link_libraries(native_app_glue PUBLIC android log)
    # Keeps the glue's entry point, which nothing in the app refers to.
    target_link_options(native_app_glue INTERFACE "LINKER:-u,ANativeActivity_onCreate")
    set_target_properties(native_app_glue PROPERTIES FOLDER "libs")

    target_link_libraries(${BINARY_NAME} PUBLIC native_app_glue vulkan)
else ()
    target_link_libraries(${BINARY_NAME} PUBLIC efsw glfw)
endif ()

if( ANDROID )
    target_compile_definitions( ${BINARY_NAME} PUBLIC VK_USE_PLATFORM_ANDROID_KHR )
elseif( WIN32 )
    target_compile_definitions( ${BINARY_NAME} PUBLIC VK_USE_PLATFORM_WIN32_KHR )
elseif( APPLE )
    target_compile_definitions( ${BINARY_NAME} PUBLIC VK_USE_PLATFORM_METAL_EXT )
elseif( UNIX )
    if ( VULKAN_HPP_USE_WAYLAND )
        target_compile_definitions( ${BINARY_NAME} PUBLIC VK_USE_PLATFORM_WAYLAND_KHR )
    else()
        target_compile_definitions( ${BINARY_NAME} PUBLIC VK_USE_PLATFORM_XCB_KHR )
    endif()
else()
    message( FATAL_ERROR, "Vulkan-Hpp: unhandled platform!" )
endif()
if( NOT MSVC )
    target_compile_options( ${BINARY_NAME} PUBLIC -fno-strict-aliasing )
endif()

# GLM must be configured identically in every translation unit that sees it, including the
# samples and tests, so the switches live on the target rather than in a header.
target_compile_definitions(${BINARY_NAME} PUBLIC
    GLM_FORCE_RADIANS
    GLM_ENABLE_EXPERIMENTAL
    GLM_FORCE_DEPTH_ZERO_TO_ONE)

set_target_properties(${BINARY_NAME} PROPERTIES FOLDER "libs")

if (SPOCK_BUILD_TESTS)
    add_subdirectory(tests)
endif ()
