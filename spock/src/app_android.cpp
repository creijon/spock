// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#include "spock/app.hpp"

#include <android/looper.h>

#include <stdexcept>
#include <thread>
#include <utility>

namespace spock
{

void App::run(android_app *androidApp)
{
    androidApp->userData = this;
    androidApp->onAppCmd = [](android_app *app, int32_t command)
    {
        App &self = *static_cast<App *>(app->userData);
        try
        {
            self.handleCommand(app, command);
        }
        catch (...)
        {
            self.m_callbackError = std::current_exception();
        }
    };
    androidApp->onInputEvent = [](android_app *app, AInputEvent *event) -> int32_t
    {
        return static_cast<App *>(app->userData)->m_window.handleInput(event) ? 1 : 0;
    };

    // The callbacks refer to this App, so they are detached however run() ends.
    struct CallbackGuard
    {
        android_app *app;
        ~CallbackGuard()
        {
            app->onAppCmd = nullptr;
            app->onInputEvent = nullptr;
            app->userData = nullptr;
        }
    } callbackGuard{androidApp};

    auto startTime{std::chrono::steady_clock::now()};
    m_time = std::chrono::microseconds(0);

    while (!androidApp->destroyRequested)
    {
        bool const wasRendering = bool(m_window.surface());
        processEvents(androidApp);
        if (!m_window.surface())
        {
            continue;
        }
        if (!wasRendering)
        {
            // Carries on from the time rendering stopped, rather than catching up.
            startTime = std::chrono::steady_clock::now() - m_time;
        }

        renderFrame();

        m_time += m_frameDuration;
        std::this_thread::sleep_until(startTime + m_time);
    }

    if (m_controller)
    {
        m_controller->waitIdle();
    }
}

void App::processEvents(android_app *androidApp)
{
    for (;;)
    {
        android_poll_source *source = nullptr;
        int const timeout = m_window.surface() ? 0 : -1;
        int const result = ALooper_pollOnce(timeout, nullptr, nullptr, reinterpret_cast<void **>(&source));
        if (result == ALOOPER_POLL_ERROR)
        {
            throw std::runtime_error("App::processEvents: ALooper_pollOnce failed");
        }
        if (source)
        {
            source->process(androidApp, source);
        }
        if (m_callbackError)
        {
            std::rethrow_exception(std::exchange(m_callbackError, nullptr));
        }
        if (result == ALOOPER_POLL_TIMEOUT || androidApp->destroyRequested)
        {
            return;
        }
    }
}

void App::handleCommand(android_app *androidApp, int32_t command)
{
    switch (command)
    {
    case APP_CMD_INIT_WINDOW:
        m_window.setNativeWindow(androidApp->window);
        if (m_controller)
        {
            m_controller->setSurface(m_window.surface(), m_window.extents());
        }
        else
        {
            createController();
        }
        break;
    case APP_CMD_TERM_WINDOW:
        // The glue lets the native window go when this returns, so the swapchain and surface go first.
        if (m_controller)
        {
            m_controller->releaseSurface();
        }
        m_window.releaseNativeWindow();
        break;
    default:
        break;
    }
}

void finishActivity(android_app *androidApp)
{
    ANativeActivity_finish(androidApp->activity);
    while (!androidApp->destroyRequested)
    {
        android_poll_source *source = nullptr;
        if (ALooper_pollOnce(-1, nullptr, nullptr, reinterpret_cast<void **>(&source)) == ALOOPER_POLL_ERROR)
        {
            return;
        }
        if (source)
        {
            source->process(androidApp, source);
        }
    }
}

} // namespace spock
