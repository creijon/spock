// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#pragma once

#include <vulkan/vulkan_raii.hpp>

#include "types.h"

#include <unordered_map>
#include <string>
#include <vector>

namespace spock
{

    // Times GPU work on one queue family: record its timers only in command buffers for that family.
    class Profiler
    {
    public:
        // Returned by startTimer when it skips a timer; stopTimer ignores it.
        static constexpr uint32_t NO_TIMER{~0u};

        Profiler(
            FoundryPtr const &foundry,
            uint32_t queueFamilyIndex,
            uint32_t framesInFlight,
            uint32_t maxTimestamps);

        Profiler(Profiler const &) = delete;
        Profiler &operator=(Profiler const &) = delete;
        Profiler(Profiler &&) = default;
        Profiler &operator=(Profiler &&) = default;

        // False when the queue family has no timestamps, and every timer is skipped.
        bool enabled() const { return m_queryPool != nullptr; }

        // Call after the frame's timeline wait and outside a render pass, before any timers.
        void beginFrame(vk::raii::CommandBuffer const &commandBuffer, uint32_t frameIndex);

        // Returns NO_TIMER when disabled or when the frame has no timers left.
        uint32_t startTimer(
            vk::raii::CommandBuffer const& commandBuffer,
            const std::string& name,
            vk::PipelineStageFlagBits stage = vk::PipelineStageFlagBits::eTopOfPipe);

        void stopTimer(
            vk::raii::CommandBuffer const& commandBuffer,
            uint32_t startIdx,
            vk::PipelineStageFlagBits stage = vk::PipelineStageFlagBits::eBottomOfPipe);

        std::unordered_map<std::string, double> getTimestamps(vk::QueueFlags queueFlags) const;

    private:
        struct TimerEntry {
            std::string name;
            uint32_t startQuery;
            uint32_t endQuery;
        };

        void resolvePreviousFrame(const std::vector<TimerEntry>& entries);

        vk::raii::QueryPool m_queryPool{ nullptr };
        float m_timestampPeriod = 1.0f;
        uint64_t m_timestampMask = ~0ULL;

        uint32_t m_framesInFlight = 0;
        uint32_t m_queriesPerFrame = 0;
        uint32_t m_currentFrame = 0;
        uint32_t m_nextQueryOffset = 0;
        bool m_overflowLogged = false;

        std::unordered_map<uint32_t, std::vector<TimerEntry>> m_frameTimers;
        std::unordered_map<std::string, double> m_latestResultsMs;
    };

    class TimerGuard
    {
    public:
        TimerGuard(Profiler& profiler,
                   vk::raii::CommandBuffer const& commandBuffer,
                   const std::string& name,
                   vk::PipelineStageFlagBits startStage = vk::PipelineStageFlagBits::eTopOfPipe,
                   vk::PipelineStageFlagBits stopStage = vk::PipelineStageFlagBits::eBottomOfPipe)
            : m_profiler(profiler)
            , m_commandBuffer(commandBuffer)
            , m_stopStage(stopStage)
        {
            m_timerIndex = m_profiler.startTimer(m_commandBuffer, name, startStage);
        }

        ~TimerGuard() {
            m_profiler.stopTimer(m_commandBuffer, m_timerIndex, m_stopStage);
        }

        TimerGuard(const TimerGuard&) = delete;
        TimerGuard& operator=(const TimerGuard&) = delete;

    private:
        Profiler& m_profiler;
        const vk::raii::CommandBuffer& m_commandBuffer;
        vk::PipelineStageFlagBits m_stopStage;
        uint32_t m_timerIndex;
    };

} // namespace spock
