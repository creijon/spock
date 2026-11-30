// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#include "spock/app.hpp"

#include "spock/creators.hpp"
#include "spock/foundry.hpp"
#include "spock/utils.hpp"

#include <exception>
#include <string>
#include <thread>
#include <vector>

namespace
{
    std::vector<std::string> getDefaultInstanceExtensions()
    {
        std::vector<std::string> extensions;
        extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
#if defined(VK_USE_PLATFORM_ANDROID_KHR)
        extensions.push_back(VK_KHR_ANDROID_SURFACE_EXTENSION_NAME);
#elif defined(VK_USE_PLATFORM_METAL_EXT)
        extensions.push_back(VK_EXT_METAL_SURFACE_EXTENSION_NAME);
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        extensions.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
#elif defined(VK_USE_PLATFORM_VI_NN)
        extensions.push_back(VK_NN_VI_SURFACE_EXTENSION_NAME);
#elif defined(VK_USE_PLATFORM_WAYLAND_KHR)
        extensions.push_back(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME);
#elif defined(VK_USE_PLATFORM_WIN32_KHR)
        extensions.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
#elif defined(VK_USE_PLATFORM_XCB_KHR)
        extensions.push_back(VK_KHR_XCB_SURFACE_EXTENSION_NAME);
#elif defined(VK_USE_PLATFORM_XLIB_KHR)
        extensions.push_back(VK_KHR_XLIB_SURFACE_EXTENSION_NAME);
#elif defined(VK_USE_PLATFORM_XLIB_XRANDR_EXT)
        extensions.push_back(VK_EXT_ACQUIRE_XLIB_DISPLAY_EXTENSION_NAME);
#endif
        return extensions;
    }
}

namespace spock
{

App::App(
    char const* name,
    uint32_t windowWidth,
    uint32_t windowHeight,
    std::chrono::microseconds frameDuration,
    uint32_t apiVersion)
    : m_context()
    , m_instance(createInstance(m_context, name, {}, getDefaultInstanceExtensions(), apiVersion))
    , m_window(name, {windowWidth, windowHeight}, m_instance)
    , m_frameDuration(frameDuration)
{
}

FoundryPtr App::createFoundry() const
{
    return std::make_shared<const Foundry>(m_instance, m_window.surface());
}

#if !defined(__ANDROID__)
void App::run()
{
    createController();

    auto startTime{std::chrono::steady_clock::now()};
    m_time = std::chrono::microseconds(0);

    while (!m_window.shouldClose())
    {
        Window::pollEvents();

        renderFrame();

        m_time += m_frameDuration;
        std::this_thread::sleep_until(startTime + m_time);
    }

    m_controller->waitIdle();
}
#endif

void App::createController()
{
    m_foundry = createFoundry();
    m_controller = std::make_unique<Controller>(
        m_foundry,
        m_window.surface(),
        m_window.extents(),
        [this](vk::Format colorFormat, uint32_t framesInFlight) { return createRenderer(colorFormat, framesInFlight); });
}

void App::renderFrame()
{
    update();
    vk::Result result = m_controller->renderFrame(m_time);

    // Check for window resize.
    vk::Extent2D fbExtents = m_window.framebufferSize();

    const bool sizeChanged = (fbExtents != m_window.extents());

    if (sizeChanged ||
        result == vk::Result::eSuboptimalKHR ||
        result == vk::Result::eErrorOutOfDateKHR)
    {
        if (fbExtents.width != 0 && fbExtents.height != 0)
        {
            m_window.setExtents(fbExtents);
            m_controller->resizeWindow(fbExtents);
        }
        else
        {
            // Minimized, do nothing.
        }
    }
}

int reportUncaughtException()
{
    // writeLog reaches logcat on Android, where stderr is discarded.
    try
    {
        throw;
    }
    catch (vk::SystemError const &err)
    {
        writeLog(std::string("vk::SystemError: ") + err.what() + "\n");
    }
    catch (std::exception const &err)
    {
        writeLog(std::string("std::exception: ") + err.what() + "\n");
    }
    catch (...)
    {
        writeLog("unknown error\n");
    }
    return -1;
}

} // namespace spock
