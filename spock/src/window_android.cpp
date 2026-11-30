// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#include "spock/window.hpp"

#include <android/input.h>
#include <android/native_window.h>

#include <stdexcept>

namespace spock
{

Window::Window(
    std::string const &name,
    vk::Extent2D const &extents,
    vk::raii::Instance const &instance)
    : m_name(name)
    , m_extents(extents)
    , m_instance(instance)
{
}

Window::~Window() = default;

void Window::setNativeWindow(ANativeWindow *nativeWindow)
{
    if (*m_surface)
    {
        throw std::logic_error("Window::setNativeWindow: the Window already has a surface");
    }
    m_surface = m_instance.createAndroidSurfaceKHR(vk::AndroidSurfaceCreateInfoKHR({}, nativeWindow));
    m_nativeWindow = nativeWindow;
    m_extents = framebufferSize();
}

void Window::releaseNativeWindow()
{
    m_surface.clear();
    m_nativeWindow = nullptr;
    m_touching = false;
}

vk::Extent2D Window::framebufferSize() const
{
    if (!m_nativeWindow)
    {
        return vk::Extent2D(0, 0);
    }
    int32_t const width = ANativeWindow_getWidth(m_nativeWindow);
    int32_t const height = ANativeWindow_getHeight(m_nativeWindow);
    if (width < 0 || height < 0)
    {
        return vk::Extent2D(0, 0);
    }
    return vk::Extent2D(uint32_t(width), uint32_t(height));
}

bool Window::handleInput(AInputEvent const *event)
{
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION)
    {
        return false;
    }

    switch (AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK)
    {
    case AMOTION_EVENT_ACTION_DOWN:
    case AMOTION_EVENT_ACTION_MOVE:
        m_touching = true;
        break;
    case AMOTION_EVENT_ACTION_UP:
    case AMOTION_EVENT_ACTION_CANCEL:
        m_touching = false;
        break;
    default:
        return false;
    }
    m_touchPosition = vk::Offset2D(int32_t(AMotionEvent_getX(event, 0)), int32_t(AMotionEvent_getY(event, 0)));
    return true;
}

vk::Offset2D Window::cursorPosition() const
{
    return m_touchPosition;
}

bool Window::isMouseButtonPressed(MouseButton button) const
{
    return button == MouseButton::Left && m_touching;
}

void Window::setScrollWheelOffset(double xoffset, double yoffset)
{
    m_scrollWheelX = xoffset;
    m_scrollWheelY = yoffset;
}

} // namespace spock
