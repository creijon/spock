// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#pragma once

#include "controller.hpp"
#include "types.hpp"
#include "window.hpp"

#include <vulkan/vulkan_raii.hpp>

#include <chrono>
#include <exception>
#include <memory>
#include <utility>

#if defined(__ANDROID__)
#include <android_native_app_glue.h>
#endif

using namespace std::chrono_literals;

namespace spock
{
    class App
    {
    public:
        App(
            char const* name,
            uint32_t windowWidth,
            uint32_t windowHeight,
            std::chrono::microseconds frameDuration = 16666us,
            uint32_t apiVersion = VK_API_VERSION_1_2);

        virtual ~App() = default;

#if defined(__ANDROID__)
        // Returns when the activity is destroyed. The Foundry and Controller are created for the first native window.
        void run(android_app *androidApp);
#else
        void run();
#endif

    protected:
        virtual FoundryPtr createFoundry() const;

        // Called by the Controller, which picks the color format and the number of frames in flight.
        virtual std::unique_ptr<Renderer> createRenderer(vk::Format colorFormat, uint32_t framesInFlight) = 0;

        // Called once per frame before rendering.
        virtual void update() = 0;

        template <typename T>
        T &renderer()
        {
            return static_cast<T &>(m_controller->renderer());
        }

        // Members are destroyed in reverse order, which matters here: the controller's swapchain must go
        // before the window's surface, and the surface before the instance.
        vk::raii::Context m_context{};
        vk::raii::Instance m_instance{nullptr};

        Window m_window;
        FoundryPtr m_foundry;
        std::unique_ptr<Controller> m_controller;

        std::chrono::microseconds m_time{};

        const std::chrono::microseconds m_frameDuration;

    private:
        void createController();

        // Updates and renders a frame, then rebuilds the Presenter if the window has changed size.
        void renderFrame();

#if defined(__ANDROID__)
        // Handles the pending events, waiting for one while there is no window to render to.
        void processEvents(android_app *androidApp);

        void handleCommand(android_app *androidApp, int32_t command);

        // Thrown by a glue callback, which can't let it pass through the glue's C code.
        std::exception_ptr m_callbackError;
#endif
    };

    // Reports the exception currently being handled and returns the process exit code.
    int reportUncaughtException();

#if defined(__ANDROID__)
    // Finishes the activity, handling its events until it is destroyed, since the glue blocks if android_main() returns early.
    void finishActivity(android_app *androidApp);

    // Constructs an AppT with the given arguments, runs it, and reports any
    // exception that escapes the main loop. Call it from android_main().
    template <typename AppT, typename... Args>
    void runApp(android_app *androidApp, Args&&... args)
    {
        try
        {
            AppT app(std::forward<Args>(args)...);
            app.run(androidApp);
        }
        catch (...)
        {
            reportUncaughtException();
            finishActivity(androidApp);
        }
    }
#else
    // Constructs an AppT with the given arguments, runs it, and reports any
    // exception that escapes the main loop. Returns the process exit code.
    template <typename AppT, typename... Args>
    int runApp(Args&&... args)
    {
        try
        {
            AppT app(std::forward<Args>(args)...);
            app.run();
        }
        catch (...)
        {
            return reportUncaughtException();
        }
        return 0;
    }
#endif
} // namespace spock
