// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#pragma once

#include "types.h"

#include <vulkan/vulkan_raii.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace spock
{
    // FrameState is a collection of resources that are used together to render a single frame.
    // The pool owns the state; acquisition waits for its previous submission to complete.
    // Derived classes add resources such as dynamic buffers, descriptor sets, etc.
    class FrameState
    {
    public:
        explicit FrameState(FoundryPtr const &foundry);
        virtual ~FrameState() = default;

        struct SemaphoreWait
        {
            vk::Semaphore semaphore;
            uint64_t value{0};
            vk::PipelineStageFlags stageMask;
        };

        struct SemaphoreSignal
        {
            vk::Semaphore semaphore;
            uint64_t value{0};
        };

        vk::raii::CommandBuffer const commandBuffer{nullptr};

        vk::raii::Semaphore const semaphore{nullptr};
        // Signalled with timelineValue + 1 by the frame's submission, which then increments timelineValue.
        // The pool waits for the timeline to reach timelineValue before handing the frame out again.
        vk::raii::Semaphore const timeline{nullptr};
        uint64_t timelineValue{0};

        uint32_t imageIndex{0}; // The index of this frame in the swapchain.
        uint32_t frameIndex{0}; // The index of this frame in its pool, set by the pool.

        // Allows synchronisation between queues.
        std::vector<SemaphoreWait> extraWaitSemaphores;
        std::vector<SemaphoreSignal> extraSignalSemaphores;
    };

    class FrameStateGuard;

    class FrameStatePool final
    {
    public:
        using CreateFrameFunc = std::function<std::unique_ptr<FrameState>(FoundryPtr const&)>;

        FrameStatePool(
            FoundryPtr const &foundry,
            uint32_t frameCount,
            CreateFrameFunc const &createFrameFunc = nullptr);
        ~FrameStatePool() noexcept;
        FrameStatePool(FrameStatePool&&) = delete;

        // Acquire the next frame state in the rotation, blocks until the GPU has finished with it.
        // Only one frame may be borrowed at a time. Calls must be serialized by the caller.
        // Throws std::runtime_error if its timeline does not reach its value in time (a hung GPU).
        [[nodiscard]] FrameStateGuard acquireFrame();

    private:
        friend class FrameStateGuard;

        // Return the acquired frame state once it has been submitted (or abandoned).
        void releaseFrame(FrameState &frame) noexcept;

        FoundryPtr m_foundry;
        std::vector<std::unique_ptr<FrameState>> m_frames;
        std::size_t m_nextFrame{0};
        bool m_acquired{false};
    };

    class FrameStateGuard final
    {
    public:
        ~FrameStateGuard()
        {
            m_pool.releaseFrame(m_frame);
        }

        FrameStateGuard(FrameStateGuard&&) = delete;

        FrameState& get()
        {
            return m_frame;
        }

    private:
        friend class FrameStatePool;

        FrameStateGuard(FrameStatePool& pool, FrameState& frame)
            : m_pool(pool)
            , m_frame(frame)
        {}

        FrameStatePool& m_pool;
        FrameState& m_frame;
    };
} // namespace spock
