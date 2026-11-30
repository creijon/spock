// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#pragma once

#include <vulkan/vulkan_raii.hpp>

#include <string>

#if defined(__ANDROID__)
struct AInputEvent;
struct ANativeWindow;
#else
typedef struct GLFWwindow GLFWwindow;
#endif

namespace spock
{
    enum class MouseButton
    {
        Left,
        Right,
        Middle,
    };

    // Owns the platform window, its Vulkan surface and its input state. The underlying windowing
    // library is an implementation detail confined to window.cpp (GLFW) and window_android.cpp (the NDK).
    class Window
    {
    public:
        // The instance must outlive the Window, because the Window owns a surface created from it.
        // On Android the surface and the extents come later, from setNativeWindow().
        Window(
            std::string const &name,
            vk::Extent2D const &extents,
            vk::raii::Instance const &instance);

        Window(const Window &) = delete;

        ~Window();

        // The surface lives exactly as long as the Window, so anything built on it, such as a
        // swapchain, must be destroyed first. On Android it is null while there is no native window.
        vk::SurfaceKHR surface() const { return *m_surface; }

        vk::Extent2D framebufferSize() const;

        vk::Offset2D cursorPosition() const;
        bool isMouseButtonPressed(MouseButton button) const;
        double scrollWheelOffsetX() const
        {
            return m_scrollWheelX;
        }
        double scrollWheelOffsetY() const
        {
            return m_scrollWheelY;
        }
        void setScrollWheelOffset(double xoffset, double yoffset);

        std::string const& name() const { return m_name; }

        vk::Extent2D const& extents() const { return m_extents; }
        void setExtents(vk::Extent2D const &extents) { m_extents = extents; }

#if defined(__ANDROID__)
        // Creates the surface, e.g. on APP_CMD_INIT_WINDOW.
        // Throws std::logic_error if the Window already has one.
        void setNativeWindow(ANativeWindow *nativeWindow);

        // Destroys the surface, e.g. on APP_CMD_TERM_WINDOW, so anything built on it must go first.
        void releaseNativeWindow();

        // Maps the first touch onto the left mouse button. Returns true if the event was used.
        bool handleInput(AInputEvent const *event);
#else
        bool shouldClose() const;

        // Polls and dispatches pending events for all windows.
        static void pollEvents();
#endif

    private:
        std::string m_name;
        vk::Extent2D m_extents;
#if defined(__ANDROID__)
        vk::raii::Instance const &m_instance;
        ANativeWindow *m_nativeWindow{nullptr};
        vk::Offset2D m_touchPosition{};
        bool m_touching{false};
#else
        GLFWwindow *m_handle{nullptr};
#endif
        // Destroyed explicitly before the native window, because it refers to it.
        vk::raii::SurfaceKHR m_surface{nullptr};
        double m_scrollWheelX{0.0};
        double m_scrollWheelY{0.0};

    };
} // namespace spock
